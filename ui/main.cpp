#include <imgui_window.hpp>
#include "view.hpp"
#include <cstdio>

static View app;

static LONG WINAPI helixCrashFilter(EXCEPTION_POINTERS *info) {
    try {
        fs::path dir = helix::local_data_dir() / "logs";
        error_code ec;
        fs::create_directories(dir, ec);
        FILE *f = nullptr;
        if (_wfopen_s(&f, (dir / "crash.log").c_str(), L"a") == 0 && f) {
            const DWORD code = info && info->ExceptionRecord ? info->ExceptionRecord->ExceptionCode : 0;
            void *addr = info && info->ExceptionRecord ? info->ExceptionRecord->ExceptionAddress : nullptr;
            wchar_t modPath[MAX_PATH] = L"<unknown>";
            HMODULE mod = nullptr;
            uintptr_t offset = 0;
            if (addr && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                           reinterpret_cast<LPCWSTR>(addr), &mod) && mod) {
                GetModuleFileNameW(mod, modPath, MAX_PATH);
                offset = reinterpret_cast<uintptr_t>(addr) - reinterpret_cast<uintptr_t>(mod);
            }
            SYSTEMTIME st{};
            GetLocalTime(&st);
            std::fprintf(f, "[%04u-%02u-%02u %02u:%02u:%02u] CRASH code=0x%08lX addr=%p module=%ls+0x%llX\n",
                         st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
                         static_cast<unsigned long>(code), addr, modPath,
                         static_cast<unsigned long long>(offset));
            std::fflush(f);
            std::fclose(f);
        }
    } catch (...) {
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static LRESULT WINAPI windowProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (imgui_window::handle_message(hWnd, msg, wParam, lParam))
        return 1;
    switch (msg) {
    case WM_CLOSE:
        if (app.close())
            PostQuitMessage(0);
        return 0;
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO *>(lParam)->ptMinTrackSize = {900, 610};
        return 0;
    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED)
            imgui_window::resize(LOWORD(lParam), HIWORD(lParam));
        return 0;
    case WM_SYSCOMMAND:
        if ((wParam & 0xfff0) == SC_KEYMENU)
            return 0;
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR args, int show) {
    SetUnhandledExceptionFilter(helixCrashFilter);
    // Exercise this executable's actual linked backend without touching user settings.
    if (std::wstring_view(args).starts_with(L"--check-model ")) {
        int count=0;
        auto argv=CommandLineToArgvW(GetCommandLineW(),&count);
        if (!argv || count!=3) { if(argv) LocalFree(argv); return 2; }
        auto path=utf(fs::path(argv[2]));
        LocalFree(argv);
        auto report=[](const std::string &text) {
            DWORD written=0;
            WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),text.data(),DWORD(text.size()),&written,nullptr);
        };
        try {
            for (const auto &provider : helix::ui_backend::providers()) {
                if (provider.id != (path.ends_with(".strata") ? "strata" : "basalt")) continue;
                auto selection=provider.defaults();
                selection.model=path;
                auto engine=provider.create(selection);
                auto result=engine->load_model(provider.configuration(selection));
                if (!result.ok) {report(result.error+"\n"); return 1;}
                report(provider.name + " loaded, context="+std::to_string(engine->get_context_capacity())+"\n");
                engine->unload_model();
                return 0;
            }
        } catch(const std::exception &e) {report(std::string(e.what())+"\n");}
        return 1;
    }
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = windowProc;
    wc.hInstance = instance;
    wc.lpszClassName = L"HelixUI";
    if (!RegisterClassExW(&wc))
        return 1;
    HWND hwnd = CreateWindowW(wc.lpszClassName, L"Helix", WS_OVERLAPPEDWINDOW, 100, 100, 1280, 800, nullptr,
                              nullptr, instance, nullptr);
    if (!hwnd)
        return 1;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    ImGui::StyleColorsDark();
    if (!imgui_window::initialize(hwnd)) {
        MessageBoxW(hwnd, L"Could not initialize the Vulkan UI.", L"Helix", MB_ICONERROR);
        ImGui::DestroyContext();
        DestroyWindow(hwnd);
        return 1;
    }

    local::mediaStatus();
    app.init(hwnd, wcsstr(args, L"--preview") != nullptr);
    if (wcsstr(args, L"--dark"))
        app.dark = true;
    if (wcsstr(args, L"--ide"))
        app.ide = true;
    if (wcsstr(args, L"--settings")) {
        auto page = wcsstr(args, L"--settings=skills") ? View::Page::Skills
                  : wcsstr(args, L"--settings=backends") ? View::Page::Backend
                  : wcsstr(args, L"--settings=guardrails") ? View::Page::Guardrails
                  : wcsstr(args, L"--settings=general") ? View::Page::General
                  : app.ide ? View::Page::Editor : View::Page::Agent;
        app.showSettings(page);
    }
    app.fonts();
    if (app.preview) {
        if (wcsstr(args, L"--git")) app.showGit();
        if (auto archive=wcsstr(args,L"--archive=")) {
            std::wstring name(archive+10);
            app.openLocal(app.root/name.substr(0,name.find(L' ')));
        }
        const wchar_t *arg = wcsstr(args, L"--artifact=");
        if (arg) {
            std::wstring name(arg + 11);
            if (name.starts_with(L'"')) name = name.substr(1, name.find(L'"',1)-1);
            else name = name.substr(0, name.find(L' '));
            app.artifact.open(app.root, app.root / name);
        }
    }
    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);

    MSG msg{};
    while (msg.message != WM_QUIT) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT)
                break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (msg.message == WM_QUIT)
            break;
        if (IsIconic(hwnd)) app.pollTranslationRelease();
        else {
            imgui_window::begin_frame(hwnd);
            app.draw();
            imgui_window::present();
        }
        MsgWaitForMultipleObjects(0, nullptr, FALSE,
                                  IsIconic(hwnd) ? 140
                                  : app.llm.busy ? 8
                                                 : 32,
                                  QS_ALLINPUT);
    }
    app.downloadCancel.store(true);
    app.finishTranslations();
    app.chatMarkdown.clear();
    app.artifact.clear();
    app.editorPreview.clear();
    Artifact::releaseCache();
    app.llm.unload();
    imgui_window::shutdown();
    ImGui::DestroyContext();
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, instance);
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}
