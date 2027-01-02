// Real Dear ImGui frames on a hidden Vulkan window. No desktop input or persisted preferences.
#include <windows.h>
#include <imgui_window.hpp>
#include "../ui/view.hpp"
#include <iostream>

int main(int argc, char **argv) {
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
        check(std::string(helix::i18n::lookup(helix::i18n::Language::Hungarian,helix::i18n::Key::AgentWarning)).starts_with("Az agent"),"Hungarian resource");
        check(int(View::Page::About)>int(View::Page::Mcp),"About follows MCP");
        for(auto &job:app.loading) job.done.wait();
        app.pollLoads();
        app.docs.clear();
        app.ide=true;
        app.sideChat=true;
        app.docs.push_back(std::make_unique<Document>(app.root/"demo.md","# Hello\nworld"));
        app.active=0;
        auto &doc=*app.docs.front();
        doc.editor.SetSelection({0,2},{0,7});
        doc.editor.ReplaceSelection("Test");
        check(doc.contents().starts_with("# Test"),"replace selection");
        doc.editor.Undo();
        check(doc.contents().starts_with("# Hello"),"undo replacement");
        doc.editor.Redo();
        check(doc.contents().starts_with("# Test"),"redo replacement");
        app.attachDoc();
        check(!app.chats[app.chat].attachment.empty(),"attach active editor buffer");
        app.chats[app.chat].attachment.clear();
        app.chats[app.chat].filename.clear();
        settle();
        app.focus=true;
        settle();
        io.AddInputCharactersUTF8("@");
        settle();
        check(!g.OpenPopupStack.empty(),"at sign opens reference list");
        if (!g.OpenPopupStack.empty()) {
            auto pos=g.OpenPopupStack.back().Window->Pos;
            io.AddMousePosEvent(pos.x+18,pos.y+12);
            frame();io.AddMouseButtonEvent(0,true);frame();io.AddMouseButtonEvent(0,false);settle();
            check(app.chats[app.chat].attachment.starts_with("# Test"),"mention attaches unsaved buffer");
        }
        check(app.chats[app.chat].draft=="@demo.md ","mention displays path");
        ImGui::ClearActiveID();
        app.focus=false;
        app.chats[app.chat].draft.clear();
        app.chats[app.chat].attachment.clear();
        app.chats[app.chat].filename.clear();
        auto tab=std::make_unique<Document>(doc.path,std::string{});
        tab->markdownPreview=true;
        app.docs.push_back(std::move(tab));
        app.active=1;
        settle();
        check(app.editorPreview.markdown.starts_with("# Test"),"preview reflects unsaved source");
        app.docs.clear();
        app.active=0;
        auto initialRoot=app.root;
        app.root=initialRoot.parent_path();
        app.showGit();
        check(std::find(app.tools.repositories.begin(),app.tools.repositories.end(),initialRoot)!=app.tools.repositories.end(),"repository in parent workspace");
        if(app.tools.job.valid()) app.tools.job.wait();
        app.pollTools();
        app.tools.gitOpen=false;
        app.root=initialRoot;
        TurnDetails events;
        events.event("call","Authorization: Bearer abc");
        check(events.tools.front().second=="[redacted]","sensitive tool text hidden");
        auto &row=app.chats[app.chat];
        row.messages.push_back({Role::Assistant,{}});
        app.llm.busy=true;
        app.llm.poll(row);
        check(!row.details.at(row.messages.size()-1).requested && !row.details.at(row.messages.size()-1).start,
              "no thinking clock during model loading");
        helix::RequestMetrics completed{};
        completed.prompt_tokens = 20;
        completed.generated_tokens = 5;
        completed.prefill_tokens_per_sec = 125.0;
        completed.tokens_per_sec = 25.0;
        app.llm.recordRequest("chat", completed);
        check(!app.llm.prefillHist.empty() && app.llm.prefillHist.back() == 125.f &&
              app.llm.decodeHist.back() == 25.f && app.llm.recentRequests.front().promptTok == 20,
              "completed Strata request populates monitor");
        app.llm.detail.start=GetTickCount64();
        app.llm.detail.requested=true;
        app.llm.detail.append("Published test reasoning");
        app.llm.detail.event("> test","{}");
        app.llm.detail.event("< test","result");
        app.llm.pending="Only answer";
        app.llm.poll(row);
        app.llm.busy=false;
        settle();
        check(row.messages.back().content=="Only answer" && row.details.at(row.messages.size()-1).tools.size()==2 &&
              row.details.at(row.messages.size()-1).reasoning=="Published test reasoning","turn details outside answer");
        row.messages.pop_back();
        row.details.clear();
        for (bool ide : {false,true}) {
            app.ide = ide;
            app.sideChat = true;
            app.focus = true;
            settle();
#ifdef HELIX_NATIVE_TRANSLATOR
            if (argc == 2 && std::string_view(argv[1]) == "--translation-packs") {
                app.translatePreviews = true;
                app.activeTranslation = ide ? local::TranslationPack::French : local::TranslationPack::German;
                auto &composer = app.chats[app.chat];
                const std::string original = ide ? "Le programme ne peut pas trouver le fichier." :
                                                   "Das Programm kann die Datei nicht finden.";
                composer.draft = original;
                app.startDraftTranslation(composer, false);
                if (app.draftTask.valid()) app.draftTask.wait();
                settle();
                check(composer.draftBeforeEnglish == original && composer.draft.find("file") != std::string::npos,
                      "inline draft translated with selected pack and original retained");
                ImGui::ClearActiveID();
                composer.draftBeforeEnglish.reset();
                composer.draft.clear();
                app.stopTranslations();
                settle();
            }
#endif
            app.showSettings(View::Page::Languages);
            settle();
            check(open() && int(View::Page::Languages) == int(View::Page::Editor) + 1, "Languages below IDE");
            check(std::string_view(helix::i18n::lookup(helix::i18n::Language::German,
                  helix::i18n::Key::Languages)) == "Sprachen", "German language module");
            io.AddKeyEvent(ImGuiKey_Escape, true);
            frame();
            io.AddKeyEvent(ImGuiKey_Escape, false);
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
        auto testRoot=std::filesystem::temp_directory_path()/("helix-save-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));
        if (std::filesystem::create_directory(testRoot)) {
            Document sample(testRoot/"source.md","original");
            sample.workspaceRoot=testRoot;
            auto newFile=testRoot/"example.py";
            check(sample.writeNewFile(newFile.c_str(),"new text"),"save as new file");
            check(!sample.writeNewFile(newFile.c_str(),"other text") && readFile(newFile)=="new text","existing file protected");
            check(sample.editor.GetLanguageDefinition().mName=="Python","detect new extension");
            sample.languageId=3;
            sample.applySyntax();
            check(sample.editor.GetLanguageDefinition().mName=="C#","explicit syntax override");
            app.chats[app.chat].draft.clear();
            app.chats[app.chat].filename.clear();
            check(app.changeWorkspace(testRoot,false) && std::filesystem::equivalent(app.root,testRoot),"switch workspace");
            check(app.changeWorkspace(initialRoot,false),"return to original workspace");
            std::filesystem::remove(newFile);
            std::filesystem::remove(testRoot);
        } else check(false,"create save fixture");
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
