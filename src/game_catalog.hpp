#pragma once

#include <filesystem>
#include <string_view>
#include <winrt/Windows.Data.Json.h>

namespace companion {

winrt::Windows::Data::Json::JsonObject read_game_catalog(const std::filesystem::path& game);
winrt::Windows::Data::Json::JsonObject base_game_object(
    const winrt::Windows::Data::Json::JsonObject& objects,const wchar_t* kind,std::wstring_view id);

} // namespace companion
