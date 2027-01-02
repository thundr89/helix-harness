#include <imgui_window.hpp>
#include "../ui/view.hpp"
#include <iostream>

int main() {
    if (FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return 2;
    HWND hwnd=CreateWindowW(L"STATIC",L"Artifact test",WS_OVERLAPPEDWINDOW,
                             0,0,1280,800,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if(!hwnd)return 2;
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename=nullptr;
    if(!imgui_window::initialize(hwnd))return 2;
    int passed=0,failed=0;
    auto check=[&](bool ok,const char* name){
        if(ok)++passed;
        else {++failed;std::cerr<<"FAIL "<<name<<"\n";}
    };
    {
        View app;
        app.init(hwnd,true);
        app.fonts();
        auto &a=app.artifact;
        auto frame=[&](uint64_t id){
            imgui_window::begin_frame(hwnd);
            app.draw();
            imgui_window::present();
            for(auto *list:ui::GetDrawData()->CmdLists)
                for(auto &cmd:list->CmdBuffer)
                    if(cmd.GetTexID()==id && cmd.ElemCount>=6)return true;
            return false;
        };
        auto imageId=[&]()->uint64_t{
            return a.pictures.empty()||!a.pictures[0].texture ? 0:a.pictures[0].texture->id;
        };
        {
            const string sample = "# File\n```json\n{}\n```\nEnd of file\n";
            const string quoted = "```markdown\n" + sample;
            a.chatText(quoted, app.root);
            check(a.blocks.size() == 1 && a.blocks.front().kind == Artifact::Code &&
                  a.blocks.front().text == sample, "nested JSON while streaming Markdown");
            a.chatText(quoted + "```\nAfter", app.root);
            check(a.blocks.size() == 2 && a.blocks.front().text == sample &&
                  a.blocks.back().text == "After", "chat resumes after quoted Markdown");
            a.reply(app.root, "````diff\n```\n+one\n````\nAfter");
            check(a.blocks.size() == 2 && a.blocks.front().text == "```\n+one\n" &&
                  a.blocks.back().text == "After", "long diff fences keep shorter markers");
            a.reply(app.root, "~~~md\n~~~cpp\nint x;\n~~~\nTail\n~~~");
            check(a.blocks.size() == 1 && a.blocks.front().text == "~~~cpp\nint x;\n~~~\nTail\n",
                  "nested tilde fences in preview");
        }
        a.open(app.root,app.root/"ui/ARTIFACT.md");
        check(a.error.empty()&&!a.blocks.empty()&&a.blocks.front().kind==Artifact::Heading,"heading");
        check(any_of(a.blocks.begin(),a.blocks.end(),[](auto& b){return b.kind==Artifact::Table;}),"table");
        check(any_of(a.blocks.begin(),a.blocks.end(),[](auto& b){return b.kind==Artifact::Code;}),"code fence");
        auto id=imageId();
        frame(id);
        check(id&&frame(id),"embedded Vulkan image");
        a.source=true;
        check(!frame(id),"source mode");
        app.dark=true;
        a.open(app.root,app.root/"ui/ide-dark.png");
        id=imageId();
        check(a.standalone()&&id&&frame(id),"standalone dark preview");
        a.zoom=2;
        check(frame(id),"image zoom");
        a.archived("image.png",readFile(app.root/"ui/agent.png"),true);
        id=imageId();
        check(a.standalone()&&id&&frame(id),"archive image");
        a.archived("readme.md","# Document\n![blocked](ui/agent.png)",false);
        check(a.pictures.size()==1&&!imageId(),"archive document isolation");
        a.reply(app.root,"# Test\n![external](https://example.invalid/x.png)\n![outside](../x.png)\n![missing](missing.png)");
        check(a.pictures.size()==3&&all_of(a.pictures.begin(),a.pictures.end(),[](auto& p){return !p.texture&&!p.error.empty();}),"blocked and missing images");
        a.open(app.root,app.root.parent_path()/"outside.md");
        check(!a.error.empty()&&a.markdown.empty(),"outside document");
        a.clear();
        app.chats[0].messages.push_back({Role::Assistant,"# Hello\n![image](ui/agent.png)"});
        frame(0);
        check(!app.chatMarkdown.empty() && !app.chatMarkdown[0].blocks.empty() &&
              app.chatMarkdown[0].blocks.front().kind == Artifact::Heading &&
              app.chatMarkdown[0].pictures.size() == 1 && app.chatMarkdown[0].pictures[0].texture, "inline Markdown workspace thumbnail");
        app.chats[0].messages[0].content += "\n- **bold** and `code`\n~~~cpp\nint x;\n~~~\nA|B\n---|---\n1|2";
        frame(0);
        check(!app.chatMarkdown[0].blocks.empty() && app.chatMarkdown[0].blocks.back().kind == Artifact::Table &&
              app.chatMarkdown[0].markdown == app.chats[0].messages[0].content, "incremental chat formatting");
        app.toggleArtifact();
        id=imageId();
        check(a.title=="Agent response"&&id&&frame(id),"chat preview");
        app.newChat();
        check(!a.visible&&a.pictures.empty(),"chat isolation");
        for(int i=0;i<16;++i){
            a.open(app.root,app.root/"ui/agent.png");
            id=imageId();
            check(id&&frame(id),"texture reuse");
            a.clear();
        }
    }
    Artifact::releaseCache();
    imgui_window::shutdown();
    ImGui::DestroyContext();
    DestroyWindow(hwnd);
    CoUninitialize();
    std::cout<<"Artifact passed="<<passed<<" failed="<<failed<<"\n";
    return failed?1:0;
}
