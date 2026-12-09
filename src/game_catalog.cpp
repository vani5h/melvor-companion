#include "game_catalog.hpp"

#include <windows.h>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <winrt/Windows.Foundation.Collections.h>

#undef GetObject // Win32 GDI macro, also the WinRT JSON method name.

namespace companion {
namespace {

// Godot embeds its resource pack in a PE section. Seek directly to its directory
// and read just the base package. Offsets below are relative to the pack section.
std::string base_package(const std::filesystem::path& game) {
    std::ifstream file(game, std::ios::binary);
    auto read = [&]<class T>(T& value) {
        if (!file.read(reinterpret_cast<char*>(&value), sizeof(value))) throw std::runtime_error("Unreadable game package");
    };
    IMAGE_DOS_HEADER dos{};
    read(dos);
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0) throw std::runtime_error("Invalid game executable");
    file.seekg(dos.e_lfanew);
    DWORD signature{};
    read(signature);
    IMAGE_FILE_HEADER pe{};
    read(pe);
    if (signature != IMAGE_NT_SIGNATURE) throw std::runtime_error("Invalid PE header");
    file.seekg(pe.SizeOfOptionalHeader, std::ios::cur);
    IMAGE_SECTION_HEADER section{};
    for (unsigned i=0; i<pe.NumberOfSections; ++i) {
        read(section);
        if (std::memcmp(section.Name,"pck\0",4) != 0) continue;
        const std::uint64_t size=section.SizeOfRawData, start=section.PointerToRawData;
        file.seekg(start);
        std::uint32_t header[6]{};
        read(header);
        std::uint64_t base{}, directory{};
        read(base); read(directory);
        if (header[0]!=0x43504447 || header[1]!=4 || header[5]!=2 || directory>=size || base>=size) break;
        file.seekg(start+directory);
        std::uint32_t count{};
        read(count);
        if (count>200000) break;
        for (unsigned j=0; j<count; ++j) {
            std::uint32_t length{};
            read(length);
            if (!length || length>4096) break;
            std::string name(length,'\0');
            file.read(name.data(),length);
            std::uint64_t offset{}, bytes{};
            read(offset); read(bytes);
            file.seekg(16,std::ios::cur); // MD5
            std::uint32_t flags{};
            read(flags);
            if (name.c_str()!=std::string_view("Data/Packages/MelvorBase.json")) continue;
            if (flags || offset>size-base || bytes>size-base-offset || bytes>64*1024*1024) break;
            file.seekg(start+base+offset);
            std::string json(static_cast<size_t>(bytes),'\0');
            if (file.read(json.data(),static_cast<std::streamsize>(bytes))) return json;
            break;
        }
        break;
    }
    throw std::runtime_error("Unsupported Melvor game data package");
}

} // namespace

winrt::Windows::Data::Json::JsonObject read_game_catalog(const std::filesystem::path& game) {
    return winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(base_package(game)));
}

winrt::Windows::Data::Json::JsonObject base_game_object(
    const winrt::Windows::Data::Json::JsonObject& objects,const wchar_t* kind,std::wstring_view id) {
    constexpr std::wstring_view prefix=L"MelvorBase:";
    if (!id.starts_with(prefix)) throw std::runtime_error("Unsupported game data namespace");
    for (const auto& value : objects.GetNamedArray(kind)) {
        const auto definition=value.GetObject();
        if (definition.GetNamedString(L"Id")==id.substr(prefix.size())) return definition;
    }
    throw std::runtime_error("Object missing from the game catalog");
}

} // namespace companion
