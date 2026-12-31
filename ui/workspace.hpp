#pragma once
#include <windows.h>
#include "i18n/catalog.hpp"
#include <helix/guardrails.hpp>
#include <shobjidl.h>
#include <wrl/client.h>
#include <filesystem>
#include <fstream>
#include <string>

namespace workspace {
namespace fs = std::filesystem;

inline fs::path choose(HWND owner, const fs::path &start, const wchar_t *title) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IFileOpenDialog> dialog;
    ComPtr<IShellItem> initial, result;
    FILEOPENDIALOGOPTIONS flags{};
    PWSTR path = nullptr;
    if (SUCCEEDED(
            CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))) &&
        SUCCEEDED(dialog->GetOptions(&flags)) &&
        SUCCEEDED(dialog->SetOptions(flags | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST |
                                     FOS_NOCHANGEDIR))) {
        dialog->SetTitle(title);
        if (SUCCEEDED(SHCreateItemFromParsingName(start.c_str(), nullptr, IID_PPV_ARGS(&initial))))
            dialog->SetFolder(initial.Get());
        HRESULT hr = dialog->Show(owner);
        if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED))
            return {};
        if (SUCCEEDED(hr) && SUCCEEDED(dialog->GetResult(&result)) &&
            SUCCEEDED(result->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            fs::path selected(path);
            CoTaskMemFree(path);
            return selected;
        }
    }
    const auto *error = helix::i18n::label(helix::i18n::Key::UiCouldNotOpenTheFolder);
    MessageBoxW(owner, fs::path(std::u8string_view(reinterpret_cast<const char8_t *>(error))).c_str(), L"Helix", MB_ICONERROR);
    return {};
}

inline bool validName(const std::wstring &name) {
    if (name.empty() || name.back() == L'.' || name.back() == L' ' ||
        name.find_first_of(L"<>:\"/\\|?*") != std::wstring::npos)
        return false;
    for (auto c : name)
        if (c < 32)
            return false;
    auto stem = name.substr(0, name.find(L'.'));
    while (!stem.empty() && stem.back() == L' ')
        stem.pop_back();
    CharUpperBuffW(stem.data(), static_cast<DWORD>(stem.size()));
    return stem != L"CON" && stem != L"PRN" && stem != L"AUX" && stem != L"NUL" &&
           !(stem.size() == 4 && (stem.starts_with(L"COM") || stem.starts_with(L"LPT")) &&
             std::wstring_view(L"0123456789¹²³").find(stem.back()) != std::wstring_view::npos);
}

// Only single new entries are accepted. Never truncate an existing file.
inline bool createItem(const fs::path &root, const fs::path &target, bool folder) {
    if (!validName(target.filename().native()) || !helix::guardrails::within(root, target) ||
        !helix::guardrails::writable(root, target))
        return false;
    if (folder)
        return CreateDirectoryW(target.c_str(), nullptr) != 0;
    HANDLE h = CreateFileW(target.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    CloseHandle(h);
    return true;
}

// Keep history outside the project. Preserve the existing TOOL history at its original path.
inline fs::path historyDir(const fs::path &storage, const fs::path &home, const fs::path &root) {
    std::error_code ec;
    if (root == home || fs::equivalent(root, home, ec))
        return storage;
    auto base = storage / "workspaces";
    fs::create_directories(base, ec);
    if (ec)
        return {};
    for (unsigned i = 0; i < 100000; ++i) {
        auto dir = base / std::to_string(i);
        auto file = dir / "root.txt";
        if (fs::create_directory(dir, ec)) {
            auto path = root.u8string();
            std::ofstream out(file, std::ios::binary);
            out.write(reinterpret_cast<const char *>(path.data()), path.size());
            out.close();
            return out ? dir : fs::path{};
        }
        if (ec)
            return {};
        std::ifstream in(file, std::ios::binary);
        std::string path;
        if (std::getline(in, path) &&
            fs::equivalent(
                fs::path(std::u8string_view(reinterpret_cast<const char8_t *>(path.data()), path.size())),
                root, ec))
            return dir;
    }
    return {};
}
} // namespace workspace
