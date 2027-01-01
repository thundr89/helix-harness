#pragma once
#include <filesystem>
#include <stdexcept>
#include <windows.h>
#include <shlobj.h>

namespace helix {
inline std::filesystem::path local_data_dir() {
    wchar_t path[MAX_PATH]{};
    if (SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, path) != S_OK || !path[0])
        throw std::runtime_error("Local application data unavailable");
    return std::filesystem::path(path) / L"HELIX";
}
}
