#pragma once
#include <set>
#include <future>
#include "local_process.hpp"
#include <shlwapi.h>
#include "state.hpp"
#include "artifact.hpp"
#include "workspace_tools.hpp"
#include "monitor.hpp"
#include <imgui_stdlib.h>
#include <dwmapi.h>
#include <shellapi.h>
namespace ui = ImGui;
using V = ImVec2;
using C = ImU32;
inline C rgb(unsigned hex) { return IM_COL32(hex >> 16, (hex >> 8) & 255, hex & 255, 255); }
struct View : State {
    std::future<std::string> draftTask;
    std::string draftOriginal, draftEnglish, draftError;
    std::future<std::string> translationTask;
    std::string translationSource, translationPreview;
    int translationIndex = -1;
    bool translationToHu = false;
    ImFont *body, *bold, *caption, *title, *icon, *mono;
    ImDrawList *dl;
    C bg, panel, ink, muted, line, hover, accent, tint, card, green;
    float W, H, bodyH = 0, left;
    float monitorH = 268.f;
    int monitorTab = 0;
    bool focus = false, scroll = false;
    string filter;
    Artifact artifact;
    vector<Artifact> chatMarkdown;
    void renderMarkdown(const Artifact &doc, float content, float top = 0.f);
    local::Tools tools;
    void openLocal(fs::path p);
    void archiveRows(const fs::path&, const wstring&, int, int&);
    void pollTools();
    void showGit();
    void gitPanel();
    ImFont *heading;
    void artifactPanel(float x, float w);
    void artifactText(const string &s, float w);
    void toggleArtifact() {
        if (artifact.visible) { artifact.clear(); return; }
        artifact.visible = true;
        const auto &messages = chats[chat].messages;
        for (auto it = messages.rbegin(); it != messages.rend(); ++it)
            if (it->role == Role::Assistant && !it->content.empty() && (!llm.busy || it != messages.rbegin())) {
                artifact.reply(root, it->content);
                break;
            }
    }
    float chatWidth = 0;
    bool findOpen = false, findFocus = false;
    void findNext(TextEditor &e) {
        if (filter.empty())
            return;
        auto lines = e.GetTextLines();
        if (lines.empty())
            return;
        auto pos = e.GetCursorPosition();
        for (size_t n = 0; n <= lines.size(); ++n) {
            int row = int((pos.mLine + n) % lines.size());
            auto &s = lines[row];
            for (size_t p = s.find(filter); p != string::npos; p = s.find(filter, p + 1)) {
                auto column = [&](size_t end) {
                    int col = 0;
                    for (size_t i = 0; i < end; ++i) {
                        if (s[i] == '\t')
                            col = (col / tabSize + 1) * tabSize;
                        else if ((s[i] & 192) != 128)
                            ++col;
                    }
                    return col;
                };
                int a = column(p), b = column(p + filter.size());
                if (n == 0 && a < pos.mColumn)
                    continue;
                e.SetCursorPosition({row, b});
                e.SetSelection({row, a}, {row, b});
                return;
            }
        }
    }
    set<fs::path> expanded;
    void fonts() {
        auto a = ui::GetIO().Fonts;
        static const ImWchar chars[] = {32, 0x24f, 0x2000, 0x206f, 0x2190, 0x21ff, 0};
        static const ImWchar symbols[] = {0xe000, 0xf900, 0};
        auto load = [&](const char *name, float size, const ImWchar *ranges) {
            return a->AddFontFromFileTTF(("C:/Windows/Fonts/" + string(name) + ".ttf").c_str(), size, nullptr,
                                         ranges);
        };
        body = load("segoeui", 18, chars);
        bold = load("seguisb", 18, chars);
        caption = load("segoeui", 16, chars);
        heading = load("seguisb", 25, chars);
        title = load("seguisb", 37, chars);
        icon = load("segmdl2", 15, symbols);
        for (int i = 0; i < 11; ++i)
            editorFonts[i] = load("consola", float(i + 14), chars);
        mono = editorFonts[4];
        artifact.clear();
        selectedFolder = root;
        expanded = {root / "src", root / "include", root / "include/helix"};
    }
    void theme() {
        bg = rgb(dark ? 0x17181b : 0xffffff);
        panel = rgb(dark ? 0x111215 : 0xf6f7f9);
        ink = rgb(dark ? 0xeff0f4 : 0x20232b);
        muted = rgb(dark ? 0xa2a5b1 : 0x646976);
        line = rgb(dark ? 0x31333a : 0xe4e6eb);
        hover = rgb(dark ? 0x2a2c33 : 0xeceef2);
        accent = rgb(dark ? 0xb7a6ff : 0x6546cc);
        tint = rgb(dark ? 0x302944 : 0xede9ff);
        card = rgb(dark ? 0x212227 : 0xffffff);
        green = rgb(dark ? 0x62dab4 : 0x168563);
        auto &s = ui::GetStyle();
        s.ScrollbarSize = 10;
        s.WindowPadding = {0, 0};
        s.FramePadding = {7, 5};
        s.FrameRounding = 6;
        s.PopupRounding = 10;
        auto col = [&](int i, C c) { s.Colors[i] = ui::ColorConvertU32ToFloat4(c); };
        col(ImGuiCol_Text, ink);
        col(ImGuiCol_TextDisabled, muted);
        col(ImGuiCol_WindowBg, bg);
        col(ImGuiCol_FrameBg, hover);
        col(ImGuiCol_PopupBg, card);
        col(ImGuiCol_Border, line);
        col(ImGuiCol_Button, panel);
        col(ImGuiCol_ButtonHovered, hover);
        col(ImGuiCol_ButtonActive, tint);
        col(ImGuiCol_HeaderHovered, hover);
        col(ImGuiCol_HeaderActive, tint);
        col(ImGuiCol_ScrollbarBg, 0);
        col(ImGuiCol_ScrollbarGrab, line);
        col(ImGuiCol_ScrollbarGrabHovered, muted);
        col(ImGuiCol_CheckMark, accent);
        static int last = -1;
        if (last != int(dark)) {
            BOOL d = dark;
            DwmSetWindowAttribute(win, 20, &d, sizeof d);
            last = d;
        }
    }
    void rect(float x, float y, float w, float h, C c, float r = 0, bool edge = false) {
        if (edge)
            dl->AddRect({x, y}, {x + w, y + h}, c, r);
        else
            dl->AddRectFilled({x, y}, {x + w, y + h}, c, r);
    }
    float width(ImFont *f, const string &s) { return f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, s.c_str()).x; }
    void text(float x, float y, const string &s, C c, ImFont *f = nullptr, float maxW = 9999) {
        if (!f)
            f = body;
        dl->PushClipRect({x - 1, y - 2}, {x + maxW, y + f->FontSize + 4}, true);
        dl->AddText(f, f->FontSize, {roundf(x), roundf(y)}, c, s.c_str());
        dl->PopClipRect();
    }
    void mark(float x, float y, float r) {
        for (int j = 0; j < 2; j++) {
            auto pt = [&](float t) {
                float a = (t - .5f) * r * 1.7f, b = sin(t * 6.283185f + 1.57f) * r * .41f * (j ? 1 : -1);
                return V{x + .56f * a + .83f * b, y - .83f * a + .56f * b};
            };
            for (int k = 0; k < 50; k++) {
                float t = k / 50.f;
                auto p = pt(t), q = pt(t + .02f);
                C c = j ? rgb(dark ? 0xa695ff : 0x7454ed) : rgb(dark ? 0x66d4e4 : 0x24b6ce);
                dl->AddLine(p, q, c, r * .16f);
                dl->AddCircleFilled(p, r * .08f, c);
                if (k == 49)
                    dl->AddCircleFilled(q, r * .08f, c);
            }
        }
    }
    bool hit(string id, float x, float y, float w, float h, const char *tip = "", bool fill = true) {
        ui::SetCursorScreenPos({x, y});
        bool pressed = ui::InvisibleButton(id.c_str(), {w, h});
        if (ui::IsItemHovered()) {
            if (fill)
                rect(x, y, w, h, hover, 7);
            ui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (*tip && ui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
                ui::SetTooltip("%s", tip);
        }
        return pressed;
    }
    bool button(string id, float x, float y, float w, string glyph, string label = "", bool selected = false,
                const char *tip = "") {
        bool click = hit(id, x, y, w, 32, tip, !selected);
        if (selected)
            rect(x, y, w, 32, tint, 7);
        text(x + (label.empty() ? (w - 15) * .5f : 10), y + 9, glyph, selected ? accent : muted, icon);
        if (!label.empty())
            text(x + 35, y + 7, label, selected ? accent : ink, selected ? bold : body, w - 39);
        return click;
    }
    void newChat() {
        if (llm.busy)
            return;
        artifact.clear();
        if (!chats[0].messages.empty())
            chats.insert(chats.begin(), Chat{});
        chat = 0;
        search.clear();
        llm.resetSession();
        focus = true;
        ide = false;
    }
    void runUndo() {
        RollbackReport rep;
        string uerr;
        if (!llm.undoLast(rep, uerr)) {
            MessageBoxA(win, uerr.c_str(), "Helix Undo", MB_ICONINFORMATION);
            return;
        }
        reloadCleanDocs();
        if (!rep.conflicts.empty()) {
            string msg = "Restored " + to_string(rep.restored_files) + " file(s).\nPreserved " +
                         to_string(rep.conflicts.size()) + " externally modified file(s):\n";
            for (const auto &c : rep.conflicts)
                msg += " - " + utf(c.path) + ": " + c.reason + "\n";
            MessageBoxA(win, msg.c_str(), "Helix Undo Conflict", MB_ICONWARNING);
        }
    }
    void approvalModal() {
        if (llm.hasApprovalPending() && !ui::IsPopupOpen("Approve Tool Call"))
            ui::OpenPopup("Approve Tool Call");
        ui::PushStyleVar(ImGuiStyleVar_WindowPadding, {18, 16});
        if (ui::BeginPopupModal("Approve Tool Call", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            string tool, args, reason;
            {
                lock_guard lk(llm.approvalMu);
                tool = llm.approvalTool;
                args = llm.approvalArgs;
                reason = llm.approvalReason;
            }
            ui::PushFont(bold);
            ui::Text("Tool approval required: %s", tool.c_str());
            ui::PopFont();
            ui::Spacing();
            if (!llm.hasApprovalPending()) ui::CloseCurrentPopup();
            auto display = ui::GetIO().DisplaySize;
            ui::BeginChild("approval-details", {std::min(600.f, display.x * .8f),
                                                std::min(260.f, display.y * .45f)});
            ui::PushFont(mono);
            ui::PushTextWrapPos(0.f);
            ui::TextUnformatted(reason.c_str());
            if (tool != "run_cmd" && tool != "helix_action")
                ui::TextUnformatted(args.c_str());
            ui::PopTextWrapPos();
            ui::PopFont();
            ui::EndChild();
            ui::Spacing();
            ui::Separator();
            ui::Spacing();
            if (ui::Button("Approve once", {136, 32})) {
                llm.respondApproval(true);
                ui::CloseCurrentPopup();
            }
            ui::SameLine();
            if (ui::Button("Deny", {110, 32}) || ui::IsKeyPressed(ImGuiKey_Escape)) {
                llm.respondApproval(false);
                ui::CloseCurrentPopup();
            }
            ui::EndPopup();
        }
        ui::PopStyleVar();
    }
    // The profile API lives in a separate process. Only an explicit change may
    // require UAC, never opening the settings panel or starting the renderer.
    DWORD overlayProfile(const wchar_t *target, const wchar_t *action, bool elevate = false) {
        wchar_t module[32768];
        GetModuleFileNameW(nullptr, module, 32768);
        auto helper = fs::path(module).parent_path() / L"HelixOverlay.exe";
        const wstring args = wstring(target) + L" " + action;
        SHELLEXECUTEINFOW info{sizeof(info)};
        info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
        info.hwnd = win;
        info.lpVerb = elevate ? L"runas" : L"open";
        info.lpFile = helper.c_str();
        info.lpParameters = args.c_str();
        info.nShow = SW_HIDE;
        if (!ShellExecuteExW(&info) || !info.hProcess)
            return GetLastError() == ERROR_CANCELLED ? ERROR_CANCELLED : 3;
        DWORD status = 4;
        if (WaitForSingleObject(info.hProcess, 5000) == WAIT_OBJECT_0)
            GetExitCodeProcess(info.hProcess, &status);
        CloseHandle(info.hProcess);
        return status;
    }
    void overlayMenu() {
        static DWORD state[2]{};
        static const wchar_t *targets[] = {L"helix", L"opencode"};
        static const char *labels[] = {"Hide in Helix", "Hide in OpenCode Desktop"};
        ui::Separator();
        ui::TextUnformatted("RivaTuner overlay");
        for (int i = 0; i < 2; ++i) {
            if (refreshOverlay)
                state[i] = overlayProfile(targets[i], L"status");
            if (state[i] != 10 && state[i] != 11) {
                ui::TextDisabled("RTSS profile unavailable");
                break;
            }
            bool hide = state[i] == 10;
            if (ui::Checkbox(labels[i], &hide)) {
                auto action = hide ? L"hide" : L"show";
                DWORD result = overlayProfile(targets[i], action);
                if (result == 5)
                    result = overlayProfile(targets[i], action, true);
                state[i] = overlayProfile(targets[i], L"status");
                if (result != ERROR_CANCELLED && state[i] != (hide ? 10u : 11u))
                    MessageBoxW(win, L"RTSS did not confirm the requested profile setting.",
                                L"Helix", MB_ICONWARNING);
            }
        }
        ui::TextDisabled("Applied immediately. Windows may ask for approval.");
        ui::TextDisabled("Restart the affected app if needed.");
    }
    enum class Page { Agent, Editor, Backend, Skills, Guardrails, General };
    optional<helix::Skills> catalog;
    vector<string> skillNames, originalSkills;
    string skillQuery, skillTask;
    void skillPage();
    Page settingsPage = Page::Agent;
    Preferences draftSettings;
    bool settingsRequested = false;
    bool refreshOverlay = false;
    ImFont *editorFonts[11]{};
    void showSettings(Page page) {
        settingsPage = page;
        settingsRequested = true;
    }
    void settingsPanel();
    bool confirmUnload();
    void header() {
        rect(0, 0, W, 54, panel);
        rect(0, 53, W, 1, line);
        mark(28, 27, 15);
        text(52, 17, "HELIX", ink, bold);
        if (button("panels", sidebar ? left - 46 : 121, 11, 34, "\uE700", "", false,
                   "Toggle sidebar   Ctrl+B"))
            sidebar = !sidebar;
        float x = W / 2 - 102;
        rect(x, 8, 204, 38, hover, 11);
        rect(x + (ide ? 105 : 3), 11, 96, 32, card, 8);
        if (button("agent", x + 3, 11, 96, "\uE8BD", "Agent"))
            ide = false;
        if (button("ide", x + 105, 11, 96, "\uE943", "IDE"))
            ide = true;
        if (!ide && button("artifact", W - 194, 11, 104, "\uE8A5", "Artifact", artifact.visible,
                           "Toggle artifact   Ctrl+Shift+A"))
            toggleArtifact();
        if (llm.hasUndo() && button("undo", W - (ide ? 164 : 232), 11, 34, "\uE7A7", "", false,
                                    "Undo last agent edit"))
            runUndo();
        if (ide && button("sideChat", W - 124, 11, 34, "\uE8BD", "", sideChat, "Agent panel"))
            sideChat = !sideChat;
        if (button("theme", W - 84, 11, 34, dark ? "\uE706" : "\uE708", "", false,
                   dark ? "Light theme" : "Dark theme")) {
            dark = !dark;
            if (!llm.busy)
                persist();
        }
        if (button("settings", W - 44, 11, 34, "\uE713", "", false, "Settings   Ctrl+,"))
            showSettings(ide ? Page::Editor : Page::Agent);
    }
    fs::path workspaceParent;
    string workspaceName;
    bool changeWorkspace(const fs::path &path, bool create) {
        if (tools.job.valid() || tools.listing.valid() || tools.reading.valid()) {
            MessageBoxW(win,L"Wait for the current Git or archive operation.",L"Helix",MB_ICONINFORMATION);
            return false;
        }
        if (!switchWorkspace(path, create))
            return false;
        artifact.clear();
        tools = {};
        selectedFolder = root;
        expanded = {root / "src", root / "include", root / "include/helix"};
        filter.clear();
        findOpen = findFocus = scroll = false;
        focus = true;
        return true;
    }
    enum class CreateKind { Workspace, File, Folder };
    CreateKind creating = CreateKind::Workspace;
    fs::path selectedFolder;
    bool createItem(const fs::path &target) {
        if (creating == CreateKind::Workspace)
            return changeWorkspace(target, true);
        const bool folder = creating == CreateKind::Folder;
        if (!workspace::createItem(root, target, folder)) {
            if (!guardrails::within(root, target) || !guardrails::writable(root, target)) {
                MessageBoxW(win, L"Choose a writable folder inside the workspace.", L"Guardrails", MB_ICONWARNING);
                return false;
            }
            MessageBoxW(win, L"Could not create this item. Check the name, permissions and existing files.",
                        L"Explorer", MB_ICONWARNING);
            return false;
        }
        selectedFolder = folder ? target : target.parent_path();
        for (auto dir = selectedFolder; !dir.empty() && dir != root && dir != dir.root_path(); dir = dir.parent_path())
            expanded.insert(dir);
        if (!folder) open(target);
        return true;
    }
    void newWorkspaceDialog() {
        const bool project = creating == CreateKind::Workspace;
        const bool file = creating == CreateKind::File;
        ui::PushStyleVar(ImGuiStyleVar_WindowPadding, {20, 18});
        if (ui::BeginPopupModal(project ? "New workspace" : file ? "New file" : "New folder", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ui::TextUnformatted(project ? "Workspace name" : file ? "File name" : "Folder name");
            if (ui::IsWindowAppearing())
                ui::SetKeyboardFocusHere();
            ui::SetNextItemWidth(400);
            bool enter = ui::InputTextWithHint("##name", project ? "My project" : file ? "main.cpp" : "src", &workspaceName,
                                               ImGuiInputTextFlags_EnterReturnsTrue);
            ui::Spacing();
            ui::TextUnformatted("Create in");
            ui::PushTextWrapPos(418);
            ui::TextDisabled("%s", utf(workspaceParent).c_str());
            ui::PopTextWrapPos();
            if (ui::Button("Browse...", {100, 30})) {
                auto parent = workspace::choose(win, workspaceParent, L"Choose parent folder");
                if (!parent.empty())
                    workspaceParent = parent;
            }
            auto name = fromUtf(workspaceName);
            bool valid = workspace::validName(name.native());
            ui::Spacing();
            if (!workspaceName.empty() && !valid)
                ui::TextDisabled("Enter a valid Windows name.");
            else
                ui::TextDisabled("%s", project ? "A new folder will be created for this workspace." : "Existing items will not be overwritten.");
            ui::Spacing();
            if (ui::Button("Cancel", {100, 32}) || ui::IsKeyPressed(ImGuiKey_Escape))
                ui::CloseCurrentPopup();
            ui::SameLine(235);
            ui::BeginDisabled(!valid);
            ui::PushStyleColor(ImGuiCol_Button, tint);
            ui::PushStyleColor(ImGuiCol_Text, accent);
            if ((ui::Button(project ? "Create workspace" : file ? "Create file" : "Create folder", {185, 32}) || enter) && valid &&
                createItem(workspaceParent / name))
                ui::CloseCurrentPopup();
            ui::PopStyleColor(2);
            ui::EndDisabled();
            ui::EndPopup();
        }
        ui::PopStyleVar();
    }
    void history() {
        if (button("new", 12, 72, left - 24, "\uE710", "New chat", true))
            newChat();
        text(left - 65, 80, "Ctrl+N", accent, caption);
        ui::BeginDisabled(llm.busy);
        if (button("newWorkspace", 12, 109, left - 24, "\uE8F4", "New workspace")) {
            creating = CreateKind::Workspace;
            workspaceParent = root.parent_path();
            workspaceName.clear();
            ui::OpenPopup("New workspace");
        }
        if (button("openWorkspace", 12, 144, left - 24, "\uE8E5", "Open workspace")) {
            auto selected = workspace::choose(win, root.parent_path(), L"Open workspace");
            if (!selected.empty())
                changeWorkspace(selected, false);
        }
        ui::EndDisabled();
        ui::SetCursorScreenPos({13, 188});
        ui::SetNextItemWidth(left - 26);
        ui::InputTextWithHint("##find", "Search chats", &search);
        text(22, 238, "Workspace", muted, bold);
        if (button("editors", 12, 264, left - 24, "\uE8DA", shortName(root), false, "Open IDE"))
            ide = true;
        if (!docs.empty() && button("current", 26, 296, left - 42, "\uE943", shortName(docs[active]->path),
                                    false, "Open active file"))
            ide = true;
        float top = docs.empty() ? 350.f : 382.f;
        rect(20, top - 46, left - 40, 1, line);
        text(22, top - 29, "Recent chats", muted, bold);
        ui::SetCursorScreenPos({9, top});
        ui::PushID(utf(root).c_str());
        ui::BeginChild("history", {left - 18, max(40.f, bodyH - top - 100)});
        dl = ui::GetWindowDrawList();
        int rows = 0, del = -1;
        for (int i = 0; i < int(chats.size()); ++i) {
            if (chats[i].messages.empty())
                continue;
            string s = chats[i].messages[0].content;
            s = s.substr(0, s.find('\n'));
            if (!search.empty() && !StrStrIW(fromUtf(s).c_str(), fromUtf(search).c_str()))
                continue;
            float y = top + rows++ * 36.f - ui::GetScrollY();
            if (hit("history" + to_string(i), 11, y, left - 54, 32, "", i != chat) && !llm.busy) {
                if (chat != i) {
                    artifact.clear();
                    llm.resetSession();
                }
                chat = i;
                scroll = true;
            }
            if (i == chat)
                rect(11, y, left - 54, 32, hover, 7);
            text(21, y + 7, s, ink, body, left - 68);
            if (button("remove" + to_string(i), left - 42, y, 30, "\uE74D", "", false, "Delete chat") &&
                !llm.busy)
                del = i;
        }
        if (!rows)
            text(22, top + 5, search.empty() ? "No conversations yet" : "No matches", muted, caption);
        ui::EndChild();
        ui::PopID();
        dl = ui::GetWindowDrawList();
        if (del >= 0 && MessageBoxW(win, L"Delete this local conversation?", L"Helix", MB_YESNO) == IDYES) {
            artifact.clear();
            llm.resetSession();
            chats.erase(chats.begin() + del);
            if (chats.empty())
                chats.emplace_back();
            chat = 0;
            persist();
        }
        rect(16, bodyH - 98, left - 32, 1, line);
        if (button("local", 13, bodyH - 82, left - 26, "\uE7F4", "Local workspace", false, "Model settings"))
            showSettings(Page::Backend);
        text(48, bodyH - 51, utf(root), muted, caption, left - 56);
    }
    void attachDoc() {
        if (docs.empty())
            return;
        auto &d = *docs[active];
        auto s = d.editor.GetSelectedText();
        attach(d.path, s.empty() ? d.contents() : s);
        focus = true;
    }
    void composer(float x, float y, float w, float h) {
        auto &c = chats[chat];
        for (int i = 8; i > 0; i--)
            rect(x - i, y + 3 - i, w + 2 * i, h + 2 * i, IM_COL32(10, 16, 50, 2), 16.f + i);
        rect(x, y, w, h, card, 16);
        rect(x, y, w, h, dark ? rgb(0x42444f) : rgb(0xd5d7df), 16, true);
        float inset = 10;
        if (!c.filename.empty() || !c.pendingImages.empty()) {
            float cx = x + 13;
            if (!c.filename.empty()) {
                float fw = min(w - 30, width(caption, c.filename) + 42);
                rect(cx, y + 10, fw, 27, tint, 6);
                text(cx + 8, y + 15, c.filename, accent, caption, fw - 33);
                if (hit("detach", cx + fw - 25, y + 10, 25, 27)) {
                    c.filename.clear();
                    c.attachment.clear();
                }
                text(cx + fw - 19, y + 17, "\uE711", accent, icon);
                cx += fw + 6;
            }
            int removeImg = -1;
            for (int ii = 0; ii < int(c.pendingImages.size()) && cx < x + w - 40; ++ii) {
                string lbl = "[img] " + c.pendingImages[ii].name;
                float fw = min(x + w - 13 - cx, width(caption, lbl) + 38);
                rect(cx, y + 10, fw, 27, tint, 6);
                text(cx + 8, y + 15, lbl, accent, caption, fw - 30);
                if (hit("detachImg" + to_string(ii), cx + fw - 25, y + 10, 25, 27))
                    removeImg = ii;
                text(cx + fw - 19, y + 17, "\uE711", accent, icon);
                cx += fw + 6;
            }
            if (removeImg >= 0)
                c.pendingImages.erase(c.pendingImages.begin() + removeImg);
            inset = 41;
        }
        ui::PushStyleColor(ImGuiCol_FrameBg, 0u);
        ui::SetCursorScreenPos({x + 10, y + inset});
        if (focus) {
            ui::SetKeyboardFocusHere();
            focus = false;
        }
        bool send = ui::InputTextMultiline("##prompt", &c.draft, {w - 20, h - inset - 48},
                                           ImGuiInputTextFlags_EnterReturnsTrue);
        ui::PopStyleColor();
        if (c.draft.empty())
            text(x + 18, y + inset + 6, w < 480 ? "Ask Helix..." : "Ask Helix about your code...", muted);
        float row = y + h - 43;
        if (button("attach", x + 9, row, 33, "\uE710", "", false, "Attach a text file or image")) {
            auto p = pick(win, L"Text & Images\0*.cpp;*.hpp;*.c;*.h;*.md;*.txt;*.json;*.py;*.glsl;*.gsc;*.png;*.jpg;*.jpeg;*.webp;*.bmp\0Images\0*.png;*.jpg;*.jpeg;*.webp;*.bmp\0All files\0*.*\0");
            if (!p.empty()) {
                auto ext = p.extension().wstring();
                CharLowerBuffW(ext.data(), DWORD(ext.size()));
                if (ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".webp" || ext == L".bmp") {
                    attachImage(p);
                } else {
                    error_code ec;
                    if (fs::file_size(p, ec) > 48000)
                        MessageBoxW(win, L"Choose a text file up to 48 KB.", L"Helix", MB_OK);
                    else
                        attach(p, readFile(p));
                }
            }
        }
        if (ide && button("active", x + 43, row, 33, "\uE8A5", "", false, "Attach selection or active file"))
            attachDoc();
        float m = x + (ide ? 79 : 47);
        bool compact = w < 490;
        if (button("skills", m, row, compact ? 33.f : 83.f, "\uE82D", compact ? "" : "Skills",
                   Skills::requested(c.draft), "Choose skills   Ctrl+K"))
            showSettings(Page::Skills);
        m += compact ? 36 : 86;
        float modelWidth = min(144.f, x + w - m - 53);
        if (hit("choose", m, row, modelWidth, 32))
            showSettings(Page::Backend);
        text(m + 7, row + 8,
             provider().displayName(model().model), ink,
             caption, modelWidth - 30);
        text(m + modelWidth - 20, row + 10, "\uE70D", muted, icon);
        if (w > 490 && button("think", m + 148, row, 92, "\uEA80", "Think", thinking, "Toggle thinking"))
            thinking = !thinking;
        if (draftTask.valid() && draftTask.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try { draftEnglish = draftTask.get(); }
            catch (const std::exception &e) { draftError = e.what(); }
        }
        if (w > 570 && !c.draft.empty() && c.draft.size() <= 8192) {
            if (button("translate-draft", x + w - 140, row, 80, "\uE8C1", "EN", false,
                       "Preview Hungarian draft in English on CPU") && !draftTask.valid()) {
                draftOriginal = c.draft;
                draftEnglish.clear();
                draftError.clear();
                draftTask = std::async(std::launch::async, local::translate, draftOriginal, false);
                ui::OpenPopup("English preview");
            }
        } else if (w > 570)
            text(x + w - 144, row + 8, "Ctrl+Enter", muted, caption);
        if (ui::BeginPopupModal("English preview", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ui::TextDisabled("Check before sending. Technical lines may be unchanged.");
            ui::BeginChild("draft-result", {460, 180});
            ui::PushTextWrapPos(0);
            ui::TextUnformatted(draftTask.valid() ? "Translating on CPU..." :
                                draftError.empty() ? draftEnglish.c_str() : draftError.c_str());
            ui::PopTextWrapPos();
            ui::EndChild();
            if (ui::Button("Keep original")) ui::CloseCurrentPopup();
            ui::SameLine();
            ui::BeginDisabled(draftEnglish.empty() || draftOriginal != c.draft || draftEnglish == c.draft);
            if (ui::Button("Use English draft")) {
                c.draft = draftEnglish;
                focus = true;
                ui::CloseCurrentPopup();
            }
            ui::EndDisabled();
            ui::EndPopup();
        }
        bool click =
            hit("send", x + w - 48, row, 34, 34, llm.busy ? "Stop   Esc" : "Send   Ctrl+Enter", false);
        dl->AddCircleFilled({x + w - 31, row + 17}, 17, llm.busy ? rgb(0xc04659) : rgb(0x7154df), 40);
        if (llm.busy)
            rect(x + w - 37, row + 11, 12, 12, IM_COL32_WHITE, 2);
        else
            text(x + w - 38, row + 10, "\uE74A", IM_COL32_WHITE, icon);
        if (click && llm.busy)
            llm.cancel();
        else if (send || click) {
            submit();
            scroll = true;
        }
    }

    void agent(float l, float area, bool compact) {
        auto &c = chats[chat];
        float w = min(764.f, area - (compact ? 30 : 64)), x = l + (area - w) * .5f;
        chatMarkdown.resize(c.messages.size());
        bool empty = c.messages.empty();
        float h = compact ? 155.f : 152.f;
        float y = empty && !compact ? (bodyH - 40) * .5f - 3 : bodyH - h - 51;
        if (empty) {
            float mid = l + area * .5f, base = compact ? bodyH * .37f : y - 105;
            mark(mid, base - 64, compact ? 24.f : 32.f);
            string s = compact ? "Ask about your code" : "What are we building?";
            ImFont *f = compact ? bold : title;
            text(mid - width(f, s) * .5f, base - 9, s, ink, f);
            if (compact) {
                string msg = "Attach a file or selection to get started.";
                text(mid - width(caption, msg) * .5f, base + 22, msg, muted, caption);
                if (!docs.empty() &&
                    button("link", mid - 82, base + 62, 164, "\uE8A5", "Attach editor", true))
                    attachDoc();
            } else {
                string sub = "Working in " + utf(root);
                if (width(caption, sub) > w) sub = "Working in " + shortName(root);
                text(mid - min(w, width(caption, sub)) * .5f, base + 35, sub, muted, caption, w);
                float cx = mid - 222, cy = y + h + 22;
                if (button("explain", cx, cy, 160, "\uE943", "Explain code")) {
                    c.draft = "Explain this code and its main dependencies.\n";
                    if (!docs.empty())
                        attachDoc();
                    focus = true;
                }
                if (button("review", cx + 161, cy, 146, "\uE721", "Review file")) {
                    c.draft = "Review this file for bugs and suggest fixes.\n";
                    if (!docs.empty())
                        attachDoc();
                    focus = true;
                }
                if (button("plan", cx + 310, cy, 172, "\uE9D5", "Plan a change")) {
                    c.draft = "Help me plan the following change: ";
                    focus = true;
                }
            }
        } else {
            ui::SetCursorScreenPos({x, 75});
            ui::BeginChild("messages", {w, y - 91});
            auto follow = scroll || ui::GetScrollMaxY() - ui::GetScrollY() < 24;
            for (int i = 0; i < int(c.messages.size()); i++) {
                auto &m = c.messages[i];
                bool user = m.role == Role::User;
                ui::PushID(i);
                ui::PushFont(bold);
                ui::TextColored(ui::ColorConvertU32ToFloat4(user ? muted : accent), "%s",
                                user ? "You" : "Helix");
                ui::PopFont();
                ui::SameLine();
                ui::PushFont(caption);
                if (!ide && !user && !m.content.empty() && (!llm.busy || i+1 < int(c.messages.size()))) {
                    if (ui::SmallButton("Artifact")) artifact.reply(root, m.content);
                    ui::SameLine();
                }
                if (ui::SmallButton("Copy"))
                    ui::SetClipboardText(m.content.c_str());
                if (translationTask.valid() &&
                    translationTask.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                    try { translationPreview = translationTask.get(); }
                    catch (const std::exception &e) { translationPreview = e.what(); }
                }
                bool hasTranslation = translationIndex == i && translationSource == m.content && translationToHu == !user;
                if (!m.content.empty() && m.content.size() <= 8192 && (!llm.busy || i+1 < int(c.messages.size()))) {
                    ui::SameLine();
                    ui::BeginDisabled(translationTask.valid());
                    if (ui::SmallButton(hasTranslation ? "Hide preview" : user ? "To EN" : "To HU")) {
                        translationIndex = hasTranslation ? -1 : i;
                        translationPreview.clear();
                        if (!hasTranslation) {
                            translationToHu = !user;
                            translationSource = m.content;
                            translationTask = std::async(std::launch::async, local::translate, m.content, !user);
                        }
                    }
                    ui::EndDisabled();
                }
                ui::PopFont();
                ui::Spacing();
                if (m.content.empty() && llm.busy) {
                    ui::TextDisabled("%s", llm.loaded ? "Generating..." : "Loading model...");
                } else if (user || m.content.size() > 1024 * 1024) {
                    ui::PushTextWrapPos(w - 16);
                    ui::TextUnformatted(m.content.c_str());
                    ui::PopTextWrapPos();
                } else if (!m.content.empty()) {
                    auto &doc = chatMarkdown[i];
                    doc.chatText(m.content, root);
                    renderMarkdown(doc, max(32.f, ui::GetContentRegionAvail().x - 6));
                }
                if (hasTranslation) {
                    ui::Separator();
                    ui::TextDisabled("%s", translationTask.valid() ? "Translating on CPU..." :
                        translationPreview == m.content ? "Unchanged (technical or unsupported text)" :
                        "Local preview (technical lines may be unchanged)");
                    if (!translationPreview.empty() && translationPreview != m.content) {
                        ui::PushTextWrapPos(w - 16);
                        ui::TextUnformatted(translationPreview.c_str());
                        ui::PopTextWrapPos();
                        if (ui::SmallButton("Copy preview")) ui::SetClipboardText(translationPreview.c_str());
                    }
                }
                ui::Dummy({1, 20});
                ui::PopID();
            }
            if (follow)
                ui::SetScrollHereY(1);
            scroll = false;
            ui::EndChild();
        }
        composer(x, y, w, h);
    }
    void files(const fs::path &p, int level, int &row) {
        if (level > 12)
            return;
        error_code ec;
        vector<pair<bool, fs::path>> entries;
        for (fs::directory_iterator it(p, fs::directory_options::skip_permission_denied, ec), end;
             it != end && !ec; it.increment(ec)) {
            auto f = it->path();
            auto name = shortName(f);
            if (name == ".git" || name == ".helix_tool_logs" || name == ".helix_traces" || guardrails::link(f))
                continue;
            entries.emplace_back(!it->is_directory(ec), f);
        }
        sort(entries.begin(), entries.end());
        for (auto &[file, f] : entries) {
            float y = 158.f + row++ * 29 - ui::GetScrollY(), x = 21.f + level * 14.f;
            bool openDir = expanded.contains(f);
            bool archive = file && local::archiveType(f);
            if (archive && tools.reveal == f) {
                ui::SetScrollFromPosY(7.f + (row - 1) * 29.f, .2f);
                tools.reveal.clear();
            }
            if (y > 126 && y < bodyH - 28) {
                bool selected = file ? !docs.empty() && docs[active]->path == f : selectedFolder == f;
                if (hit(utf(f), 7, y, left - 21, 28, "", !selected)) {
                    selectedFolder = file ? f.parent_path() : f;
                    if (archive) {
                        if (openDir) {
                            expanded.erase(f);
                            tools.archives.erase(f);
                        } else openLocal(f);
                    } else if (file)
                        open(f);
                    else if (openDir)
                        expanded.erase(f);
                    else
                        expanded.insert(f);
                }
                if (selected)
                    rect(7, y, left - 21, 28, tint, 6);
                text(x, y + 7,
                     archive ? (openDir ? "\uE70D" : "\uE76C") : file ? (f.extension() == ".md" ? "\uE8A5" : "\uE943") : (openDir ? "\uE70D" : "\uE76C"),
                     file ? accent : muted, icon);
                text(x + 23, y + 5, shortName(f), selected ? accent : ink, body, left - x - 40);
            }
            if (openDir && archive) archiveRows(f,L"",level+1,row);
            if (openDir && !file)
                files(f, level + 1, row);
        }
    }
    void explorer() {
        text(19, 73, "Explorer", ink, bold);
        auto addButton = [&](float x, bool folder) {
            bool pressed = hit(folder ? "newFolder" : "newFile", x, 64, 32, 32, folder ? "New folder" : "New file");
            if (folder) {
                rect(x+7, 75, 16, 11, muted, 2, true);
                dl->AddLine({x+8, 73}, {x+14, 73}, muted, 1.5f);
            } else {
                rect(x+9, 72, 12, 15, muted, 2, true);
                dl->AddLine({x+12, 77}, {x+18, 77}, muted);
            }
            dl->AddCircleFilled({x+22, 85}, 6, panel);
            dl->AddLine({x+18, 85}, {x+26, 85}, ink, 1.5f);
            dl->AddLine({x+22, 81}, {x+22, 89}, ink, 1.5f);
            return pressed;
        };
        bool newFile = addButton(left - 118, false);
        bool newFolder = addButton(left - 82, true);
        if (newFile || newFolder) {
            creating = newFile ? CreateKind::File : CreateKind::Folder;
            workspaceName.clear();
            workspaceParent = selectedFolder.empty() ? root : selectedFolder;
            ui::OpenPopup(newFile ? "New file" : "New folder");
        }
        if (hit("rootFolder", 8, 108, left - 90, 32, "Select workspace root"))
            selectedFolder = root;
        if (button("openFile", left - 46, 64, 32, "\uE8E5", "", false, "Open file   Ctrl+O"))
            openLocal(pick(win));
        text(20, 119, "\uE8DA", muted, icon);
        text(45, 116, shortName(root), ink, bold, left - 122);
        if (button("git",left-79,108,68,"\uE8F1","Git",tools.gitOpen,"Source control   Ctrl+Shift+G"))
            showGit();
        ui::SetCursorScreenPos({0, 151});
        ui::PushID(utf(root).c_str());
        ui::BeginChild("tree", {left - 1, max(40.f, bodyH - 181)});
        dl = ui::GetWindowDrawList();
        int row = 0;
        files(root, 0, row);
        ui::SetCursorPos({0, 8 + row * 29.f});
        ui::Dummy({1, 1});
        ui::EndChild();
        ui::PopID();
        dl = ui::GetWindowDrawList();
    }
    void editorView(float right) {
        float w = right - left;
        if (docs.empty()) {
            if (button("open", left + w / 2 - 70, bodyH * .48f, 140, "\uE8E5", "Open file", true))
                openLocal(pick(win));
            return;
        }
        rect(left, 54, w, 42, panel);
        rect(left, 95, w, 1, line);
        float x = left;
        int first = active;
        while (first > 0 && (active - first + 2) * 182 < w - 50)
            --first;
        int closing = -1;
        for (int i = first; i < int(docs.size()) && x + 178 < right - 40; i++, x += 182) {
            if (i == active) {
                rect(x, 54, 182, 42, bg);
                rect(x, 54, 182, 2, accent);
            }
            if (hit("tab" + to_string(i), x, 58, 150, 33))
                active = i;
            text(x + 12, 68, "\uE943", accent, icon);
            text(x + 34, 66, shortName(docs[i]->path), i == active ? ink : muted, caption, 117);
            if (button("close" + to_string(i), x + 150, 59, 30, docs[i]->dirty ? "\uEA3B" : "\uE711", "",
                       false, "Close tab"))
                closing = i;
        }
        if (button("tabs", right - 38, 59, 32, "\uE70D", "", false, "All tabs"))
            ui::OpenPopup("tabsMenu");
        ui::PushStyleVar(ImGuiStyleVar_WindowPadding, {10, 9});
        if (ui::BeginPopup("tabsMenu")) {
            for (int i = 0; i < int(docs.size()); ++i)
                if (ui::MenuItem(utf(docs[i]->path).c_str()))
                    active = i;
            ui::EndPopup();
        }
        ui::PopStyleVar();
        if (closing >= 0 && docs[closing]->confirm(win)) {
            docs.erase(docs.begin() + closing);
            active = max(0, min(active - (closing < active), int(docs.size()) - 1));
            return;
        }
        auto &d = *docs[active];
        auto &e = d.editor;
        text(left + 14, 108, utf(d.path.lexically_relative(root)), muted, caption, w - 143);
        if (e.IsReadOnly())
            text(right - 86, 108, "Read-only", muted, caption);
        else if (button("save", right - 84, 100, 78, "\uE74E", "Save", false, "Save   Ctrl+S"))
            d.save(win);
        if (button("searchCode", right - 120, 100, 32, "\uE721", "", false, "Find   Ctrl+F")) {
            findOpen = !findOpen;
            findFocus = findOpen;
        }
        if (findOpen) {
            ui::SetCursorScreenPos({left + 14, 139});
            ui::SetNextItemWidth(w - 100);
            if (findFocus) {
                ui::SetKeyboardFocusHere();
                findFocus = false;
            }
            if (ui::InputTextWithHint("##findCode", "Find in file", &filter,
                                      ImGuiInputTextFlags_EnterReturnsTrue) ||
                button("next", right - 78, 137, 32, "\uE74B", "", false, "Next match"))
                findNext(e);
            if (button("closeFind", right - 42, 137, 32, "\uE711"))
                findOpen = false;
        }
        auto palette = dark ? TextEditor::GetDarkPalette() : TextEditor::GetLightPalette();
        palette[6] = dark ? rgb(0xd0a6fe) : rgb(0x75439a);
        palette[0] = palette[7] = ink;
        palette[1] = accent;
        palette[3] = palette[4] = green;
        palette[5] = ink;
        palette[10] = palette[11] = palette[17] = muted;
        palette[12] = bg;
        palette[13] = ink;
        palette[18] = palette[19] = panel;
        palette[20] = 0;
        e.SetTabSize(tabSize);
        e.SetShowWhitespaces(whitespace);
        e.SetColorizerEnable(syntax);
        e.SetPalette(palette);
        ui::SetCursorScreenPos({left + 8, findOpen ? 180.f : 141.f});
        ui::PushFont(editorFonts[fontSize - 14]);
        e.Render(("##editor" + utf(d.path)).c_str(), {w - 15, max(40.f, bodyH - (findOpen ? 215 : 176))}, false);
        ui::PopFont();
        if (!d.archived && e.IsTextChanged())
            d.dirty = true;
    }
    void drawMonitor(float topY, float h) {
        rect(0, topY, W, h, panel);
        rect(0, topY, W, 1, line);

        // Snapshot telemetry & history under monitorMu
        EngineTelemetry t{};
        deque<float> decH, preH;
        deque<Runtime::RequestRecord> reqs;
        deque<string> logs;
        {
            lock_guard lk(llm.monitorMu);
            t = llm.telemetry;
            decH = llm.decodeHist;
            preH = llm.prefillHist;
            reqs = llm.recentRequests;
            logs = llm.logLines;
        }
        RequestMetrics lm{};
        {
            lock_guard lk(llm.gate);
            lm = llm.metrics;
        }

        const float pad = 12.f;
        const float heroH = clamp(h * 0.42f, 88.f, 118.f);
        const float cardGap = 10.f;
        const float colW = max(120.f, (W - pad * 2 - cardGap * 2) / 3.f);
        const float hy = topY + 8.f;

        const C vramCol = green;
        const C peerCol = rgb(dark ? 0x66d4e4 : 0x0e9aa7);
        const C ramCol = rgb(dark ? 0xf2b866 : 0xd9822b);
        const C fileCol = rgb(dark ? 0x565966 : 0xb8bcc8);
        const C decFill = dark ? IM_COL32(183, 166, 255, 42) : IM_COL32(101, 70, 204, 34);
        const C preFill = dark ? IM_COL32(98, 218, 180, 42) : IM_COL32(22, 133, 99, 34);

        // --- Hero Card 1: Decode ---
        {
            const float cx = pad;
            rect(cx, hy, colW, heroH, card, 8);
            rect(cx, hy, colW, heroH, line, 8, true);
            text(cx + 10, hy + 6, "DECODE", muted, caption);
            const double curDec = t.live_decode_tps > 0.0 ? t.live_decode_tps : lm.tokens_per_sec.value_or(0.0);
            char valBuf[48];
            if (curDec > 0.0) std::snprintf(valBuf, sizeof(valBuf), "%.1f tok/s", curDec);
            else std::snprintf(valBuf, sizeof(valBuf), "-");
            text(cx + 10, hy + 23, valBuf, t.is_decoding ? accent : ink, bold);
            if (t.drafts_offered > 0) {
                char subBuf[64];
                const int accPct = int(100.0 * double(t.drafts_accepted) / double(t.drafts_offered));
                std::snprintf(subBuf, sizeof(subBuf), "acc %d%%  dl %.1f", accPct, t.avg_draft_len);
                text(cx + colW - width(caption, subBuf) - 10, hy + 6, subBuf, muted, caption);
            }
            drawSparkline(dl, cx + 10, hy + 46, colW - 20, heroH - 54, decH, accent, decFill, line);
        }

        // --- Hero Card 2: Prefill ---
        {
            const float cx = pad + colW + cardGap;
            rect(cx, hy, colW, heroH, card, 8);
            rect(cx, hy, colW, heroH, line, 8, true);
            text(cx + 10, hy + 6, "PREFILL", muted, caption);
            char valBuf[48];
            if (t.live_prefill_tps > 0.0) std::snprintf(valBuf, sizeof(valBuf), "%.0f tok/s", t.live_prefill_tps);
            else std::snprintf(valBuf, sizeof(valBuf), "-");
            text(cx + 10, hy + 23, valBuf, t.is_prefilling ? green : ink, bold);
            if (lm.prompt_tokens > 0) {
                char subBuf[64];
                const int hitPct = int(100.0 * double(lm.reused_prompt_tokens) / double(lm.prompt_tokens));
                std::snprintf(subBuf, sizeof(subBuf), "%s tok  %d%% hit", fmtTokK(lm.prompt_tokens).c_str(), hitPct);
                text(cx + colW - width(caption, subBuf) - 10, hy + 6, subBuf, muted, caption);
            }
            drawSparkline(dl, cx + 10, hy + 46, colW - 20, heroH - 54, preH, green, preFill, line);
        }

        // --- Hero Card 3: Weights / Experts Map ---
        {
            const float cx = pad + (colW + cardGap) * 2.f;
            rect(cx, hy, colW, heroH, card, 8);
            rect(cx, hy, colW, heroH, line, 8, true);
            text(cx + 10, hy + 6, t.map_is_experts ? "EXPERTS" : "WEIGHTS", muted, caption);
            const string totalStr = t.loaded ? fmtBytesGib(t.map_total_bytes) : "Not loaded";
            text(cx + 10, hy + 23, totalStr, ink, bold, colW - 140);
            // Legend (top-right)
            float lx = cx + colW - 10;
            auto drawLeg = [&](const char *lbl, C col) {
                const float tw = width(caption, lbl);
                lx -= tw;
                text(lx, hy + 6, lbl, muted, caption);
                lx -= 12;
                dl->AddCircleFilled({lx + 4, hy + 14}, 3.5f, col);
                lx -= 8;
            };
            drawLeg("File", fileCol);
            drawLeg("RAM", ramCol);
            drawLeg("VRAM", vramCol);
            drawWeightMap(dl, cx + 10, hy + 46, colW - 20, heroH - 54,
                          t.map_homes, vramCol, peerCol, ramCol, fileCol, hover);
        }

        // --- Detail Tabs Bar ---
        const float tabY = hy + heroH + 6.f;
        const char *tabNames[] = {"Stats", "Hardware", "Requests", "Logs"};
        float tx = pad;
        for (int i = 0; i < 4; ++i) {
            const float tw = width(caption, tabNames[i]) + 22.f;
            const bool sel = (monitorTab == i);
            if (hit("monTab" + to_string(i), tx, tabY, tw, 24, "", !sel))
                monitorTab = i;
            if (sel) {
                rect(tx, tabY, tw, 24, tint, 6);
                rect(tx + 4, tabY + 22, tw - 8, 2, accent);
            }
            text(tx + 11, tabY + 4, tabNames[i], sel ? accent : muted, sel ? bold : caption);
            tx += tw + 6.f;
        }
        if (t.loaded) {
            string meta = t.arch + "  ·  KV " + t.kv_format + "  ·  spec " + to_string(t.spec_window);
            text(W - width(caption, meta) - pad, tabY + 4, meta, muted, caption);
        }
        rect(pad, tabY + 26, W - pad * 2, 1, line);

        // --- Tab Body ---
        const float bodyY = tabY + 30.f;
        const float bodyAreaH = max(24.f, (topY + h) - bodyY - 4.f);
        ui::SetCursorScreenPos({pad, bodyY});
        ui::BeginChild("monBody", {W - pad * 2, bodyAreaH}, ImGuiChildFlags_None);
        ui::PushFont(caption);

        if (monitorTab == 0) {
            // Stats: Context segmented bar + Drafter & Timing summary
            const int64_t nCtx = t.context_capacity > 0 ? t.context_capacity : model().context;
            const int64_t usedCtx = t.context_used > 0 ? t.context_used : (lm.prompt_tokens + lm.generated_tokens);
            const int ctxPct = nCtx > 0 ? int(100.0 * double(usedCtx) / double(nCtx)) : 0;
            ui::Text("Context: %s / %s (%d%%)", fmtTokK(usedCtx).c_str(), fmtTokK(nCtx).c_str(), ctxPct);
            const ImVec2 barPos = ui::GetCursorScreenPos();
            const float barW = ui::GetContentRegionAvail().x;
            auto *cdl = ui::GetWindowDrawList();
            cdl->AddRectFilled(barPos, {barPos.x + barW, barPos.y + 8.f}, hover, 4.f);
            if (nCtx > 0 && usedCtx > 0) {
                const float cachedF = clamp(float(lm.reused_prompt_tokens) / float(nCtx), 0.f, 1.f);
                const float readF = clamp(float(max<int64_t>(0, lm.prompt_tokens - lm.reused_prompt_tokens)) / float(nCtx), 0.f, 1.f - cachedF);
                const float genF = clamp(float(lm.generated_tokens) / float(nCtx), 0.f, 1.f - cachedF - readF);
                float bx = barPos.x;
                if (cachedF > 0) { cdl->AddRectFilled({bx, barPos.y}, {bx + barW * cachedF, barPos.y + 8.f}, green, 3.f); bx += barW * cachedF; }
                if (readF > 0)   { cdl->AddRectFilled({bx, barPos.y}, {bx + barW * readF, barPos.y + 8.f}, ramCol, 3.f); bx += barW * readF; }
                if (genF > 0)    { cdl->AddRectFilled({bx, barPos.y}, {bx + barW * genF, barPos.y + 8.f}, accent, 3.f); }
            }
            ui::Dummy({barW, 12.f});
            const int hitPct = lm.prompt_tokens > 0 ? int(100.0 * double(lm.reused_prompt_tokens) / double(lm.prompt_tokens)) : 0;
            ui::TextDisabled("Prompt: %lld tok  |  Cached: %lld (%d%%)  |  Generated: %lld (think %lld / vis %lld)  |  TTFT: %.0f ms  |  Total: %.0f ms",
                             (long long)lm.prompt_tokens, (long long)lm.reused_prompt_tokens, hitPct,
                             (long long)lm.generated_tokens, (long long)lm.reasoning_tokens, (long long)lm.visible_tokens,
                             lm.ttft_first_visible_ms.value_or(lm.ttft_first_generated_ms.value_or(0.0)),
                             lm.total_ms.value_or(0.0));
            if (t.drafts_offered > 0) {
                const double acc = 100.0 * double(t.drafts_accepted) / double(t.drafts_offered);
                ui::TextDisabled("Speculative drafter: %.1f%% accepted (%lld / %lld)  |  Avg draft len: %.2f  |  Window cap: %d",
                                 acc, (long long)t.drafts_accepted, (long long)t.drafts_offered, t.avg_draft_len, t.spec_window);
            } else {
                ui::TextDisabled("Speculative drafter: window cap %d (awaiting decode)", t.spec_window);
            }
        } else if (monitorTab == 1) {
            // Hardware: GPU, VRAM bar, KV pool
            if (t.loaded) ui::Text("Model input: %s", llm.vision ? "Text and images" : "Text only");
            ui::Text("GPU: %s", t.gpu_name.empty() ? "Not loaded (idle)" : t.gpu_name.c_str());
            if (t.loaded) {
                auto reading = [](optional<unsigned> n, const char* unit) {
                    return n ? to_string(*n) + unit : string("N/A");
                };
                auto watts = t.power_mw ? to_string((*t.power_mw + 500) / 1000) + " W" : "N/A";
                ui::Text("Power %s    Temperature %s    GPU load %s    SM %s", watts.c_str(),
                         reading(t.temperature_c, " C").c_str(), reading(t.utilization_pct, "%").c_str(),
                         reading(t.sm_mhz, " MHz").c_str());
            }
            if (t.vram_total_mib > 0) {
                const float frac = clamp(float(t.vram_used_mib) / float(t.vram_total_mib), 0.f, 1.f);
                ui::Text("VRAM: %lld / %lld MiB used  (%lld MiB free  |  KV cache: %lld MiB)",
                         (long long)t.vram_used_mib, (long long)t.vram_total_mib,
                         (long long)t.vram_free_mib, (long long)t.kv_vram_mib);
                const ImVec2 bp = ui::GetCursorScreenPos();
                const float bw = ui::GetContentRegionAvail().x;
                auto *cdl = ui::GetWindowDrawList();
                cdl->AddRectFilled(bp, {bp.x + bw, bp.y + 8.f}, hover, 4.f);
                cdl->AddRectFilled(bp, {bp.x + bw * frac, bp.y + 8.f}, frac > 0.90f ? rgb(0xd9534f) : green, 4.f);
                ui::Dummy({bw, 12.f});
            }
            if (!t.kv_pool_line.empty())
                ui::TextDisabled("KV Pool: %s", t.kv_pool_line.c_str());
        } else if (monitorTab == 2) {
            // Requests table
            if (reqs.empty()) {
                ui::TextDisabled("No completed requests yet in this session.");
            } else if (ui::BeginTable("monReqs", 7, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp)) {
                ui::TableSetupColumn("Time", ImGuiTableColumnFlags_WidthFixed, 68.f);
                ui::TableSetupColumn("Mode", ImGuiTableColumnFlags_WidthFixed, 76.f);
                ui::TableSetupColumn("Prompt");
                ui::TableSetupColumn("Cache Hit");
                ui::TableSetupColumn("Output");
                ui::TableSetupColumn("Speed");
                ui::TableSetupColumn("TTFT / Total");
                ui::TableHeadersRow();
                for (const auto &r : reqs) {
                    ui::TableNextRow();
                    ui::TableSetColumnIndex(0); ui::TextUnformatted(r.timeStr.c_str());
                    ui::TableSetColumnIndex(1); ui::TextUnformatted(r.mode.c_str());
                    ui::TableSetColumnIndex(2); ui::Text("%lld", (long long)r.promptTok);
                    const int hp = r.promptTok > 0 ? int(100.0 * double(r.cachedTok) / double(r.promptTok)) : 0;
                    ui::TableSetColumnIndex(3); ui::Text("%d%%", hp);
                    ui::TableSetColumnIndex(4); ui::Text("%lld", (long long)r.genTok);
                    ui::TableSetColumnIndex(5); ui::Text("%.1f tok/s", r.tps);
                    ui::TableSetColumnIndex(6); ui::Text("%.0f ms / %.2f s", r.ttftMs, r.totalMs / 1000.0);
                }
                ui::EndTable();
            }
        } else {
            // Logs
            ui::PushFont(mono);
            if (logs.empty()) {
                ui::TextDisabled("No engine events logged yet.");
            } else {
                for (auto it = logs.rbegin(); it != logs.rend(); ++it)
                    ui::TextUnformatted(it->c_str());
            }
            ui::PopFont();
        }

        ui::PopFont();
        ui::EndChild();
        dl = ui::GetWindowDrawList();
    }
    void draw() {
        auto &io = ui::GetIO();
        W = io.DisplaySize.x;
        H = io.DisplaySize.y;
        if (W < 100 || H < 100)
            return;
        pollTools();
        if (showMonitor)
            llm.pollTelemetry();
        if (llm.busy && llm.poll(chats[chat].messages.back().content)) {
            if (llm.filesChanged.exchange(false))
                reloadCleanDocs();
            if (showMonitor)
                llm.pollTelemetry(true);
            persist();
        }
        if (llm.filesChanged.exchange(false))
            reloadCleanDocs();
        if (ui::IsKeyPressed(ImGuiKey_Escape) && !ui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) {
            if (findOpen)
                findOpen = false;
            else
                llm.cancel();
        }
        if (io.KeyCtrl && !ui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) {
            if (io.KeyShift && ui::IsKeyPressed(ImGuiKey_G, false)) showGit();
            if (!ide && io.KeyShift && ui::IsKeyPressed(ImGuiKey_A, false))
                toggleArtifact();
            if (ui::IsKeyPressed(ImGuiKey_Comma, false))
                showSettings(ide ? Page::Editor : Page::Agent);
            if (ui::IsKeyPressed(ImGuiKey_K, false))
                showSettings(Page::Skills);
            if (ide && ui::IsKeyPressed(ImGuiKey_F, false))
                findOpen = findFocus = true;
            if (ui::IsKeyPressed(ImGuiKey_B, false))
                sidebar = !sidebar;
            if (ui::IsKeyPressed(ImGuiKey_N, false))
                newChat();
            if (ui::IsKeyPressed(ImGuiKey_O, false))
                openLocal(pick(win));
            if (ui::IsKeyPressed(ImGuiKey_S, false) && ide && !docs.empty())
                docs[active]->save(win);
            if (ui::IsKeyPressed(ImGuiKey_1, false))
                ide = false;
            if (ui::IsKeyPressed(ImGuiKey_2, false))
                ide = true;
        }
        theme();
        ui::SetNextWindowPos({0, 0});
        ui::SetNextWindowSize({W, H});
        ui::Begin("Helix", nullptr,
                  ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                      ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings);
        dl = ui::GetWindowDrawList();
        const float activeMonH = showMonitor ? clamp(monitorH, 190.f, max(200.f, H * 0.52f)) : 0.f;
        bodyH = H - activeMonH;
        left = sidebar ? clamp(W * .197f, 213.f, 286.f) : 0;
        header();
        if (sidebar && left > 0) {
            rect(0, 54, left, bodyH - 84, panel);
            rect(left - 1, 54, 1, bodyH - 84, line);
            if (ide)
                explorer();
            else
                history();
        }
        newWorkspaceDialog();
        if (ide) {
            float r = sideChat ? clamp(chatWidth > 0 ? chatWidth : (W - left) * .34f, 314.f,
                                       max(314.f, W - left - 350))
                               : 0;
            if (sideChat) {
                ui::SetCursorScreenPos({W - r - 3, 54});
                ui::InvisibleButton("split", {6, bodyH - 84});
                if (ui::IsItemActive())
                    chatWidth = clamp(W - io.MousePos.x, 314.f, max(314.f, W - left - 350));
                if (ui::IsItemHovered() || ui::IsItemActive())
                    ui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            }
            editorView(W - r);
            if (sideChat) {
                rect(W - r, 54, 1, bodyH - 84, line);
                agent(W - r, r, true);
            }
        } else if (artifact.visible) {
            const float available = W - left;
            float pane = clamp(artifact.width > 0 ? artifact.width : available * .52f,
                               330.f, max(330.f, available - 310.f));
            ui::SetCursorScreenPos({W - pane - 3, 54});
            ui::InvisibleButton("artifactSplit", {6, bodyH - 84});
            if (ui::IsItemActive()) artifact.width = clamp(W - ui::GetIO().MousePos.x, 330.f, max(330.f, available - 310.f));
            if (ui::IsItemHovered() || ui::IsItemActive())
                ui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            agent(left, available - pane, true);
            artifactPanel(W - pane, pane);
        } else
            agent(left, W - left, false);
        gitPanel();
        if (showMonitor && activeMonH > 0.f) {
            const float monTop = bodyH - 30.f;
            ui::SetCursorScreenPos({0, monTop - 3.f});
            ui::InvisibleButton("monSplit", {W, 6.f});
            if (ui::IsItemActive())
                monitorH = clamp(H - io.MousePos.y - 30.f, 190.f, max(200.f, H * 0.52f));
            if (ui::IsItemHovered() || ui::IsItemActive())
                ui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
            drawMonitor(monTop, activeMonH);
        }
        settingsPanel();
        approvalModal();
        rect(0, H - 30, W, 30, panel);
        rect(0, H - 30, W, 1, line);
        dl->AddCircleFilled({18, H - 15}, 4, llm.loaded ? green : muted);
        text(31, H - 24,
             llm.busy     ? (llm.loaded ? "Generating" : "Loading model")
             : llm.loaded ? "Model ready"
                          : "Model idle",
             muted, caption);
        text(173, H - 24,
             (agentMode ? "Agent (" + profile + ")" : string("Chat only")) + "   /   " + provider().name + " " + to_string(model().context / 1024) + "k",
             muted, caption);
        string stats = "Vulkan";
        if (showMetrics && !llm.busy && llm.metrics.prompt_tokens) {
            auto &m = llm.metrics;
            stats = to_string(m.prompt_tokens) + " tokens     " +
                    to_string(100 * m.reused_prompt_tokens / m.prompt_tokens) + "% cached";
            if (m.tokens_per_sec)
                stats += "     " + to_string(int(*m.tokens_per_sec)) + " tok/s";
            if (m.ttft_first_visible_ms)
                stats += "     " + to_string(int(*m.ttft_first_visible_ms)) + " ms TTFT";
            if (m.vram_used_mib)
                stats += "     " + to_string(*m.vram_used_mib) + " MiB";
        }
        if (ide && !docs.empty()) {
            auto cursor = docs[active]->editor.GetCursorPosition();
            stats = "Ln " + to_string(cursor.mLine + 1) + ", Col " + to_string(cursor.mColumn + 1) +
                    "     UTF-8     " + stats;
        }
        text(W - width(caption, stats) - 44, H - 24, stats, muted, caption);
        if (hit("toggleMonitor", W - 34, H - 27, 26, 24,
                showMonitor ? "Hide Basalt monitor" : "Show Basalt monitor")) {
            showMonitor = !showMonitor;
            if (showMonitor)
                llm.pollTelemetry(true);
            if (!llm.busy)
                persist();
        }
        text(W - 28, H - 22, showMonitor ? "\uE70D" : "\uE70E", showMonitor ? accent : muted, icon);
        ui::End();
    }
};
