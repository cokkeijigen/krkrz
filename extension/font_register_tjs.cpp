#include <iostream>
#include <font_register.hpp>
#include <extension_tjs.hpp>

namespace font_register_tjs
{
	struct path_list : public std::vector<ttstr>
	{
		using std::vector<ttstr>::vector;
		~path_list() noexcept
		{
			winfont::unregister_private_font();
			this->remove_all();
		}

		auto add(ttstr&& path) noexcept -> void
		{
			this->push_back(std::move(path));
		}

		auto remove_last() noexcept -> void
		{
			if (this->empty())
			{
				return;
			}
			::DeleteFileW(this->back().c_str());
			this->pop_back();
		}

		auto remove(std::wstring_view path) noexcept -> void
		{
			if (path.empty() || this->empty())
			{
				return;
			}

			for (auto it = this->begin(); it != this->end(); it++)
			{
				const std::wstring_view _path{ it->c_str(), static_cast<size_t>(it->length()) };
				if (_path == path)
				{
					::DeleteFileW(it->c_str());
					this->erase(it);
					return;
				}
			}
		}

		auto remove_all() noexcept -> void
		{
			if (this->empty())
			{
				return;
			}

			for (const ttstr& file : *this)
			{
				::DeleteFileW(file.c_str());
			}
			this->clear();
		}

	} temp_path_list{};

	/**
	 * @param  fontid / alias
	 * @return void
	 */
	auto TJS_INTF_METHOD unregister_private_font(tTJSVariant*, tjs_int numparams, tTJSVariant** param, iTJSDispatch2*) noexcept -> tjs_error
	{
		if (numparams >= 1 && param != nullptr)
		{
			switch (param[0]->Type())
			{
			case tvtString:
			{
				const std::wstring_view alias{ param[0]->GetString() };
				if (!alias.empty())
				{
					const winfont::fontid_t fontid{ winfont::get_private_fontid(alias)     };
					const std::wstring        path{ winfont::get_private_font_path(fontid) };
					if (winfont::unregister_private_font(alias) <= 0)
					{
						font_register_tjs::temp_path_list.remove(path);
					}
				}
				break;
			}
			case tvtInteger:
			{
				const auto       fontid{ static_cast<winfont::fontid_t>((*param[0]).AsInteger()) };
				const std::wstring path{ winfont::get_private_font_path(fontid) };

				winfont::unregister_private_font(winfont::fontid_t(fontid));
				font_register_tjs::temp_path_list.remove(path);
				break;
			}
			};
		}
		else
		{
			winfont::unregister_private_font();
			font_register_tjs::temp_path_list.remove_all();
		}
		return TJS_S_OK;
	}

	/**
	 * @param  fontFileName
	 * @param  fontAlias
	 * @param  extract
	 * @return fontid
	 */
	auto TJS_INTF_METHOD register_private_font(tTJSVariant* result, tjs_int numparams, tTJSVariant** param, iTJSDispatch2*) noexcept -> tjs_error
	{
		if (numparams < 1)
		{
			return TJS_E_BADPARAMCOUNT;
		}

		const ttstr filename{ ::TVPGetPlacedPath(*param[0]) };
		if (!filename.IsEmpty())
		{
			const ttstr localname{ ::TVPGetLocallyAccessibleName(filename) };
			if (!localname.IsEmpty())
			{
				std::wstring_view alias{};
				if (numparams >= 2 && param[1]->Type() == tvtString)
				{
					alias = param[1]->GetString();
				}
				const std::wstring_view file{ localname.c_str(), static_cast<size_t>(localname.length()) };
				*result = static_cast<tjs_int64>(winfont::register_private_font(file, false, alias));
				return TJS_S_OK;
			}
			else
			{
				const bool extract{ numparams >= 3 && static_cast<tjs_int>(*param[2]) };
				if (extract)
				{
					IStream* const in{ ::TVPCreateIStream(filename, TJS_BS_READ) };
					if (in != nullptr)
					{
						ttstr temp{ ::TVPGetTemporaryName() };
						const HANDLE hFile{ ::CreateFileW
						(
							temp.c_str(),
							GENERIC_WRITE,
							FILE_SHARE_READ,
							nullptr,
							CREATE_ALWAYS,
							FILE_ATTRIBUTE_NORMAL,
							nullptr
						)};
						
						if (hFile != INVALID_HANDLE_VALUE)
						{
							std::vector<uint8_t> buffer{};
							buffer.resize(1024 * 16);

							DWORD size{};
							while (in->Read(buffer.data(), buffer.size(), &size) == S_OK && size > 0)
							{
								::WriteFile(hFile, buffer.data(), size, &size, nullptr);
							}

							::CloseHandle(hFile);
							in->Release();
						}
						else
						{
							in->Release();
							if (result != nullptr) 
							{
								*result = static_cast<tjs_int64>(0);
							}
							return TJS_S_OK;
						}
						
						std::wstring_view alias{};
						if (param[1]->Type() == tvtString) 
						{
							alias = param[1]->GetString();
						}

						const std::wstring_view   file{ temp.c_str(), static_cast<size_t>(temp.length())   };
						const winfont::fontid_t fontid{ winfont::register_private_font(file, false, alias) };
						if (fontid != 0) 
						{
							font_register_tjs::temp_path_list.add(std::move(temp));
						}
						else 
						{
							::DeleteFileW(temp.c_str());
						}
						if (result != nullptr) 
						{
							*result = static_cast<tjs_int64>(fontid);
						}
						return TJS_S_OK;
					}
				}
				else
				{
					IStream* const in{ ::TVPCreateIStream(filename, TJS_BS_READ) };
					if (in != nullptr)
					{
						STATSTG stat{};
						in->Stat(&stat, STATFLAG_NONAME);

						std::vector<uint8_t> buffer{};
						buffer.resize(stat.cbSize.QuadPart);

						ULONG size{};
						if (in->Read(buffer.data(), buffer.size(), &size) == S_OK)
						{
							std::wstring_view alias{};
							if (numparams >= 2 && param[1]->Type() == tvtString)
							{
								alias = param[1]->GetString();
							}
							if (result != nullptr) 
							{
								*result = static_cast<tjs_int64>(winfont::register_private_font(buffer, alias));
							}
							return TJS_S_OK;
						}
					}
				}
			}
		}

		if (result != nullptr) 
		{
			*result = static_cast<tjs_int64>(0);
		}
		return TJS_S_OK;
	}

	/**
	 * @param  fontid / alias
	 * @return String
	 */
	auto TJS_INTF_METHOD get_private_font_name(tTJSVariant* result, tjs_int numparams, tTJSVariant** param, iTJSDispatch2*) noexcept -> tjs_error
	{
		if (numparams < 1)
		{
			return TJS_E_BADPARAMCOUNT;
		}

		switch (param[0]->Type())
		{
		case tvtString:
		{
			const std::wstring_view alias{ param[0]->GetString() };
			if (alias.empty())
			{
				if (result != nullptr) 
				{
					*result = ttstr{};
				}
			}
			else
			{
				const std::wstring name{ winfont::get_private_font_name(alias) };
				if (name.empty())
				{
					if (result != nullptr)
					{
						*result = ttstr{};
					}
				}
				else
				{
					if (result != nullptr) 
					{
						*result = ttstr{ name.c_str(), static_cast<int>(name.size()) };
					}
				}
			}
			break;
		}
		case tvtInteger:
		{
			const auto        value{ static_cast<winfont::fontid_t>((*param[0]).AsInteger()) };
			const std::wstring name{ winfont::get_private_font_name(value) };
			if (name.empty())
			{
				if (result != nullptr)
				{
					*result = ttstr{};
				}
			}
			else
			{
				if (result != nullptr)
				{
					*result = ttstr{ name.c_str(), static_cast<int>(name.size()) };
				}
			}
			break;
		}
		default:
		{
			if (result != nullptr) 
			{
				*result = ttstr{};
			}
			break;
		}
		}
		return TJS_S_OK;
	}

}
