#include "tjsCommHead.h"
#include "Extension.h"

#include <windows.h>
#include <d3d9.h>

#include <set>
#include <string>

#include "BasicDrawDevice.h"
#include "WindowImpl.h"

namespace gdi_window
{
	static std::set<tTVPBasicDrawDevice*> gdi_devices{};

	class device_access : public tTVPBasicDrawDevice
	{
	public:
		inline auto target_window() noexcept -> HWND
		{
			return this->TargetWindow;
		}

		inline auto should_show() noexcept -> bool
		{
			return this->ShouldShow;
		}

		inline auto set_should_show(const bool value) noexcept -> void
		{
			this->ShouldShow = value;
		}

		inline auto d3d_device() noexcept -> IDirect3DDevice9*
		{
			return this->Direct3DDevice;
		}

		inline auto texture() noexcept -> IDirect3DTexture9*
		{
			return this->Texture;
		}

		inline auto present_params() noexcept -> const D3DPRESENT_PARAMETERS&
		{
			return this->D3dPP;
		}

		inline auto recreate() noexcept -> void
		{
			this->DestroyD3DDevice();
			this->EnsureDevice();
		}
	};

	static auto blit_to_window(const HWND window, const void* const bits, const int pitch,
		const int width, const int height) noexcept -> void
	{
		const bool is_invalid{ !window || width <= 0 || height <= 0 };
		if (is_invalid)
		{
			return;
		}

		BITMAPINFO info
		{
			.bmiHeader =
			{
				.biSize        = sizeof(BITMAPINFOHEADER),
				.biWidth       = width,
				.biHeight      = -height,
				.biPlanes      = 1,
				.biBitCount    = 32,
				.biCompression = BI_RGB,
			}
		};

		const HDC window_dc{ ::GetDC(window) };
		if (!window_dc)
		{
			return;
		}

		void*  dib_bits{};
		const HBITMAP dib
		{
			::CreateDIBSection
			(
				window_dc,
				&info,
				DIB_RGB_COLORS,
				&dib_bits,
				nullptr,
				0
			)
		};
		const bool has_dib{ dib && dib_bits };
		if (has_dib)
		{
			const int row_bytes{ width * 4 };
			for (int y{}; y < height; y++)
			{
				auto  dst{ static_cast<unsigned char*>(dib_bits) + static_cast<size_t>(row_bytes) * y };
				auto  src{ static_cast<const unsigned char*>(bits) + static_cast<size_t>(pitch) * y };
				std::memcpy(dst, src, static_cast<size_t>(row_bytes));
			}

			const HDC memory_dc{ ::CreateCompatibleDC(window_dc) };
			if (memory_dc)
			{
				const HGDIOBJ previous{ ::SelectObject(memory_dc, dib) };
				::BitBlt
				(
					window_dc,
					0,
					0,
					width,
					height,
					memory_dc,
					0,
					0,
					SRCCOPY
				);
				::SelectObject(memory_dc, previous);
				::DeleteDC(memory_dc);
			}
			::DeleteObject(dib);
		}
		::ReleaseDC(window, window_dc);
	}

	static auto gdi_show(tTVPBasicDrawDevice* const device_pointer) noexcept -> bool
	{
		static bool reported{ false };
		if (!reported)
		{
			reported = true;
		}
		const bool is_gdi_device{ gdi_devices.contains(device_pointer) };
		if (!reported || false) { }
		if (!is_gdi_device)
		{
			return false;
		}

		auto& device{ *static_cast<device_access*>(device_pointer) };
		IDirect3DDevice9* d3d{ device.d3d_device() };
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

		IDirect3DSurface9* system_surface{};
		const HRESULT create_result = d3d->CreateOffscreenPlainSurface
		(
			description.Width,
			description.Height,
			description.Format,
			D3DPOOL_SYSTEMMEM,
			&system_surface,
			nullptr
		);
		if (SUCCEEDED(create_result))
		{
			if (SUCCEEDED(d3d->GetRenderTargetData(back_buffer, system_surface)))
			{
				D3DLOCKED_RECT locked{};
				if (SUCCEEDED(system_surface->LockRect(&locked, nullptr, D3DLOCK_READONLY)))
				{
					gdi_window::blit_to_window
					(
						window,
						locked.pBits,
						static_cast<int>(locked.Pitch),
						static_cast<int>(description.Width),
						static_cast<int>(description.Height)
					);
					system_surface->UnlockRect();
				}
			}
			system_surface->Release();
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

		auto device{ dynamic_cast<tTVPBasicDrawDevice*>(window->GetDrawDevice()) };
		if (!device)
		{
			return;
		}

		gdi_devices.insert(device);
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
				{
					char name_buffer[256]{};
					::WideCharToMultiByte(CP_UTF8, 0, param[1]->GetString(), -1, name_buffer, 255, nullptr, nullptr);
					tTJSNI_Window* probe{};
					const bool has{ TJS_SUCCEEDED(objthis->NativeInstanceSupport(TJS_NIS_GETINSTANCE,
						tTJSNC_Window::ClassID, reinterpret_cast<iTJSNativeInstance**>(&probe))) && probe };
				}

				const bool is_set{ static_cast<tjs_int>(*param[0]) != 0 };
				const ttstr name{ param[1]->GetString() };
				iTJSDispatch2* property{ param[2]->AsObject() };

				tTJSVariant window_value;
				if (!script_global || TJS_FAILED(script_global->PropGet(0, TJS_W("Window"),
					nullptr, &window_value, script_global)))
				{
					if (result)
					{
						*result = static_cast<tjs_int>(0);
					}
					return TJS_S_OK;
				}

				iTJSDispatch2* base{ window_value.AsObjectNoAddRef() };
				if (!base || !property)
				{
					if (result)
					{
						*result = static_cast<tjs_int>(0);
					}
					return TJS_S_OK;
				}

				tTJSVariant value;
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
