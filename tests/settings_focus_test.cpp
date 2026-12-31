// Real Dear ImGui frames on a hidden Vulkan window. No desktop input or persisted preferences.
#include <windows.h>
#include <imgui_window.hpp>
#include "../ui/view.hpp"
#include <iostream>

int main() {
    if (FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return 2;
    HWND hwnd = CreateWindowW(L"STATIC",L"Settings focus test",WS_OVERLAPPEDWINDOW,
        0,0,1280,800,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if (!hwnd) return 2;
    auto &g = *ImGui::CreateContext();
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    if (!imgui_window::initialize(hwnd)) return 2;
    int failures = 0;
    {
        View app;
        app.init(hwnd,true);
        app.fonts();
        auto frame = [&] {
            imgui_window::begin_frame(hwnd);
            app.draw();
            imgui_window::present();
        };
        auto settle = [&] { for (int i=0; i<6; ++i) frame(); };
        auto check = [&](bool ok,const char *label) {
            if (!ok) { std::cerr << "FAIL " << label << "\n"; ++failures; }
        };
        auto open = [&] { return !g.OpenPopupStack.empty() &&
            g.OpenPopupStack[0].Window == ImGui::FindWindowByName("Settings###preferences"); };
        auto clickField = [&](const char *label) {
            if (!open()) return false;
            auto *modal = g.OpenPopupStack[0].Window;
            // Locate the field by ID instead of assuming a font height or translation length.
            for (float dy=84; dy<modal->Size.y-80; dy+=8) {
                io.AddMousePosEvent(modal->Pos.x+480,modal->Pos.y+dy);
                frame();
                if (!open()) return false;
                auto *child = g.HoveredWindow;
                if (!child || !g.HoveredId || child->ParentWindow!=modal) continue;
                auto id = ImHashStr("##path",0,ImHashStr(label,0,child->ID));
                if (g.HoveredId!=id) continue;
                io.AddMouseButtonEvent(0,true);
                frame();
                io.AddMouseButtonEvent(0,false);
                frame();
                settle();
                return open() && g.ActiveId==id;
            }
            return false;
        };
        for (bool ide : {false,true}) {
            app.ide = ide;
            app.sideChat = true;
            app.focus = true;
            settle();
            app.showSettings(View::Page::Mcp);
            settle();
            check(open(),"MCP modal opens");
            check(clickField("Python"),"click keeps Python focused");
            io.AddInputCharactersUTF8("abc");
            settle();
            check(open() && app.draftSettings.mcp.python=="abc","typing stays in Python field");
            check(clickField("Workspace"),"second field keeps focus");
            io.AddInputCharactersUTF8("xyz");
            settle();
            check(open() && app.draftSettings.mcp.workspace=="xyz","workspace receives text");
            check(app.chats[app.chat].draft.empty(),"composer did not receive background input");
            io.AddKeyEvent(ImGuiKey_Escape,true);
            frame();
            io.AddKeyEvent(ImGuiKey_Escape,false);
            settle();
            check(!open(),"Escape still dismisses settings");
            app.showSettings(View::Page::Skills);
            settle();
            io.AddInputCharactersUTF8("test");
            settle();
            check(open() && app.skillQuery=="test","Skills search retains autofocus");
            io.AddKeyEvent(ImGuiKey_Escape,true);
            frame();
            io.AddKeyEvent(ImGuiKey_Escape,false);
            settle();
        }
        app.finishTranslations();
        app.artifact.clear();
        app.chatMarkdown.clear();
    }
    Artifact::releaseCache();
    imgui_window::shutdown();
    ImGui::DestroyContext();
    DestroyWindow(hwnd);
    CoUninitialize();
    std::cout << "Settings focus failures: " << failures << "\n";
    return failures ? 1 : 0;
}
