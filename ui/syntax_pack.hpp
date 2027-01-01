#pragma once
#include <TextEditor.h>
#include <filesystem>
#include <windows.h>
namespace syntax_pack {
using L = TextEditor::LanguageDefinition;
inline HMODULE module() {
    static HMODULE dll = []() -> HMODULE {
        wchar_t exe[32768]{};
        auto n = GetModuleFileNameW(nullptr,exe,32768);
        if (!n || n>=32768) return nullptr;
        auto file = std::filesystem::path(exe).parent_path()/L"syntax"/L"languages.dll";
        return LoadLibraryExW(file.c_str(),nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    }();
    return dll;
}
inline const L &get(int id) {
    static const L plain = []{L l; l.mName="Text"; return l;}();
    using Fn = const L *(*)(size_t,int);
    static auto fn = module() ? reinterpret_cast<Fn>(GetProcAddress(module(),"helix_syntax_v1")) : nullptr;
    if (fn) if (auto d=fn(sizeof(L),id)) return *d;
    return plain;
}
inline int detect(const std::filesystem::path &path) {
    auto ext=path.extension().wstring();
    CharLowerBuffW(ext.data(),DWORD(ext.size()));
    if (ext==L".cpp" || ext==L".hpp" || ext==L".h" || ext==L".cxx" || ext==L".cc" || ext==L".hxx") return 1;
    if (ext==L".c") return 2;
    if (ext==L".cs") return 3;
    if (ext==L".py" || ext==L".pyw" || ext==L".pyi") return 4;
    if (ext==L".glsl" || ext==L".vert" || ext==L".frag") return 5;
    if (ext==L".hlsl") return 6;
    if (ext==L".sql") return 7;
    if (ext==L".lua") return 8;
    using Fn = int (*)(const wchar_t *);
    static auto fn = module() ? reinterpret_cast<Fn>(GetProcAddress(module(),"helix_detect_v1")) : nullptr;
    return fn ? fn(path.c_str()) : 0;
}
}
