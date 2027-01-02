#include "catalog.hpp"
#include <windows.h>
#include <filesystem>
namespace helix::i18n {
namespace {
const char *const *load(const wchar_t *file) {
    wchar_t exe[32768]{};
    DWORD n = GetModuleFileNameW(nullptr, exe, 32768);
    if (!n || n >= 32768) return nullptr;
    auto path = std::filesystem::path(exe).parent_path() / L"languages" / file;
    auto dll = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll) return nullptr;
    using Fn = const char *const *(*)(size_t);
    auto fn = reinterpret_cast<Fn>(GetProcAddress(dll, "helix_catalog_v1"));
    auto data = fn ? fn(detail::en.size()) : nullptr;
    if (!data) FreeLibrary(dll);
    return data; // Loaded catalogs must outlive all ImGui labels.
}
}
const char *lookup(Language language, Key key) {
    static const auto en = load(L"en.dll");
    static const auto de = load(L"de.dll");
    static const auto hu = load(L"hu.dll");
    auto i = static_cast<size_t>(key);
    if (i >= detail::en.size()) return "";
    if (language == Language::German && de) return de[i];
    if (language == Language::Hungarian && hu) return hu[i];
    return en ? en[i] : detail::en[i];
}
}
