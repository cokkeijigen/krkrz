#include "tjsCommHead.h"
#include "Extension.h"

#include <windows.h>
#include <d3d9.h>

#include <set>
#include <map>
#include <cstdint>
#include <cstring>
#include <immintrin.h>
#include <intrin.h>

#include "BasicDrawDevice.h"
#include "WindowImpl.h"

namespace gdi_window
{
	static std::set<tTVPBasicDrawDevice*> gdi_devices{};

	class device_access : public tTVPBasicDrawDevice
	{
	public:
		inline auto target_window() const noexcept -> HWND
		{
			return this->TargetWindow;
		}

		inline auto should_show() const noexcept -> bool
		{
			return this->ShouldShow;
		}

		inline auto set_should_show(const bool value) noexcept -> void
		{
			this->ShouldShow = value;
		}

		inline auto d3d_device() const noexcept -> IDirect3DDevice9*
		{
			return this->Direct3DDevice;
		}

		inline auto texture() const noexcept -> IDirect3DTexture9*
		{
			return this->Texture;
		}

		inline auto present_params() const noexcept -> const D3DPRESENT_PARAMETERS&
		{
			return this->D3dPP;
		}

		inline auto recreate() noexcept -> void
		{
			this->DestroyD3DDevice();
			this->EnsureDevice();
		}
	};

	struct device_cache
	{
		IDirect3DSurface9* staging{};
		HBITMAP dib{};
		HDC memory_dc{};
		void* dib_bits{};
		int width{};
		int height{};
		D3DFORMAT format{};
	};

	static std::map<tTVPBasicDrawDevice*, gdi_window::device_cache> gdi_caches{};

	struct simd_caps
	{
		bool sse2{};
		bool avx {};
	};

	[[maybe_unused]] static const simd_caps cpu_simd{ []() noexcept
	{
		gdi_window::simd_caps caps{};

		int info[4]{};
		::__cpuid(info, 0);
		if (info[0] < 1)
		{
			return caps;
		}

		::__cpuid(info, 1);
		caps.sse2 = (info[3] & (1 << 26)) != 0;

		const bool has_osxsave{ (info[2] & (1 << 27)) != 0 };
		const bool has_avx    { (info[2] & (1 << 28)) != 0 };
		if (has_avx && has_osxsave)
		{
			const unsigned long long xcr0{ ::_xgetbv(0) };
			caps.avx = (xcr0 & 0x6) == 0x6;
		}

		return caps;
	}() };

	static auto release_cache(gdi_window::device_cache& cache) noexcept -> void
	{
		if (cache.memory_dc)
		{
			::DeleteDC(cache.memory_dc);
			cache.memory_dc = nullptr;
		}
		if (cache.dib)
		{
			::DeleteObject(cache.dib);
			cache.dib = nullptr;
		}
		if (cache.staging)
		{
			cache.staging->Release();
			cache.staging = nullptr;
		}
		cache.dib_bits = nullptr;
		cache.width = 0;
		cache.height = 0;
	}

	static auto ensure_cache(gdi_window::device_cache& cache, IDirect3DDevice9* const d3d, const HDC window_dc,
		const int width, const int height, const D3DFORMAT format) noexcept -> bool
	{
		const bool has_objects{ cache.dib && cache.memory_dc && cache.staging && cache.dib_bits };
		const bool has_size{ cache.width == width && cache.height == height && cache.format == format };
		const bool usable{ has_objects && has_size };
		if (usable)
		{
			return true;
		}

		gdi_window::release_cache(cache);

		BITMAPINFO info
		{
			.bmiHeader
			{
				.biSize        = sizeof(BITMAPINFOHEADER),
				.biWidth       = width,
				.biHeight      = -height,
				.biPlanes      = 1,
				.biBitCount    = 32,
				.biCompression = BI_RGB,
			}
		};

		cache.dib = ::CreateDIBSection
		(
			window_dc,
			&info,
			DIB_RGB_COLORS,
			&cache.dib_bits,
			nullptr,
			0
		);
		if (!cache.dib || !cache.dib_bits)
		{
			gdi_window::release_cache(cache);
			return false;
		}

		cache.memory_dc = ::CreateCompatibleDC(window_dc);
		if (!cache.memory_dc)
		{
			gdi_window::release_cache(cache);
			return false;
		}
		::SelectObject(cache.memory_dc, cache.dib);

		const HRESULT created = d3d->CreateOffscreenPlainSurface
		(
			width,
			height,
			format,
			D3DPOOL_SYSTEMMEM,
			&cache.staging,
			nullptr
		);
		if (FAILED(created))
		{
			gdi_window::release_cache(cache);
			return false;
		}

		cache.width = width;
		cache.height = height;
		cache.format = format;
		return true;
	}

	static auto gdi_show(tTVPBasicDrawDevice* const device_pointer) noexcept -> bool
	{
		const bool is_gdi_device{ gdi_window::gdi_devices.contains(device_pointer) };
		if (!is_gdi_device)
		{
			return false;
		}

		auto& device{ *static_cast<device_access*>(device_pointer) };
		IDirect3DDevice9* const d3d{ device.d3d_device() };
		const HWND window{ device.target_window() };
		const bool is_ready{ d3d && window && device.texture() };
		if (!is_ready)
		{
			return true;
		}

		if (!device.should_show())
		{
			return true;
		}
		device.set_should_show(false);

		RECT client{};
		if (!::GetClientRect(window, &client))
		{
			return true;
		}
		const int width { static_cast<int>(client.right - client.left) };
		const int height{ static_cast<int>(client.bottom - client.top) };
		if (width <= 0 || height <= 0)
		{
			return true;
		}

		const D3DPRESENT_PARAMETERS& params{ device.present_params() };
		const bool has_mismatch
		{
			static_cast<int>(params.BackBufferWidth)  != width ||
			static_cast<int>(params.BackBufferHeight) != height
		};
		if (has_mismatch)
		{
			device.recreate();
			return true;
		}

		IDirect3DSurface9* back_buffer{};
		if (FAILED(d3d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back_buffer)))
		{
			return true;
		}

		D3DSURFACE_DESC description{};
		back_buffer->GetDesc(&description);

		const HDC window_dc{ ::GetDC(window) };
		const bool has_dc{ window_dc != nullptr };
		gdi_window::device_cache& cache{ gdi_window::gdi_caches[device_pointer] };
		const bool has_cache{ has_dc && gdi_window::ensure_cache
		(
			cache,
			d3d,
			window_dc,
			width,
			height,
			description.Format
		) };

		const HRESULT read_back{ has_cache ? d3d->GetRenderTargetData(back_buffer, cache.staging) : E_FAIL };
		if (SUCCEEDED(read_back))
		{
			D3DLOCKED_RECT locked{};
			if (SUCCEEDED(cache.staging->LockRect(&locked, nullptr, D3DLOCK_READONLY)))
			{
				const size_t row_size{ static_cast<size_t>(width) * 4 };
				const size_t pitch{ static_cast<size_t>(locked.Pitch) };
				const auto dst_bits{ static_cast<unsigned char*>(cache.dib_bits) };
				const auto src_bits{ static_cast<const unsigned char*>(locked.pBits) };

				for (int y{}; y < height; y++)
				{
					const auto dst_line{ dst_bits + row_size * y };
					const auto src_line{ src_bits + pitch * y };
					size_t offset{};
					if (gdi_window::cpu_simd.avx)
					{
						for (; offset + 32 <= row_size; offset += 32)
						{
							_mm256_storeu_si256
							(
								reinterpret_cast<__m256i*>(dst_line + offset),
								_mm256_loadu_si256(reinterpret_cast<const __m256i*>(src_line + offset))
							);
						}
					}
					if (gdi_window::cpu_simd.sse2)
					{
						for (; offset + 16 <= row_size; offset += 16)
						{
							_mm_storeu_si128
							(
								reinterpret_cast<__m128i*>(dst_line + offset),
								_mm_loadu_si128(reinterpret_cast<const __m128i*>(src_line + offset))
							);
						}
					}
					if (offset < row_size)
					{
						std::memcpy(dst_line + offset, src_line + offset, row_size - offset);
					}
				}

				cache.staging->UnlockRect();

				::BitBlt
				(
					window_dc,
					0,
					0,
					width,
					height,
					cache.memory_dc,
					0,
					0,
					SRCCOPY
				);
			}
		}

		if (has_dc)
		{
			::ReleaseDC(window, window_dc);
		}
		back_buffer->Release();
		return true;
	}

	static auto enable_gdi_for(tTJSNI_Window* const window) noexcept -> void
	{
		if (!window)
		{
			return;
		}

		const auto device{ dynamic_cast<tTVPBasicDrawDevice*>(window->GetDrawDevice()) };
		if (!device)
		{
			return;
		}

		gdi_window::gdi_devices.insert(device);
		tTVPBasicDrawDevice::GdiPresentHook = &gdi_window::gdi_show;
	}

	static iTJSDispatch2* script_global{};

	class gdi_window_class : public tTJSNativeClass
	{
		typedef tTJSNativeClass inherited;
	public:
		gdi_window_class(iTJSDispatch2* global);
		static tjs_uint32 ClassID;

		inline virtual auto CreateNativeInstance() -> tTJSNativeInstance* override
		{
			return new tTJSNI_Window();
		}
	};

	tjs_uint32 gdi_window_class::ClassID{ static_cast<tjs_uint32>(-1) };

	gdi_window_class::gdi_window_class(iTJSDispatch2* global) : inherited{ TJS_W("GDIWindow") }
	{
		if (global)
		{
			global->AddRef();
			script_global = global;
		}

		TJS_BEGIN_NATIVE_MEMBERS(/*TJS class name*/Window)
			TJS_DECL_EMPTY_FINALIZE_METHOD
			TJS_BEGIN_NATIVE_CONSTRUCTOR_DECL(/*var.name*/_this, /*var.type*/tTJSNI_Window,
				/*TJS class name*/GDIWindow)
			{
				tTJSVariant missing_name{ TJS_W("missing") };
				objthis->ClassInstanceInfo(TJS_CII_SET_MISSING, 0, &missing_name);
				gdi_window::enable_gdi_for(_this);
				return TJS_S_OK;
			}
			TJS_END_NATIVE_CONSTRUCTOR_DECL(/*TJS class name*/GDIWindow)
			TJS_BEGIN_NATIVE_METHOD_DECL(/*func. name*/missing)
			{
				if (numparams < 3)
				{
					return TJS_E_BADPARAMCOUNT;
				}
				const bool is_set{ static_cast<tjs_int>(*param[0]) != 0 };
				const ttstr name{ param[1]->GetString() };
				iTJSDispatch2* const property{ param[2]->AsObject() };

				tTJSVariant window_value{};
				if (!script_global || TJS_FAILED(script_global->PropGet(0, TJS_W("Window"),
					nullptr, &window_value, script_global)))
				{
					if (result)
					{
						*result = static_cast<tjs_int>(0);
					}
					return TJS_S_OK;
				}

				iTJSDispatch2* const base{ window_value.AsObjectNoAddRef() };
				if (!base || !property)
				{
					if (result)
					{
						*result = static_cast<tjs_int>(0);
					}
					return TJS_S_OK;
				}

				tTJSVariant value{};
				tjs_error handled{ TJS_E_MEMBERNOTFOUND };
				if (is_set)
				{
					if (TJS_SUCCEEDED(property->PropGet(0, nullptr, nullptr, &value, property)))
					{
						handled = base->PropSet(TJS_MEMBERENSURE, name.c_str(),
							nullptr, &value, objthis);
					}
				}
				else
				{
					handled = base->PropGet(0, name.c_str(), nullptr, &value, objthis);
					if (TJS_SUCCEEDED(handled))
					{
						property->PropSet(0, nullptr, nullptr, &value, property);
					}
				}

				if (result)
				{
					*result = static_cast<tjs_int>(TJS_SUCCEEDED(handled) ? 1 : 0);
				}
				return TJS_S_OK;
			}
			TJS_END_NATIVE_METHOD_DECL(/*func. name*/missing)
		TJS_END_NATIVE_MEMBERS
	}

	inline static auto install_window_class(iTJSDispatch2* global) -> iTJSDispatch2*
	{
		return new gdi_window_class(global);
	}

	static tTVPAtInstallClass install_gdi_window
	(
		TJS_W("GDIWindow"),
		install_window_class,
		TJS_W("Window")
	);
}
