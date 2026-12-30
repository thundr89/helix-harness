// Standalone helper using the RTSS SDK profile interface. Never load RTSS DLLs into Helix.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <string>
#include <string_view>

int wmain(int argc, wchar_t **argv) {
    if (argc != 3) return 2;
    const std::wstring_view target(argv[1]), action(argv[2]);
    const char *exe = target == L"helix" ? "Helix.exe" :
                      target == L"opencode" ? "opencode-desktop.exe" : nullptr;
    if (!exe || (action != L"status" && action != L"hide" && action != L"show")) return 2;
    wchar_t path[MAX_PATH]{};
    DWORD bytes = sizeof path;
    if (RegGetValueW(HKEY_LOCAL_MACHINE,L"SOFTWARE\\WOW6432Node\\Unwinder\\RTSS",L"InstallDir",
                     RRF_RT_REG_SZ,nullptr,path,&bytes) != ERROR_SUCCESS) return 3;
    std::wstring dll = std::wstring(path)+L"\\RTSSHooks64.dll";
    HMODULE rtss = LoadLibraryExW(dll.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!rtss) return 3;
    using Profile = void (*)(LPCSTR);
    using Property = BOOL (*)(LPCSTR,LPBYTE,DWORD);
    auto load = reinterpret_cast<Profile>(GetProcAddress(rtss,"LoadProfile"));
    auto save = reinterpret_cast<Profile>(GetProcAddress(rtss,"SaveProfile"));
    auto get = reinterpret_cast<Property>(GetProcAddress(rtss,"GetProfileProperty"));
    auto set = reinterpret_cast<Property>(GetProcAddress(rtss,"SetProfileProperty"));
    auto refresh = reinterpret_cast<void(*)()>(GetProcAddress(rtss,"UpdateProfiles"));
    if(!load||!save||!get||!set||!refresh) return 3;
    // Keep detection, frame limiting and other settings unchanged.
    DWORD enabled=0;
    auto read=[&]{
        load(exe);
        return get("EnableOSD",reinterpret_cast<LPBYTE>(&enabled),sizeof enabled)!=FALSE;
    };
    if(!read())return 4;
    if(action==L"status"){
        std::printf("%s EnableOSD=%lu\n",exe,enabled);
        return enabled?11:10;
    }
    const DWORD desired = action==L"show"?1:0;
    if(enabled==desired)return 0;
    DWORD setting=desired;
    if(!set("EnableOSD",reinterpret_cast<LPBYTE>(&setting),sizeof setting)) return 4;
    save(exe);
    load(""); // invalidate the local selection before checking the saved setting
    if(!read()||enabled!=desired)return 5;
    refresh();
    return 0;
}