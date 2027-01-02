#pragma once
#include <set>
#include <future>
#include <chrono>
#include <atomic>
#include "local_process.hpp"
#include "translation_state.hpp"
#include <shlwapi.h>
#include "state.hpp"
#include "artifact.hpp"
#include "chat_selection.hpp"
#include "menu_style.hpp"
#include "workspace_tools.hpp"
#include "workspace_index.hpp"
#include "monitor.hpp"
#include <imgui_stdlib.h>
#include "stb_textedit_state.hpp"
#include <dwmapi.h>
#include <shellapi.h>
namespace ui = ImGui;
using V = ImVec2;
using C = ImU32;
inline C rgb(unsigned hex) { return IM_COL32(hex >> 16, (hex >> 8) & 255, hex & 255, 255); }
struct View : State, TranslationState {
    ImFont *body, *bold, *caption, *title, *icon, *mono;
    ImFont *menuFonts[MenuStyle::fontCount];
    ImFont *menuFont;
    ImDrawList *dl;
    C bg, panel, ink, muted, line, hover, accent, tint, card, green;
    float W, H, bodyH = 0, left;
    float monitorH = 268.f;
    int monitorTab = 0;
    bool focus = true, scroll = false;
    uint64_t draftRequest = 0;
    bool sendAfterDraftTranslation = false;
    ChatSelection chatTextSelection;
    string selectionChatId;
    int selectionChatIndex = -1;
    // IDE-03: image-tab pan drag — which doc the drag belongs to, the anchor
    // mouse position and the scroll offsets when the drag started.
    int imgPanDoc = -1;
    float imgPanX = 0, imgPanY = 0, imgPanScrollX = 0, imgPanScrollY = 0;
    string filter;
    Artifact artifact;
    vector<Artifact> chatMarkdown;
    void renderMarkdown(const Artifact &doc, float content, float top = 0.f, ChatSelection *selection = nullptr);
    local::Tools tools;
    void openLocal(fs::path p);
    void archiveRows(const fs::path&, const wstring&, int, int&);
    void pollTools();
    void showGit();
    void gitPanel();
    future<local::Result> diffJob;
    uint64_t diffRequest = 0;
    bool openDiffTab(const fs::path &repository, const fs::path &path, local::Task task);
    bool executeDiffCommand(Chat &c);
    void drawDiffTab(Document &doc, float right);
    void drawDiffText(const string &data, bool colorPatch);
    ImFont *heading;
    void artifactPanel(float x, float w);
    void artifactText(const string &s, float w, ChatSelection *selection);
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
    bool replacing = false;
    string replacement;
    Artifact editorPreview;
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
        for (int i = 0; i < MenuStyle::fontCount; ++i)
            menuFonts[i] = load("segoeui", float(MenuStyle::baseFontSize + i * MenuStyle::fontStep), chars);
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
        MONITORINFO display{sizeof(display)};
        const auto monitor = MonitorFromWindow(win, MONITOR_DEFAULTTONEAREST);
        const int monitorHeight = GetMonitorInfoW(monitor, &display)
            ? display.rcMonitor.bottom - display.rcMonitor.top : 1080;
        menuFont = menuFonts[MenuStyle::fontIndex(monitorHeight)];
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
        sidebarStale = true; // WS-02: the scratch chat rejoins the listing
    }
    void runUndo() {
        RollbackReport rep;
        string uerr;
        if (!llm.undoLast(rep, uerr)) {
            MessageBoxW(win, fromUtf(i18n::diagnostic(uerr)).c_str(), fromUtf(uiText(UiKey::UiHelixUndo)).c_str(), MB_ICONINFORMATION);
            return;
        }
        reloadCleanDocs();
        if (!rep.conflicts.empty()) {
            string msg = i18n::format(uiLanguage, UiKey::RestoredCount, rep.restored_files, rep.conflicts.size()) + "\n";
            for (const auto &c : rep.conflicts)
                msg += " - " + utf(c.path) + ": " + c.reason + "\n";
            MessageBoxW(win, fromUtf(msg).c_str(), fromUtf(uiText(UiKey::UiHelixUndoConflict)).c_str(), MB_ICONWARNING);
        }
    }
    void approvalModal() {
        if (llm.hasApprovalPending() && !ui::IsPopupOpen(uiText(UiKey::UiApproveToolCall)))
            ui::OpenPopup(uiText(UiKey::UiApproveToolCall));
        ui::PushStyleVar(ImGuiStyleVar_WindowPadding, {18, 16});
        if (ui::BeginPopupModal(uiText(UiKey::UiApproveToolCall), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            string tool, args, reason;
            {
                lock_guard lk(llm.approvalMu);
                tool = llm.approvalTool;
                args = llm.approvalArgs;
                reason = llm.approvalReason;
            }
            ui::PushFont(bold);
            ui::Text(uiText(UiKey::UiToolApprovalRequiredS), tool.c_str());
            ui::PopFont();
            ui::Spacing();
            if (!llm.hasApprovalPending()) ui::CloseCurrentPopup();
            auto display = ui::GetIO().DisplaySize;
            ui::BeginChild("approval-details", {std::min(600.f, display.x * .8f),
                                                std::min(260.f, display.y * .45f)});
            ui::PushFont(mono);
            ui::PushTextWrapPos(0.f);
            const auto details = i18n::approval(uiLanguage, reason);
            ui::TextUnformatted(details.c_str());
            if (tool != "run_cmd" && tool != "helix_action")
                ui::TextUnformatted(args.c_str());
            ui::PopTextWrapPos();
            ui::PopFont();
            ui::EndChild();
            ui::Spacing();
            ui::Separator();
            ui::Spacing();
            if (ui::Button(uiText(UiKey::UiApproveOnce), {196, 32})) {
                llm.respondApproval(true);
                ui::CloseCurrentPopup();
            }
            ui::SameLine();
            if (ui::Button(uiText(UiKey::UiDeny), {110, 32}) || ui::IsKeyPressed(ImGuiKey_Escape)) {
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
        const char *labels[] = {uiText(UiKey::UiHideInHelix), uiText(UiKey::UiHideInOpenCodeDesktop)};
        ui::Separator();
        ui::TextUnformatted(uiText(UiKey::UiRivaTunerOverlay));
        for (int i = 0; i < 2; ++i) {
            if (refreshOverlay)
                state[i] = overlayProfile(targets[i], L"status");
            if (state[i] != 10 && state[i] != 11) {
                ui::TextDisabled(uiText(UiKey::UiRTSSProfileUnavailable));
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
                    MessageBoxW(win, fromUtf(uiText(UiKey::UiRTSSDidNotConfirmThe)).c_str(),
                                L"Helix", MB_ICONWARNING);
            }
        }
        ui::TextDisabled(uiText(UiKey::UiAppliedImmediatelyWindowsMayAsk));
        ui::TextDisabled(uiText(UiKey::UiRestartTheAffectedAppIf));
    }
    enum class Page { Agent, Editor, Languages, Backend, Skills, Guardrails, General, Mcp, About };
    optional<helix::Skills> catalog;
    vector<string> skillNames, originalSkills;
    string skillQuery, skillTask;
    void skillPage();
    Page settingsPage = Page::Agent;
    Preferences draftSettings;
    std::atomic_bool downloadCancel{false};
    std::future<void> packDownload;
    std::string packError;
    bool packDownloaded = false;
    bool settingsRequested = false;
    bool refreshOverlay = false;
    ImFont *editorFonts[11]{};
    void showSettings(Page page) {
        settingsPage = page;
        settingsRequested = true;
    }
    void settingsPanel();
    bool confirmUnload();
    vector<fs::path> chatModelFiles;
    void chatModelPicker(bool clicked, float x, float y, float width);
    void header() {
        rect(0, 0, W, 54, panel);
        rect(0, 53, W, 1, line);
        mark(28, 27, 15);
        text(52, 17, "HELIX", ink, bold);
        if (button("panels", sidebar ? left - 46 : 121, 11, 34, "\uE700", "", false,
                   uiText(UiKey::UiToggleSidebarCtrlB)))
            sidebar = !sidebar;
        float x = W / 2 - 102;
        rect(x, 8, 204, 38, hover, 11);
        rect(x + (ide ? 105 : 3), 11, 96, 32, card, 8);
        if (button("agent", x + 3, 11, 96, "\uE8BD", uiText(UiKey::Agent)))
            ide = false;
        if (button("ide", x + 105, 11, 96, "\uE943", "IDE"))
            ide = true;
        if (!ide && button("artifact", W - 219, 11, 129, "\uE8A5", uiText(UiKey::UiArtifact), artifact.visible,
                           uiText(UiKey::UiToggleArtifactCtrlShiftA)))
            toggleArtifact();
        if (llm.hasUndo() && button("undo", W - (ide ? 164 : 257), 11, 34, "\uE7A7", "", false,
                                    uiText(UiKey::UiUndoLastAgentEdit)))
            runUndo();
        if (ide && button("sideChat", W - 124, 11, 34, "\uE8BD", "", sideChat, uiText(UiKey::UiAgentPanel)))
            sideChat = !sideChat;
        if (button("theme", W - 84, 11, 34, dark ? "\uE706" : "\uE708", "", false,
                   dark ? tr(TextKey::LightTheme) : tr(TextKey::DarkTheme))) {
            dark = !dark;
            if (!llm.busy)
                persist();
        }
        if (button("settings", W - 44, 11, 34, "\uE713", "", false, tr(TextKey::SettingsTip)))
            showSettings(ide ? Page::Editor : Page::Agent);
    }
    fs::path workspaceParent;
    string workspaceName;
    bool changeWorkspace(const fs::path &path, bool create) {
        if (tools.job.valid() || tools.listing.valid() || tools.reading.valid()) {
            MessageBoxW(win,fromUtf(uiText(UiKey::UiWaitForTheCurrentGit)).c_str(),L"Helix",MB_ICONINFORMATION);
            return false;
        }
        if (!switchWorkspace(path, create))
            return false;
        artifact.clear();
        editorPreview.clear();
        tools = {};
        selectedFolder = root;
        expanded = {root / "src", root / "include", root / "include/helix"};
        filter.clear();
        findOpen = findFocus = scroll = false;
        focus = true;
        sidebarStale = true; // WS-02: the workspace set and its chats changed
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
                MessageBoxW(win, fromUtf(uiText(UiKey::UiChooseAWritableFolderInside)).c_str(), fromUtf(uiText(UiKey::Guardrails)).c_str(), MB_ICONWARNING);
                return false;
            }
            MessageBoxW(win, fromUtf(uiText(UiKey::UiCouldNotCreateThisItem)).c_str(),
                        fromUtf(uiText(UiKey::UiExplorer)).c_str(), MB_ICONWARNING);
            return false;
        }
        selectedFolder = folder ? target : target.parent_path();
        for (auto dir = selectedFolder; !dir.empty() && dir != root && dir != dir.root_path(); dir = dir.parent_path())
            expanded.insert(dir);
        if (!folder) open(target);
        return true;
    }
    bool wsNewRequested = false; // WS-01: composer chip asks the top-level dialog to open
    void newWorkspaceDialog() {
        if (wsNewRequested) {
            wsNewRequested = false;
            ui::OpenPopup(uiText(UiKey::NewWorkspace));
        }
        const bool project = creating == CreateKind::Workspace;
        const bool file = creating == CreateKind::File;
        ui::PushStyleVar(ImGuiStyleVar_WindowPadding, {20, 18});
        if (ui::BeginPopupModal(project ? uiText(UiKey::NewWorkspace) : file ? uiText(UiKey::UiNewFile) : uiText(UiKey::UiNewFolder), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ui::TextUnformatted(project ? uiText(UiKey::UiWorkspaceName) : file ? uiText(UiKey::UiFileName) : uiText(UiKey::UiFolderName));
            if (ui::IsWindowAppearing())
                ui::SetKeyboardFocusHere();
            ui::SetNextItemWidth(400);
            bool enter = ui::InputTextWithHint("##name", project ? uiText(UiKey::UiMyProject) : file ? "main.cpp" : "src", &workspaceName,
                                               ImGuiInputTextFlags_EnterReturnsTrue);
            ui::Spacing();
            ui::TextUnformatted(uiText(UiKey::UiCreateIn));
            ui::PushTextWrapPos(418);
            ui::TextDisabled("%s", utf(workspaceParent).c_str());
            ui::PopTextWrapPos();
            if (ui::Button(uiText(UiKey::UiBrowse), {100, 30})) {
                auto parent = workspace::choose(win, workspaceParent, fromUtf(uiText(UiKey::UiChooseParentFolder)).c_str());
                if (!parent.empty())
                    workspaceParent = parent;
            }
            auto name = fromUtf(workspaceName);
            bool valid = workspace::validName(name.native());
            ui::Spacing();
            if (!workspaceName.empty() && !valid)
                ui::TextDisabled(uiText(UiKey::UiEnterAValidWindowsName));
            else
                ui::TextDisabled("%s", project ? uiText(UiKey::UiANewFolderWillBe) : uiText(UiKey::UiExistingItemsWillNotBe));
            ui::Spacing();
            if (ui::Button(tr(TextKey::Cancel), {100, 32}) || ui::IsKeyPressed(ImGuiKey_Escape))
                ui::CloseCurrentPopup();
            ui::SameLine(235);
            ui::BeginDisabled(!valid);
            ui::PushStyleColor(ImGuiCol_Button, tint);
            ui::PushStyleColor(ImGuiCol_Text, accent);
            if ((ui::Button(project ? uiText(UiKey::UiCreateWorkspace) : file ? uiText(UiKey::UiCreateFile) : uiText(UiKey::UiCreateFolder), {185, 32}) || enter) && valid &&
                createItem(workspaceParent / name))
                ui::CloseCurrentPopup();
            ui::PopStyleColor(2);
            ui::EndDisabled();
            ui::EndPopup();
        }
        ui::PopStyleVar();
    }
#include "context_panel.inl"
    // WS-02: cross-workspace chat listing. Rebuilt only when chats, workspaces
    // or their indexes change (sidebarStale) — never per frame. The three
    // latest chats appear under Recent with their workspace named; every
    // remaining chat stays under a collapsible heading of its workspace.
    struct SidebarWorkspace {
        fs::path root, history;
        string label;
        bool missing = false; // the root folder no longer exists on disk
        bool current = false; // this is the active workspace
        vector<helix::workspaces::ChatRow> chats; // last activity first
    };
    struct RecentChat {
        int ws = -1;
        helix::workspaces::ChatRow row;
    };
    vector<SidebarWorkspace> chatWorkspaces;
    vector<RecentChat> recentChats;
    vector<pair<int, vector<helix::workspaces::ChatRow>>> chatGroups;
    set<string> collapsedWorkspaces; // root keys of folded groups
    bool sidebarStale = true;

    void refreshSidebar() {
        sidebarStale = false;
        chatWorkspaces.clear();
        recentChats.clear();
        chatGroups.clear();
        std::error_code ec;
        auto entries = helix::workspaces::list(storage, home);
        // The active workspace is always listed, even when its storage failed
        // to open; a later duplicate of the same root is dropped.
        bool haveCurrent = false;
        for (auto &e : entries) {
            std::error_code eq;
            if (!root.empty() && (fs::equivalent(e.root, root, eq) || e.root == root)) {
                e.history = historyStorage;
                haveCurrent = true;
                break;
            }
        }
        if (!haveCurrent && !root.empty())
            entries.push_back({root, historyStorage});
        // Display names: the folder name, qualified with the parent when two
        // workspaces share it, so same-name roots stay distinct (WS-01 rule).
        vector<pair<string, int>> nameCount;
        for (auto &e : entries) {
            auto name = shortName(e.root);
            bool counted = false;
            for (auto &c : nameCount)
                if (c.first == name) {
                    c.second++;
                    counted = true;
                    break;
                }
            if (!counted)
                nameCount.push_back({name, 1});
        }
        for (auto &e : entries) {
            SidebarWorkspace w;
            w.root = e.root;
            w.history = e.history;
            w.missing = !fs::is_directory(w.root, ec);
            auto name = shortName(w.root);
            bool duplicate = false;
            for (auto &c : nameCount)
                if (c.first == name && c.second > 1) {
                    duplicate = true;
                    break;
                }
            if (duplicate && w.root.has_parent_path())
                w.label = shortName(w.root.parent_path()) + "/" + name;
            else
                w.label = name;
            std::error_code eq;
            if (!root.empty() && (fs::equivalent(w.root, root, eq) || w.root == root))
                w.current = true;
            try {
                w.chats = helix::workspaces::readIndex(w.history);
            } catch (...) {
                w.chats.clear();
            }
            std::sort(w.chats.begin(), w.chats.end(), [](const auto &a, const auto &b) {
                return a.modified != b.modified ? a.modified > b.modified : a.position < b.position;
            });
            w.chats.erase(std::remove_if(w.chats.begin(), w.chats.end(),
                             [](const auto &c) { return c.title.empty(); }),
                           w.chats.end());
            chatWorkspaces.push_back(std::move(w));
        }
        // Three latest chats across all workspaces; ties keep workspace order.
        vector<pair<int64_t, pair<int, int>>> order; // (modified, (workspace, row))
        for (size_t i = 0; i < chatWorkspaces.size(); ++i)
            for (size_t j = 0; j < chatWorkspaces[i].chats.size(); ++j)
                order.push_back({chatWorkspaces[i].chats[j].modified, {int(i), int(j)}});
        std::sort(order.begin(), order.end(), [](const auto &a, const auto &b) {
            return a.first != b.first ? a.first > b.first : a.second < b.second;
        });
        set<pair<int, int>> taken;
        for (size_t i = 0; i < order.size() && i < 3; ++i) {
            recentChats.push_back({order[i].second.first, chatWorkspaces[order[i].second.first].chats[order[i].second.second]});
            taken.insert(order[i].second);
        }
        // Every remaining chat stays under its workspace heading; the groups
        // themselves are ordered by their newest chat.
        for (size_t i = 0; i < chatWorkspaces.size(); ++i) {
            vector<helix::workspaces::ChatRow> rest;
            for (size_t j = 0; j < chatWorkspaces[i].chats.size(); ++j)
                if (!taken.count({int(i), int(j)}))
                    rest.push_back(chatWorkspaces[i].chats[j]);
            if (!rest.empty())
                chatGroups.push_back({int(i), std::move(rest)});
        }
        std::sort(chatGroups.begin(), chatGroups.end(), [](const auto &a, const auto &b) {
            return a.second.front().modified != b.second.front().modified
                       ? a.second.front().modified > b.second.front().modified
                       : a.first < b.first;
        });
    }
    void history() {
        if (sidebarStale)
            refreshSidebar();
        if (button("new", 12, 72, left - 24, "\uE710", tr(TextKey::NewChat), true))
            newChat();
        text(left - 65, 80, "Ctrl+N", accent, caption);
        ui::BeginDisabled(llm.busy);
        if (button("newWorkspace", 12, 109, left - 24, "\uE8F4", tr(TextKey::NewWorkspace))) {
            creating = CreateKind::Workspace;
            workspaceParent = root.parent_path();
            workspaceName.clear();
            ui::OpenPopup(uiText(UiKey::NewWorkspace));
        }
        if (button("openWorkspace", 12, 144, left - 24, "\uE8E5", tr(TextKey::OpenWorkspace))) {
            auto selected = workspace::choose(win, root.parent_path(), fromUtf(uiText(UiKey::OpenWorkspace)).c_str());
            if (!selected.empty())
                changeWorkspace(selected, false);
        }
        ui::EndDisabled();
        ui::SetCursorScreenPos({13, 188});
        ui::SetNextItemWidth(left - 26);
        ui::InputTextWithHint("##find", tr(TextKey::SearchChats), &search);
        text(22, 238, tr(TextKey::Workspace), muted, bold);
        if (button("editors", 12, 264, left - 24, "\uE8DA", shortName(root), false, tr(TextKey::OpenIDE)))
            ide = true;
        if (!docs.empty() && button("current", 26, 296, left - 42, "\uE943", shortName(docs[active]->path),
                                    false, tr(TextKey::OpenActive)))
            ide = true;
        float top = docs.empty() ? 350.f : 382.f;
        rect(20, top - 46, left - 40, 1, line);
        text(22, top - 29, tr(TextKey::Recent), muted, bold);
        contextPanel(top);
        ui::SetCursorScreenPos({9, top});
        ui::PushID(utf(root).c_str());
        ui::BeginChild("history", {left - 18, max(40.f, bodyH - top - 100)});
        dl = ui::GetWindowDrawList();
        // WS-02: three latest chats across all workspaces (each names its
        // workspace), then the remaining chats under collapsible workspace
        // headings. A chat is listed once; search spans every group.
        string openId, delId;
        fs::path openRoot;
        int shown = 0;
        float cy = top - ui::GetScrollY();
        auto matches = [&](const string &title) {
            return search.empty() || StrStrIW(fromUtf(title).c_str(), fromUtf(search).c_str());
        };
        auto chatIndex = [&](const string &id) {
            for (int i = 0; i < int(chats.size()); ++i)
                if (chats[i].id == id)
                    return i;
            return -1;
        };
        bool recentShown = false;
        for (const auto &r : recentChats) {
            if (!matches(r.row.title))
                continue;
            const auto &w = chatWorkspaces[r.ws];
            const int sel = w.current ? chatIndex(r.row.id) : -1;
            if (hit("recent:" + r.row.id, 11, cy, left - 54, 44, "", sel < 0) && !llm.busy) {
                if (sel >= 0) {
                    if (sel != chat) {
                        artifact.clear();
                        llm.resetSession();
                    }
                    chat = sel;
                    scroll = true;
                } else {
                    // Another workspace: changeWorkspace refuses busy sessions
                    // and asks about unsaved docs and drafts before switching.
                    openRoot = w.root;
                    openId = r.row.id;
                }
            }
            if (sel >= 0)
                rect(11, cy, left - 54, 44, hover, 7);
            text(21, cy + 3, r.row.title, ink, body, left - 68);
            text(21, cy + 24, w.label, muted, caption, left - 68);
            if (w.current && button("rmc:" + r.row.id, left - 42, cy + 6, 30, "\uE74D", "", false, tr(TextKey::DeleteChat)) &&
                !llm.busy)
                delId = r.row.id;
            ++shown;
            recentShown = true;
            cy += 48;
        }
        if (recentShown) {
            rect(11, cy, left - 54, 1, line);
            cy += 10;
        }
        for (const auto &g : chatGroups) {
            const auto &w = chatWorkspaces[g.first];
            const auto key = utf(w.root);
            const bool folded = collapsedWorkspaces.count(key) > 0;
            if (hit("ws:" + key, 11, cy, left - 54, 32, "", true)) {
                if (folded)
                    collapsedWorkspaces.erase(key);
                else
                    collapsedWorkspaces.insert(key);
            }
            text(15, cy + 9, folded && search.empty() ? "\uE76C" : "\uE70D", muted, icon);
            const string count = to_string(g.second.size());
            const float labelW = left - 86 - width(caption, count); // leave room for the count
            text(35, cy + 8, ellipsize(bold, w.label, labelW), ink, bold);
            text(left - 47 - width(caption, count), cy + 10, count, muted, caption);
            cy += 36;
            if (folded && search.empty())
                continue; // an active search reveals matches inside folded groups
            for (const auto &row : g.second) {
                if (!matches(row.title))
                    continue;
                const int sel = w.current ? chatIndex(row.id) : -1;
                if (hit("row:" + row.id, 11, cy, left - 54, 32, "", sel < 0) && !llm.busy) {
                    if (sel >= 0) {
                        if (sel != chat) {
                            artifact.clear();
                            llm.resetSession();
                        }
                        chat = sel;
                        scroll = true;
                    } else {
                        openRoot = w.root;
                        openId = row.id;
                    }
                }
                if (sel >= 0)
                    rect(11, cy, left - 54, 32, hover, 7);
                text(21, cy + 7, row.title, ink, body, left - 68);
                if (w.current && button("rm:" + row.id, left - 42, cy, 30, "\uE74D", "", false, tr(TextKey::DeleteChat)) &&
                    !llm.busy)
                    delId = row.id;
                ++shown;
                cy += 36;
            }
            cy += 6;
        }
        if (!shown)
            text(22, top + 5, search.empty() ? tr(TextKey::NoChats) : tr(TextKey::NoMatches), muted, caption);
        ui::EndChild();
        ui::PopID();
        dl = ui::GetWindowDrawList();
        if (!delId.empty()) {
            const int del = chatIndex(delId);
            if (del >= 0 && MessageBoxW(win, fromUtf(uiText(UiKey::UiDeleteThisLocalConversation)).c_str(), L"Helix", MB_YESNO) == IDYES) {
                artifact.clear();
                llm.resetSession();
                try { histories.remove(delId); }
                catch (const exception &e) { historyError(e); return; }
                chats.erase(chats.begin() + del);
                if (chats.empty())
                    chats.emplace_back();
                chat = 0;
                persist();
                sidebarStale = true;
            }
        }
        if (!openRoot.empty()) {
            // Opening another workspace's chat. A vanished root is reported
            // instead of switched to; otherwise changeWorkspace handles busy
            // sessions, unsaved documents and drafts before the switch.
            if (!llm.busy) {
                std::error_code ec2;
                if (!fs::is_directory(openRoot, ec2))
                    MessageBoxW(win, fromUtf(uiText(UiKey::UiWorkspaceFolderMissing)).c_str(), L"Helix", MB_ICONWARNING);
                else if (changeWorkspace(openRoot, false)) {
                    const int found = chatIndex(openId);
                    if (found >= 0) {
                        chat = found;
                        scroll = true;
                    }
                }
            }
            openRoot.clear();
            openId.clear();
        }
        rect(16, bodyH - 98, left - 32, 1, line);
        if (button("local", 13, bodyH - 82, left - 26, "\uE7F4", tr(TextKey::LocalWorkspace), false, tr(TextKey::ModelSettings)))
            showSettings(Page::Backend);
        text(48, bodyH - 51, utf(root), muted, caption, left - 56);
    }
    void attachDoc() {
        if (docs.empty())
            return;
        auto &d = *docs[active];
        if (d.diff) {
            if (!d.diff->patch.empty()) attach(d.path, d.diff->patch);
            focus = true;
            return;
        }
        if (d.markdownPreview) { attach(d.path,d.original); focus=true; return; }
        if (d.image) {
            // IDE-03: an image tab attaches the picture itself, not text.
            attachImage(d.path);
            focus = true;
            return;
        }
        auto s = d.editor.GetSelectedText();
        attach(d.path, s.empty() ? d.contents() : s);
        focus = true;
    }
    string chatTranscript() const {
        const auto &msgs = chats[chat].messages;
        string out;
        for (const auto &message : msgs)
            if (!message.content.empty()) {
                if (!out.empty()) out += "\n\n";
                out += message.content;
            }
        return out;
    }
    // WS-01: shorten to fit maxW with an ellipsis, cutting on UTF-8 boundaries.
    string ellipsize(ImFont *f, string s, float maxW) {
        if (width(f, s) <= maxW)
            return s;
        while (!s.empty()) {
            do s.pop_back(); while (!s.empty() && (s.back() & 0xC0) == 0x80);
            if (width(f, s + "...") <= maxW)
                break;
        }
        return s + "...";
    }
    // Label for the active workspace. Falls back to "parent/name" when the folder
    // shares its name with the HELIX home (so two same-name roots stay distinct).
    string workspaceLabel() const {
        if (root.empty())
            return tr(TextKey::NoProject);
        string name = shortName(root);
        if (!home.empty() && root != home && name == shortName(home) && root.has_parent_path())
            name = shortName(root.parent_path()) + "/" + name;
        return name;
    }
    void workspaceChip(float x, float y, float w) {
        const bool none = root.empty();
        const bool icononly = w < 90;
        const string label = workspaceLabel();
        if (hit("workspaceChip", x, y, w, 32, "", true))
            ui::OpenPopup("workspace-switch");
        if (ui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
            ui::SetTooltip("%s", none ? uiText(UiKey::UiNoProjectOpenClickTo)
                                      : (uiText(UiKey::UiWorkspace) + utf(root) + uiText(UiKey::UiNClickToSwitch)).c_str());
        text(x + (icononly ? (w - 15) * .5f : 10), y + 9, "\uE8B7", none ? muted : accent, icon);
        if (!icononly)
            text(x + 33, y + 7, ellipsize(body, label, w - 41), none ? muted : ink, body, w - 37);
        ui::SetNextWindowPos({x, y - 4}, ImGuiCond_Appearing, {0.f, 1.f});
        if (const MenuStyle menu(menuFont); ui::BeginPopup("workspace-switch")) {
            ui::TextUnformatted(label.c_str());
            ui::PushTextWrapPos(420 * (menuFont->FontSize / MenuStyle::baseFontSize));
            ui::TextDisabled("%s", none ? uiText(UiKey::UiNoProjectIsOpen) : utf(root).c_str());
            ui::PopTextWrapPos();
            ui::Separator();
            ui::BeginDisabled(llm.busy);
            if (ui::MenuItem(uiText(UiKey::UiOpenWorkspaceLabel))) {
                auto selected = workspace::choose(win, root.empty() ? fs::path{} : root.parent_path(), fromUtf(uiText(UiKey::OpenWorkspace)).c_str());
                if (!selected.empty())
                    changeWorkspace(selected, false);
            }
            if (ui::MenuItem(uiText(UiKey::UiNewWorkspaceLabel))) {
                creating = CreateKind::Workspace;
                workspaceParent = root.parent_path();
                workspaceName.clear();
                ui::CloseCurrentPopup();
                wsNewRequested = true;
            }
            ui::EndDisabled();
            if (llm.busy)
                ui::TextDisabled(uiText(UiKey::UiSwitchingIsUnavailableWhileA));
            ui::EndPopup();
        }
    }
    void startDraftTranslation(Chat &c, bool sendAfter) {
        if (!previewsAvailable(translatePreviews) || llm.busy || draftTask.valid() ||
            c.draftBeforeEnglish || c.draft.size() > 8192 || c.draft.find_first_not_of(" \t\r\n") == string::npos)
            return;
        draftOriginal = c.draft;
        draftEnglish.clear();
        draftError.clear();
        c.draftTranslationNotice.clear();
        translateCancel.store(false);
        draftEpoch = translationEpoch;
        draftTask = std::async(std::launch::async, local::translate, draftOriginal, false, &translateCancel, activeTranslation);
        c.draftTranslationRequest = ++draftRequest;
        sendAfterDraftTranslation = sendAfter;
    }

    bool applyDraftTranslation(Chat &c) {
        if (!c.draftTranslationRequest || c.draftTranslationRequest != draftRequest || draftTask.valid())
            return false;
        c.draftTranslationRequest = 0;
        const bool sendAfter = std::exchange(sendAfterDraftTranslation, false);
        if (draftEpoch != translationEpoch || c.draft != draftOriginal) return false;
        if (!draftError.empty()) {
            c.draftTranslationNotice = i18n::diagnostic(draftError);
            return false;
        }
        if (draftEnglish.find_first_not_of(" \t\r\n") == string::npos || draftEnglish == c.draft) {
            c.draftTranslationNotice = uiText(UiKey::UiUnchangedTechnicalOrUnsupportedText);
            return false;
        }
        c.draftBeforeEnglish = move(c.draft);
        c.draft = move(draftEnglish);
        if (auto *input = ui::GetInputTextState(ui::GetID("##prompt")))
            input->ReloadUserBufAndMoveToEnd();
        focus = true;
        return sendAfter && !llm.busy && !settingsRequested &&
            !ui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup);
    }

    void composer(float x, float y, float w, float h) {
        auto &c = chats[chat];
        const bool sendTranslated = applyDraftTranslation(c);
        const bool showEnglish = previewsAvailable(translatePreviews);
        const bool twoRows = w < 440 && (showEnglish || c.draftBeforeEnglish.has_value());
        const float extraFooter = twoRows ? 38.f : 0.f;
        const bool translating = draftTask.valid() && c.draftTranslationRequest == draftRequest;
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
        if (focus && !settingsRequested && !ui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) {
            ui::SetKeyboardFocusHere();
            focus = false;
        }
        bool send = ui::InputTextMultiline("##prompt", &c.draft, {w - 20, h - inset - 48 - extraFooter},
                                           ImGuiInputTextFlags_EnterReturnsTrue);
        const bool translateAndSend = send && ui::GetIO().KeyCtrl && ui::GetIO().KeyShift;
        ui::PopStyleColor();
        // ImGui shares one text editor state between all inputs. Another field
        // owning it is normal. Only a right-click on the composer should request
        // its state for the context menu that opens on mouse release.
        const ImGuiID promptId = ui::GetItemID();
        ImGuiInputTextState* st = ui::GetInputTextState(promptId);
        if (!st && ui::IsItemClicked(ImGuiMouseButton_Right))
            ui::SetKeyboardFocusHere(-1);
        if (ide && !docs.empty() && ui::IsItemEdited() && c.draft.ends_with("@") &&
            (c.draft.size()==1 || isspace(static_cast<unsigned char>(c.draft[c.draft.size()-2]))))
            ui::OpenPopup("mentionFile");
        if (const MenuStyle menu(menuFont); ui::BeginPopup("mentionFile")) {
            for(auto &tab:docs) {
                if(tab->markdownPreview || tab->paged || tab->image)continue;
                auto label=utf(tab->path.lexically_relative(root));
                if(label.empty())label=utf(tab->path);
                if(ui::MenuItem(label.c_str())){
                    auto buffer=tab->contents();
                    if(buffer.size()<=48000 && buffer.find('\0')==string::npos){
                        attach(tab->path,buffer);
                        c.draft+=label+" ";
                        focus=true;
                    }else MessageBoxW(win,fromUtf(tr(TextKey::SnippetLimit)).c_str(),L"Helix",MB_ICONWARNING);
                }
            }
            ui::EndPopup();
        }
        if (const MenuStyle menu(menuFont); ui::BeginPopupContextItem()) {
            const bool hasSel = st != NULL && st->HasSelection();
            const int lo = st != NULL ? min(st->GetSelectionStart(), st->GetSelectionEnd()) : 0;
            const int hi = st != NULL ? max(st->GetSelectionStart(), st->GetSelectionEnd()) : 0;
            const char* clip = ui::GetClipboardText();
            const bool canPaste = st != NULL && clip != NULL && clip[0] != 0;
            const bool canUndo = st != NULL && st->Stb->undostate.undo_point != 0;
            const bool canRedo = st != NULL && st->Stb->undostate.redo_point != IMSTB_TEXTEDIT_UNDOSTATECOUNT;
            // STB_TEXTEDIT_K_UNDO / K_REDO (imgui_widgets.cpp): the menu drives the
            // same stb path as Ctrl+Z / Ctrl+Y, then mirrors TextA back to the draft.
            if (ui::MenuItem(tr(TextKey::Undo), "Ctrl+Z", false, canUndo)) {
                st->OnKeyPressed(0x20000A);
                st->ClearSelection();
                c.draft.assign(st->TextA.Data, st->TextLen);
                ui::CloseCurrentPopup();
            }
            if (ui::MenuItem(tr(TextKey::Redo), "Ctrl+Y", false, canRedo)) {
                st->OnKeyPressed(0x20000B);
                st->ClearSelection();
                c.draft.assign(st->TextA.Data, st->TextLen);
                ui::CloseCurrentPopup();
            }
            ui::Separator();
            // Cut has no stb entry point outside imgui_widgets.cpp, so emulate it:
            // copy the selection, erase it from the draft and reload with the caret
            // at the cut point. InputTextReconcileUndoState() records it as undoable.
            if (ui::MenuItem(tr(TextKey::Cut), "Ctrl+X", false, hasSel)) {
                const std::string sel(st->TextA.Data + lo, hi - lo);
                ui::SetClipboardText(sel.c_str());
                size_t b = (size_t)lo, e = (size_t)hi;
                e = min(e, c.draft.size());
                b = min(b, e);
                c.draft.erase(b, e - b);
                st->WantReloadUserBuf = true;
                st->ReloadSelectionStart = st->ReloadSelectionEnd = lo;
                ui::CloseCurrentPopup();
            }
            if (ui::MenuItem(tr(TextKey::Copy), "Ctrl+C", false, hasSel)) {
                const std::string sel(st->TextA.Data + lo, hi - lo);
                ui::SetClipboardText(sel.c_str());
                ui::CloseCurrentPopup();
            }
            // Paste filters like the built-in clipboard path (keep \n and printable /
            // multibyte bytes, drop \r and other controls) then replaces the selection
            // through the reload protocol. It only edits the draft; Enter still owns
            // submission, so pasting never sends.
            if (ui::MenuItem(tr(TextKey::Paste), "Ctrl+V", false, canPaste)) {
                std::string pasted;
                for (const char* s = clip; *s != 0; ++s) {
                    const unsigned char b = (unsigned char)*s;
                    if (b == '\n' || b >= 0x20)
                        pasted.push_back((char)b);
                }
                if (!pasted.empty()) {
                    size_t b = (size_t)lo, e = (size_t)hi;
                    e = min(e, c.draft.size());
                    b = min(b, e);
                    c.draft.replace(b, e - b, pasted);
                    st->WantReloadUserBuf = true;
                    st->ReloadSelectionStart = st->ReloadSelectionEnd = (int)(b + pasted.size());
                }
                ui::CloseCurrentPopup();
            }
            ui::Separator();
            if (ui::MenuItem(tr(TextKey::SelectAll), "Ctrl+A", false, st != NULL)) {
                st->SelectAll();
                st->CursorFollow = true;
                ui::CloseCurrentPopup();
            }
            ui::EndPopup();
        }
        if (c.draft.empty())
            text(x + 18, y + inset + 6, w < 480 ? tr(TextKey::Ask) : tr(TextKey::AskCode), muted);
        const float sendRow = y + h - 43;
        const float row = sendRow - extraFooter;
        const float sendX = x + w - 48;
        const float englishX = sendX - 60;
        const float revertX = (showEnglish ? englishX : sendX) - 40;
        const float controlsX = c.draftBeforeEnglish ? revertX : showEnglish ? englishX : sendX;
        const float footerRight = twoRows ? x + w - 14 : controlsX - 6;
        if (button("attach", x + 9, row, 33, "\uE710", "", false, uiText(UiKey::UiAttachATextFileOr))) {
            auto p = pick(win, L"Text & Images\0*.cpp;*.hpp;*.c;*.h;*.md;*.txt;*.json;*.py;*.glsl;*.gsc;*.png;*.jpg;*.jpeg;*.webp;*.bmp\0Images\0*.png;*.jpg;*.jpeg;*.webp;*.bmp\0All files\0*.*\0");
            if (!p.empty()) {
                auto ext = p.extension().wstring();
                CharLowerBuffW(ext.data(), DWORD(ext.size()));
                if (ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".webp" || ext == L".bmp") {
                    attachImage(p);
                } else {
                    error_code ec;
                    if (fs::file_size(p, ec) > 48000)
                        MessageBoxW(win, fromUtf(uiText(UiKey::UiChooseATextFileUp)).c_str(), L"Helix", MB_OK);
                    else
                        attach(p, readFile(p));
                }
            }
        }
        if (ide && button("active", x + 43, row, 33, "\uE8A5", "", false, uiText(UiKey::UiAttachSelectionOrActiveFile)))
            attachDoc();
        float m = x + (ide ? 79 : 47);
        bool compact = w < 490;
        const float skillsWidth = compact ? 33.f : max(83.f, width(bold, tr(TextKey::Skills)) + 42.f);
        if (button("skills", m, row, skillsWidth, "\uE82D", compact ? "" : tr(TextKey::Skills),
                   Skills::requested(c.draft), tr(TextKey::SkillsTip)))
            showSettings(Page::Skills);
        m += skillsWidth + 3;
        float modelWidth = std::clamp(footerRight - m, 30.f, 144.f);
        const bool chooseModel = hit("choose", m, row, modelWidth, 32);
        text(m + 7, row + 8,
             provider().displayName(model().model), ink,
             caption, modelWidth - 30);
        text(m + modelWidth - 20, row + 10, "\uE70D", muted, icon);
        chatModelPicker(chooseModel, m, row, modelWidth);
        const bool showThink = w > 490 && m + 240 <= footerRight;
        if (showThink && button("think", m + 148, row, 92, "\uEA80", uiText(UiKey::UiThink), thinking, uiText(UiKey::UiToggleThinking)))
            thinking = !thinking;
        // WS-01: active workspace chip. Sits between Think and the EN/Send controls
        // so neither is ever hidden; it shrinks (ellipsis, then icon-only) first.
        {
            const float wsLeft = (showThink ? m + 240 : m + modelWidth) + 6;
            const float avail = footerRight - wsLeft;
            if (avail >= 33)
                workspaceChip(wsLeft, row, min(avail, 260.f));
        }
        constexpr C sendColor = IM_COL32(113, 84, 223, 255);
        if (showEnglish) {
            const bool canTranslate = !llm.busy && !draftTask.valid() && !c.draftBeforeEnglish &&
                c.draft.size() <= 8192 && c.draft.find_first_not_of(" \t\r\n") != string::npos;
            const char *tip = translating ? uiText(UiKey::UiTranslatingOnCPU) :
                c.draftTranslationNotice.empty() ? uiText(UiKey::UiTranslateDraftShortcut) :
                c.draftTranslationNotice.c_str();
            const bool translate = hit("translate-draft", englishX, sendRow, 54, 34, tip, false);
            rect(englishX, sendRow, 54, 34, canTranslate || translating ? sendColor : tint, 17);
            const C color = canTranslate || translating ? IM_COL32_WHITE : muted;
            text(englishX + 8, sendRow + 10, "\uE8C1", color, icon);
            text(englishX + 27, sendRow + 8, translating ? "..." : "EN", color, caption);
            if (translate && canTranslate)
                startDraftTranslation(c, false);
        }
        if (c.draftBeforeEnglish) {
            const bool revert = hit("revert-translation", revertX, sendRow, 34, 34,
                                    uiText(UiKey::UiRestoreOriginalDraft), false);
            dl->AddCircleFilled({revertX + 17, sendRow + 17}, 17, tint, 40);
            text(revertX + 9, sendRow + 10, "\uE7A7", accent, icon);
            if (revert) {
                c.draft = move(*c.draftBeforeEnglish);
                c.draftBeforeEnglish.reset();
                c.draftTranslationNotice.clear();
                if (auto *input = ui::GetInputTextState(promptId))
                    input->ReloadUserBufAndMoveToEnd();
                focus = true;
            }
        }
        const bool click = hit("send", sendX, sendRow, 34, 34,
                               llm.busy ? uiText(UiKey::UiStopEsc) : uiText(UiKey::UiSendCtrlEnter), false);
        dl->AddCircleFilled({sendX + 17, sendRow + 17}, 17, llm.busy ? rgb(0xc04659) : sendColor, 40);
        if (llm.busy)
            rect(sendX + 11, sendRow + 11, 12, 12, IM_COL32_WHITE, 2);
        else
            text(sendX + 10, sendRow + 10, "\uE74A", IM_COL32_WHITE, icon);
        if (click && llm.busy)
            llm.cancel();
        else if (translateAndSend && !c.draftBeforeEnglish)
            startDraftTranslation(c, true);
        else if (!translating && (send || click || sendTranslated)) {
            if (!executeDiffCommand(c)) submit();
            scroll = true;
        }
    }

    void agent(float l, float area, bool compact) {
        auto &c = chats[chat];
        auto &selection = chatTextSelection;
        if (selectionChatIndex != chat || selectionChatId != c.id) {
            selectionChatIndex = chat;
            selectionChatId = c.id;
            selection = {};
        }
        float w = min(764.f, area - (compact ? 30 : 64)), x = l + (area - w) * .5f;
        const char *warning = tr(TextKey::AgentWarning);
        const float warningH = caption->CalcTextSizeA(caption->FontSize, FLT_MAX, w, warning).y + 6.f;
        chatMarkdown.resize(c.messages.size());
        bool empty = c.messages.empty();
        float h = compact ? 155.f : 152.f;
        float y = empty && !compact ? (bodyH - 40) * .5f - 3 : bodyH - h - 51;
        // UI-01: opening the monitor shrinks bodyH; keep the centered empty-chat
        // panel inside the content area (header bottom 54 .. monitor/status top
        // bodyH - 30) so the logo is never pushed into the top edge. Apply the
        // warningH offset *before* clamping so multiline warnings cannot push
        // the logo (top at y - 105 - 64 - 32 = y - 201) into the 54 px header.
        y -= warningH;
        if (empty && !compact) {
            const float lo = 54.f + 217.f;
            y = clamp(y, lo, max(lo, bodyH - 30.f - 206.f - warningH));
        }
        if (empty) {
            float mid = l + area * .5f, base = compact ? bodyH * .37f : y - 105;
            if (compact) {
                const float lo = 54.f + 104.f;
                base = clamp(base, lo, max(lo, bodyH - 30.f - 94.f));
            }
            mark(mid, base - 64, compact ? 24.f : 32.f);
            string s = compact ? tr(TextKey::WelcomeShort) : tr(TextKey::Welcome);
            ImFont *f = compact ? bold : title;
            text(mid - width(f, s) * .5f, base - 9, s, ink, f);
            if (compact) {
                string msg = tr(TextKey::AttachHint);
                text(mid - width(caption, msg) * .5f, base + 22, msg, muted, caption);
                if (!docs.empty() &&
                    button("link", mid - 82, base + 62, 164, "\uE8A5", tr(TextKey::AttachEditor), true))
                    attachDoc();
            } else {
                string sub = helix::i18n::format(uiLanguage, TextKey::WorkingIn, utf(root));
                if (width(caption, sub) > w) sub = helix::i18n::format(uiLanguage, TextKey::WorkingIn, shortName(root));
                text(mid - min(w, width(caption, sub)) * .5f, base + 35, sub, muted, caption, w);
                float cx = mid - 222, cy = y + h + warningH + 22;
                if (button("explain", cx, cy, 160, "\uE943", uiText(UiKey::UiExplainCode))) {
                    c.draft = "Explain this code and its main dependencies.\n";
                    if (!docs.empty())
                        attachDoc();
                    focus = true;
                }
                if (button("review", cx + 161, cy, 146, "\uE721", uiText(UiKey::UiReviewFile))) {
                    c.draft = "Review this file for bugs and suggest fixes.\n";
                    if (!docs.empty())
                        attachDoc();
                    focus = true;
                }
                if (button("plan", cx + 310, cy, 172, "\uE9D5", uiText(UiKey::UiPlanAChange))) {
                    c.draft = "Help me plan the following change: ";
                    focus = true;
                }
            }
        } else {
            ui::SetCursorScreenPos({x, 75});
            ui::BeginChild("messages", {w, y - 91});
            selection.beginFrame();
            auto selectableText = [&](const string &value) {
                ui::PushTextWrapPos(w - 16);
                const auto pos = ui::GetCursorScreenPos();
                ui::TextUnformatted(value.c_str());
                selection.wrapped(ui::GetItemRectMin(), ui::GetFont(), ui::GetFontSize(),
                                  ui::CalcWrapWidthForPos(pos, w - 16), value);
                ui::PopTextWrapPos();
            };
            auto follow = scroll || ui::GetScrollMaxY() - ui::GetScrollY() < 24;
            for (int i = 0; i < int(c.messages.size()); i++) {
                auto &m = c.messages[i];
                bool user = m.role == Role::User;
                ui::PushID(i);
                ui::PushFont(bold);
                ui::TextColored(ui::ColorConvertU32ToFloat4(user ? muted : accent), "%s",
                                user ? uiText(UiKey::UiYou) : "Helix");
                ui::PopFont();
                ui::SameLine();
                ui::PushFont(caption);
                if (!ide && !user && !m.content.empty() && (!llm.busy || i+1 < int(c.messages.size()))) {
                    if (ui::SmallButton(uiText(UiKey::UiArtifact))) artifact.reply(root, m.content);
                    ui::SameLine();
                }
                if (ui::SmallButton(tr(TextKey::Copy)))
                    ui::SetClipboardText(m.content.c_str());
                bool hasTranslation = translationIndex == i && translationSource == m.content && translationToHu == !user;
                if (previewsAvailable(translatePreviews) && !m.content.empty() && m.content.size() <= 8192 &&
                    (!llm.busy || i+1 < int(c.messages.size()))) {
                    ui::SameLine();
                    ui::BeginDisabled(translationTask.valid());
                    const string target = i18n::format(uiLanguage, TextKey::ToLocal, local::translationCode(activeTranslation));
                    if (ui::SmallButton(hasTranslation ? tr(TextKey::HidePreview) : user ? tr(TextKey::ToEnglish) : target.c_str())) {
                        translationIndex = hasTranslation ? -1 : i;
                        translationPreview.clear();
                        if (!hasTranslation) {
                            translationToHu = !user;
                            translationSource = m.content;
                            translateCancel.store(false);
                            chatEpoch = translationEpoch;
                            translationTask = std::async(std::launch::async, local::translate, m.content,
                                                         !user, &translateCancel, activeTranslation);
                        }
                    }
                    ui::EndDisabled();
                }
                ui::PopFont();
                ui::Spacing();
                if (auto it=c.details.find(i); !user && it!=c.details.end()) {
                    auto &info=it->second;
                    auto show=[](const string &s) {
                        ui::PushTextWrapPos(0);
                        ui::TextUnformatted(s.data(),s.data()+s.size());
                        ui::PopTextWrapPos();
                    };
                    if(info.requested || !info.reasoning.empty()){
                        auto ms=info.elapsed ? info.elapsed : GetTickCount64()-info.start;
                        string label=string(tr(TextKey::UiThinking))+" · "+to_string(ms/1000)+" s###thinking";
                        if(ui::TreeNode(label.c_str())){
                            if(info.reasoning.empty())ui::TextDisabled("%s",tr(TextKey::NoReasoningText));
                            else show(info.reasoning);
                            ui::TreePop();
                        }
                    }
                    if(!info.tools.empty() && ui::TreeNode("events","%s (%zu)",tr(TextKey::AgentTools),info.tools.size())){
                        int seq=0;
                        for(auto &[name,value]:info.tools){
                            ui::PushID(seq++);
                            if(ui::TreeNode("event","%s",name.c_str())){show(value=="[redacted]" ? string(tr(TextKey::HiddenSecret)) : value);ui::TreePop();}
                            ui::PopID();
                        }
                        ui::TreePop();
                    }
                }
                if (!m.content.empty()) selection.separator("\n\n");
                if (m.content.empty() && llm.busy) {
                    ui::TextDisabled("%s", llm.loaded ? uiText(UiKey::UiGenerating) : uiText(UiKey::UiLoadingModel));
                } else if (user || m.content.size() > 1024 * 1024) {
                    selectableText(m.content);
                } else if (!m.content.empty()) {
                    auto &doc = chatMarkdown[i];
                    doc.chatText(m.content, root);
                    renderMarkdown(doc, max(32.f, ui::GetContentRegionAvail().x - 6), 0.f, &selection);
                }
                if (hasTranslation) {
                    ui::Separator();
                    ui::TextDisabled("%s", translationTask.valid() ? uiText(UiKey::UiTranslatingOnCPU) :
                        translationPreview == m.content ? uiText(UiKey::UiUnchangedTechnicalOrUnsupportedText) :
                        uiText(UiKey::UiLocalPreviewTechnicalLinesMay));
                    if (!translationPreview.empty() && translationPreview != m.content) {
                        selection.separator("\n");
                        selectableText(translationPreview);
                        if (ui::SmallButton(uiText(UiKey::UiCopyPreview))) ui::SetClipboardText(translationPreview.c_str());
                    }
                }
                ui::Dummy({1, 20});
                ui::PopID();
            }
            const bool popupOpen = ui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup);
            const bool hovered = ui::IsWindowHovered();
            if (!popupOpen && ui::GetActiveID() == 0 && ui::IsWindowFocused() && ui::GetIO().KeyCtrl) {
                if (ui::IsKeyPressed(ImGuiKey_A, false)) selection.selectAll();
                if (ui::IsKeyPressed(ImGuiKey_C, false)) selection.copy();
            }
            selection.mouse(hovered, popupOpen,
                            dark ? IM_COL32(183, 166, 255, 75) : IM_COL32(101, 70, 204, 65));
            if (const MenuStyle menu(menuFont); ui::BeginPopupContextWindow("chatctx")) {
                const int n = int(c.messages.size());
                if (ui::MenuItem(tr(TextKey::SelectAll), "Ctrl+A", false, n > 0)) {
                    selection.selectAll();
                    ui::CloseCurrentPopup();
                }
                ui::Separator();
                if (ui::MenuItem(tr(TextKey::Copy), "Ctrl+C", false, selection.hasSelection())) {
                    selection.copy();
                    ui::CloseCurrentPopup();
                }
                if (ui::MenuItem(uiText(UiKey::UiCopyAll), nullptr, nullptr, n > 0)) {
                    ui::SetClipboardText(chatTranscript().c_str());
                    ui::CloseCurrentPopup();
                }
                ui::EndPopup();
            }
            if (follow)
                ui::SetScrollHereY(1);
            scroll = false;
            ui::EndChild();
        }
        ui::GetWindowDrawList()->AddText(caption, caption->FontSize, {x, y + h + 5}, muted, warning, nullptr, w);
        composer(x, y, w, h);
    }
    void fileContextMenu(const fs::path &path) {
        const auto absolute = utf(path);
        ui::PushID(absolute.c_str());
        if (const MenuStyle menu(menuFont); ui::BeginPopupContextItem("file-context")) {
            if (ui::MenuItem(uiText(UiKey::UiOpenFile))) {
                selectedFolder = path.parent_path();
                openLocal(path);
            }
            if (ui::MenuItem(uiText(UiKey::UiOpenContainingFolder))) {
                const auto folder = path.parent_path();
                std::error_code ec;
                if (!guardrails::within(root, folder) || !fs::is_directory(folder, ec) ||
                    reinterpret_cast<INT_PTR>(ShellExecuteW(win, L"open", folder.c_str(), nullptr, nullptr,
                                                            SW_SHOWNORMAL)) <= 32)
                    MessageBoxW(win, fromUtf(uiText(UiKey::UiCouldNotOpenContainingFolder)).c_str(),
                                L"Helix", MB_ICONWARNING);
            }
            if (ui::MenuItem(uiText(UiKey::UiOpenDiffTab), nullptr, false, !diffJob.valid())) {
                auto repository = path.parent_path();
                std::error_code ec;
                while (repository != root && !repository.empty() &&
                       !fs::exists(repository / ".git", ec))
                    repository = repository.parent_path();
                openDiffTab(repository, path, local::Task::Diff);
            }
            ui::Separator();
            if (ui::MenuItem(uiText(UiKey::UiCopyRelativeFilePath)))
                ui::SetClipboardText(utf(path.lexically_relative(root)).c_str());
            if (ui::MenuItem(uiText(UiKey::UiCopyAbsoluteFilePath)))
                ui::SetClipboardText(absolute.c_str());
            ui::EndPopup();
        }
        ui::PopID();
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
                if (file)
                    fileContextMenu(f);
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
        text(12, 73, uiText(UiKey::UiExplorer), ink, caption, max(0.f,left-168));
        auto addButton = [&](float x, bool folder) {
            bool pressed = hit(folder ? "newFolder" : "newFile", x, 64, 32, 32, folder ? uiText(UiKey::UiNewFolder) : uiText(UiKey::UiNewFile));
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
        if (button("switchTree", left - 154, 64, 32, "\uE8AB", "", false, tr(TextKey::IdeSwitch))) {
            ui::OpenPopup("worktrees");
        }
        if (const MenuStyle menu(menuFont); ui::BeginPopup("worktrees")) {
            auto base = root.parent_path().filename()==".worktrees" ? root.parent_path().parent_path() : root;
            error_code ec;
            auto entries = base / ".worktrees";
            if (fs::is_directory(entries,ec)) {
                if (ui::MenuItem(utf(base).c_str(),nullptr,root==base)) changeWorkspace(base,false);
                for(fs::directory_iterator it(entries,fs::directory_options::skip_permission_denied,ec),end; !ec && it!=end; it.increment(ec)){
                    auto dir=it->path();
                    if (fs::is_regular_file(dir/".git",ec) && ui::MenuItem(shortName(dir).c_str(),nullptr,root==dir))
                        changeWorkspace(dir,false);
                    ec.clear();
                }
                ui::Separator();
            }
            if (ui::MenuItem(tr(TextKey::OpenWorkspace))) {
                auto selected = workspace::choose(win, base, fromUtf(tr(TextKey::IdeSwitch)).c_str());
                if (!selected.empty()) changeWorkspace(selected, false);
            }
            ui::EndPopup();
        }
        bool newFile = addButton(left - 118, false);
        bool newFolder = addButton(left - 82, true);
        if (newFile || newFolder) {
            creating = newFile ? CreateKind::File : CreateKind::Folder;
            workspaceName.clear();
            workspaceParent = selectedFolder.empty() ? root : selectedFolder;
            ui::OpenPopup(newFile ? uiText(UiKey::UiNewFile) : uiText(UiKey::UiNewFolder));
        }
        if (hit("rootFolder", 8, 108, left - 90, 32, uiText(UiKey::UiSelectWorkspaceRoot)))
            selectedFolder = root;
        if (button("openFile", left - 46, 64, 32, "\uE8E5", "", false, uiText(UiKey::UiOpenFileCtrlO)))
            openLocal(pick(win));
        text(20, 119, "\uE8DA", muted, icon);
        text(45, 116, shortName(root), ink, bold, left - 122);
        if (button("git",left-79,108,68,"\uE8F1","Git",tools.gitOpen,uiText(UiKey::UiSourceControlCtrlShiftG)))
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
    // IDE-02: paged read-only view for very large files. Only the lines
    // inside the viewport are submitted, so a 100 MiB log costs the same per
    // frame as a small one. Long lines are sliced to the visible width and
    // scroll horizontally; the view never writes, so CRLF and BOM stay put.
    void pagedView(Document &d, float right) {
        float w = right - left;
        text(left + 14, 108, utf(d.path.lexically_relative(root)), muted, caption, w - 350);
        const ImVec2 ePos{left + 8.f, 141.f};
        const ImVec2 eSize{w - 15.f, max(40.f, bodyH - 176.f)};
        ui::SetCursorScreenPos(ePos);
        ui::PushFont(editorFonts[fontSize - 14]);
        ui::BeginChild(("##paged" + utf(d.path)).c_str(), eSize, false,
                       ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoMove);
        dl = ui::GetWindowDrawList();
        auto *f = ui::GetFont();
        const float fsz = f->FontSize;
        const float charW = width(f, " ");
        const float lineH = ui::GetTextLineHeightWithSpacing();
        const auto base = ui::GetCursorScreenPos(); // Pos - Scroll + padding
        const int total = int(d.lineStarts.size()) + 1;
        const int first = max(0, min(int(ui::GetScrollY() / lineH), total - 1));
        const int last = min(total - 1, first + int(ui::GetContentRegionAvail().y / lineH) + 1);
        const string range = helix::i18n::format(uiLanguage, TextKey::Range, first + 1, last + 1, total);
        const float gutter = width(f, to_string(total)) + charW * 2.f;
        const int startChar = int(ui::GetScrollX() / charW);
        const int visChars = int(ui::GetContentRegionAvail().x / charW) + 2;
        string scratch;
        for (int i = first; i <= last; ++i) {
            const float y = base.y + float(i) * lineH;
            const string ln = to_string(i + 1);
            dl->AddText(f, fsz, {ePos.x + gutter - width(f, ln), y}, muted, ln.c_str());
            const char *b = d.original.data() + (i == 0 ? 0 : d.lineStarts[i - 1]);
            const char *end = (i + 1 < total) ? d.original.data() + d.lineStarts[i]
                                              : d.original.data() + d.original.size();
            int len = int(end - b);
            if (i == 0 && len >= 3 && d.original.starts_with("\xef\xbb\xbf")) {
                b += 3;
                len -= 3;
            }
            while (len > 0 && (b[len - 1] == '\n' || b[len - 1] == '\r'))
                --len;
            const int from = min(startChar, len);
            const int to = min(len, from + visChars);
            scratch.clear();
            scratch.append(b + from, b + to);
            for (auto &ch : scratch)
                if (ch == '\t')
                    ch = ' ';
            dl->AddText(f, fsz, {ePos.x + gutter, y}, ink, scratch.data(), scratch.data() + scratch.size());
        }
        // Reserve the whole scroll range with one item. ImGui resets the
        // content cursor relative to the scroll each frame, so the reserved
        // height and width stay stable while scrolling. The width cap keeps
        // float precision sane on megabyte-long lines.
        const float reserveW = gutter + min(float(d.maxLine) * charW, 16.f * 1024 * 1024) + charW * 2.f;
        ui::SetCursorPos({0.f, float(total) * lineH + 2.f});
        ui::Dummy({reserveW, 1.f});
        ui::EndChild();
        ui::PopFont();
        dl = ui::GetWindowDrawList();
        text(right - 334, 108, range, muted, caption, 192);
        text(right - 132, 108, uiText(UiKey::UiReadOnlyPaged), muted, caption, 126);
    }
    // IDE-02: loading banner with a cancel button, shown over the editor
    // area while open()'s worker reads the file.
    void loadingBanner(float right) {
        float w = right - left;
        rect(left, 141, w, 26, panel, 6);
        text(left + 12, 146, uiText(UiKey::UiReading) + shortName(loading.front().path) + " ...", muted, caption, w - 130);
        if (hit("cancelLoad", right - 112, 144, 94, 21, uiText(UiKey::UiCancelThisRead)))
            loading.front().cancel->store(true);
        text(right - 100, 146, tr(TextKey::Cancel), ink, caption);
    }
    // IDE-03: image tab viewer. Decoding and texture caching come from the
    // shared imgstore (the Artifact decoder), so limits, errors and the LRU
    // texture cache behave exactly like the Artifact preview. Text edits and
    // saving do not apply. Dragging inside the image pans it when the zoomed
    // image is larger than the viewport; wheel and scrollbars pan too.
    void imageView(Document &d, int idx, float right) {
        float w = right - left;
        auto &img = d.img;
        const ImVec2 bPos{left + 8.f, 141.f};
        const ImVec2 bSize{w - 15.f, max(40.f, bodyH - 176.f)};
        // 24 px of slack stands in for child padding + scrollbar room.
        const float fit = img.texture
                              ? min(1.f, min((bSize.x - 24.f) / img.width, (bSize.y - 24.f) / img.height))
                              : 0.f;
        const float current = d.zoom > 0 ? d.zoom : max(fit, .005f);
        // Top row: path, dimensions + zoom, zoom controls, reload.
        text(left + 14, 108, utf(d.path.lexically_relative(root)), muted, caption, w - 380);
        if (img.texture) {
            const string dims =
                to_string(img.width) + " \u00d7 " + to_string(img.height) + "  \u00b7  " +
                to_string(int(current * 100.f)) + "%";
            text(right - 368, 108, dims.c_str(), muted, caption, 156);
        } else {
            text(right - 368, 108, uiText(UiKey::UiNoImage), muted, caption, 156);
        }
        ui::SetCursorScreenPos({right - 239, 100});
        ui::PushFont(caption);
        if (ui::SmallButton(uiText(UiKey::UiFit)))
            d.zoom = 0;
        ui::SameLine();
        if (ui::SmallButton("-"))
            d.zoom = max(.005f, current / 1.25f);
        ui::SameLine();
        if (ui::SmallButton("1:1"))
            d.zoom = 1;
        ui::SameLine();
        if (ui::SmallButton("+"))
            d.zoom = min(4.f, current * 1.25f);
        ui::PopFont();
        if (button("imgReload", right - 48, 100, 32, "\uE72C", "", false, uiText(UiKey::UiReloadImage))) {
            imgstore::Image fresh;
            size_t budget = IDE_IMAGE_PIXELS;
            error_code ec;
            if (!fs::is_regular_file(d.path, ec))
                fresh.error = "Missing image file.";
            else if (fs::file_size(d.path, ec) > IDE_IMAGE_MAX)
                fresh.error = shortName(d.path) + " is over the 32 MiB image limit.";
            else
                imgstore::decode(d.path, fresh, budget);
            d.img = move(fresh);
            d.zoom = 0; // back to fit after a reload
        }
        ui::SetCursorScreenPos(bPos);
        ui::BeginChild(("##img" + utf(d.path)).c_str(), bSize, false,
                       ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoMove);
        if (!img.texture) {
            // Corrupt / oversized / missing: show the decoder's own message.
            ui::PushTextWrapPos(ui::GetCursorPosX() + bSize.x - 24.f);
            ui::TextUnformatted(img.error.empty() ? uiText(UiKey::UiCannotDecodeThisImage) : i18n::diagnostic(img.error).c_str());
            ui::PopTextWrapPos();
            ui::Dummy({1, 8});
            ui::TextDisabled(uiText(UiKey::UiFixTheFileThenUse));
        } else {
            const auto mouse = ui::GetMousePos();
            if (ui::IsMouseReleased(0) && imgPanDoc == idx)
                imgPanDoc = -1;
            else if (imgPanDoc == idx && ui::IsMouseDragging(0)) {
                ui::SetScrollX(imgPanScrollX - (mouse.x - imgPanX));
                ui::SetScrollY(imgPanScrollY - (mouse.y - imgPanY));
            } else if (ui::IsMouseClicked(0) && mouse.x >= bPos.x && mouse.x < bPos.x + bSize.x &&
                       mouse.y >= bPos.y && mouse.y < bPos.y + bSize.y &&
                       (img.width * current > bSize.x || img.height * current > bSize.y)) {
                imgPanDoc = idx;
                imgPanX = mouse.x;
                imgPanY = mouse.y;
                imgPanScrollX = ui::GetScrollX();
                imgPanScrollY = ui::GetScrollY();
            }
            const float iw = img.width * current, ih = img.height * current;
            // Centered when it fits, top-left when it scrolls (same as the
            // Artifact standalone preview). ui::Image reserves the scaled
            // area itself, so scrolling stays scroll-invariant.
            ui::SetCursorPosX(max(0.f, (bSize.x - iw) * .5f));
            ui::SetCursorPosY(max(0.f, (bSize.y - ih) * .5f));
            ui::Image(img.texture->id, {iw, ih});
        }
        ui::EndChild();
        dl = ui::GetWindowDrawList(); // restore the parent draw list (pagedView pattern)
    }
    void editorView(float right) {
        float w = right - left;
        if (docs.empty()) {
            if (loading.empty()) {
                if (button("open", left + w / 2 - 70, bodyH * .48f, 140, "\uE8E5", uiText(UiKey::UiOpenFile), true))
                    openLocal(pick(win));
            } else {
                loadingBanner(right);
            }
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
            const auto &tab = *docs[i];
            const string prefix = tab.diff ? string(uiText(UiKey::UiDiff)) + " " : tab.markdownPreview ? "[MD] " : "";
            text(x + 34, 66, prefix + shortName(tab.path), i == active ? ink : muted, caption, 117);
            if (button("close" + to_string(i), x + 150, 59, 30, docs[i]->dirty ? "\uEA3B" : "\uE711", "",
                       false, uiText(UiKey::UiCloseTab)))
                closing = i;
        }
        if (button("tabs", right - 38, 59, 32, "\uE70D", "", false, uiText(UiKey::UiAllTabs)))
            ui::OpenPopup("tabsMenu");
        if (const MenuStyle menu(menuFont); ui::BeginPopup("tabsMenu")) {
            for (int i = 0; i < int(docs.size()); ++i) {
                const auto &tab = *docs[i];
                const string prefix = tab.diff ? string(uiText(UiKey::UiDiff)) + " " :
                    tab.markdownPreview ? string(tr(TextKey::UiPreview)) + " " : "";
                ui::PushID(i);
                if (ui::MenuItem((prefix + utf(tab.path)).c_str(), nullptr, i == active))
                    active = i;
                ui::PopID();
            }
            ui::EndPopup();
        }
        if (closing >= 0 && docs[closing]->confirm(win)) {
            if(docs[closing]->markdownPreview) editorPreview.clear();
            docs.erase(docs.begin() + closing);
            active = max(0, min(active - (closing < active), int(docs.size()) - 1));
            return;
        }
        auto &d = *docs[active];
        if (d.diff) {
            drawDiffTab(d, right);
            return;
        }
        if (d.image) {
            // IDE-03: image tabs get their own viewer — no text edits, no
            // save, no find; zoom/pan/reload live in imageView().
            imageView(d, active, right);
            if (!loading.empty())
                loadingBanner(right);
            return;
        }
        if (d.markdownPreview) {
            for (auto &tab : docs) if (!tab->diff && !tab->markdownPreview && tab->path == d.path) {
                d.original = tab->contents();
                break;
            }
            editorPreview.chatText(d.original, d.path.parent_path());
            ui::SetCursorScreenPos({left + 14, 108});
            ui::BeginChild(("preview###md" + utf(d.path)).c_str(), {w - 28, max(40.f, bodyH - 144)});
            renderMarkdown(editorPreview, max(32.f, ui::GetContentRegionAvail().x - 6));
            ui::EndChild();
            return;
        }
        auto &e = d.editor;
        if (d.paged) {
            // Paged docs get no save, find or context menu — the viewer is
            // read-only and never touches the editor.
            pagedView(d, right);
            if (!loading.empty())
                loadingBanner(right);
            return;
        }
        // IDE-02: highlighting is capped — Colorize() scans the whole file on
        // every edit, so files above IDE_HL_MAX stay plain and get a label.
        const bool noHl = syntax && d.original.size() > IDE_HL_MAX;
        text(left + 14, 108, utf(d.path.lexically_relative(root)), muted, caption,
             max(0.f, w - 380 - (noHl ? 132 : 0)));
        if (noHl)
            text(right - 484, 108, uiText(UiKey::UiNoHighlighting), muted, caption, 118);
        if (e.IsReadOnly())
            text(right - 86, 108, uiText(UiKey::UiReadOnly), muted, caption);
        else if (button("save", right - 107, 100, 101, "\uE74E", uiText(UiKey::UiSave), false, uiText(UiKey::UiSaveCtrlS)))
            d.save(win);
        if (!e.IsReadOnly()) {
            if (button("undoEdit", right - 179, 100, 32, "\uE7A7", "", false, tr(TextKey::Undo)) && e.CanUndo()) {
                e.Undo(); d.dirty = true;
            }
            if (button("redoEdit", right - 215, 100, 32, "\uE7A6", "", false, tr(TextKey::Redo)) && e.CanRedo()) {
                e.Redo(); d.dirty = true;
            }
            if (button("saveAsEdit", right - 251, 100, 32, "\uE792", "", false, tr(TextKey::IdeSaveAs)))
                d.saveAs(win);
            if (button("replaceEdit", right - 287, 100, 32, "\uE8AB", "", false, tr(TextKey::IdeReplace))) {
                replacing = !findOpen || !replacing;
                findOpen = findFocus = true;
            }
        }
        if ((d.path.extension() == ".md" || d.path.extension() == ".markdown") &&
            button("previewEdit", right - 323, 100, 32, "\uE7B3", "", false, tr(TextKey::UiPreview))) {
            for (int i=0; i<int(docs.size()); ++i)
                if (docs[i]->markdownPreview && docs[i]->path == d.path) {active=i; return;}
            auto tab = make_unique<Document>(d.path, string{});
            tab->markdownPreview = true;
            tab->original = d.contents();
            tab->editor.SetReadOnly(true);
            docs.push_back(move(tab));
            active = int(docs.size()) - 1;
            return;
        }
        if (button("searchCode", right - 143, 100, 32, "\uE721", "", false, uiText(UiKey::UiFindCtrlF))) {
            replacing = false;
            findOpen = !findOpen;
            findFocus = findOpen;
        }
        if (findOpen) {
            ui::SetCursorScreenPos({left + 14, 139});
            if (e.IsReadOnly()) replacing = false;
            ui::SetNextItemWidth(replacing ? (w - 148) / 2 : w - 100);
            if (findFocus) {
                ui::SetKeyboardFocusHere();
                findFocus = false;
            }
            if (ui::InputTextWithHint("##findCode", uiText(UiKey::UiFindInFile), &filter,
                                      ImGuiInputTextFlags_EnterReturnsTrue) ||
                button("next", right - 78, 137, 32, "\uE74B", "", false, uiText(UiKey::UiNextMatch)))
                findNext(e);
            if (replacing) {
                ui::SetCursorScreenPos({left + 20 + (w - 148) / 2, 139});
                ui::SetNextItemWidth((w - 148) / 2);
                ui::InputTextWithHint("##replace", tr(TextKey::IdeReplace), &replacement);
                if (button("replaceNext", right - 114, 137, 32, "\uE8AB", "", false, tr(TextKey::IdeReplace)) && !filter.empty()) {
                    if (e.GetSelectedText() == filter) {
                        if (replacement.empty()) e.Delete();
                        else e.ReplaceSelection(replacement.c_str());
                        d.dirty = true;
                    }
                    findNext(e);
                }
            }
            if (button("closeFind", right - 42, 137, 32, "\uE711"))
                findOpen = false;
        }
        if (button("syntaxMenu", right - 359, 100, 32, "\uE943", "", false, e.GetLanguageDefinition().mName.c_str()))
            ui::OpenPopup("syntaxChoices");
        if (const MenuStyle menu(menuFont); ui::BeginPopup("syntaxChoices")) {
            for (int id=-1; id<=(syntax_pack::module()?19:0); ++id) {
                const char *name = id<0 ? "Auto" : syntax_pack::get(id).mName.c_str();
                if (ui::MenuItem(name, nullptr, d.languageId==id)) {
                    d.languageId=id;
                    d.applySyntax();
                }
            }
            ui::EndPopup();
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
        e.SetColorizerEnable(syntax && !noHl && e.GetLanguageDefinition().mName != "Text");
        e.SetPalette(palette);
        const ImVec2 ePos{left + 8.f, findOpen ? 180.f : 141.f};
        const ImVec2 eSize{w - 15.f, max(40.f, bodyH - (findOpen ? 215.f : 176.f))};
        ui::SetCursorScreenPos(ePos);
        ui::PushFont(editorFonts[fontSize - 14]);
        e.Render(("##editor" + utf(d.path)).c_str(), eSize, false);
        ui::PopFont();
        // IDE-01: right-click menu over the editor surface. Mirrors the
        // composer menu (UI-02): same actions, same shortcut labels the
        // editor's keyboard handler already implements. The editor ignores
        // the right button, so caret and selection survive the open.
        // Read-only tabs only offer Copy and Select All; Paste, Cut, Undo
        // and Redo are disabled there.
        const ImVec2 mpos = ui::GetMousePos();
        if (ui::IsMouseReleased(1) && mpos.x >= ePos.x && mpos.x <= ePos.x + eSize.x &&
            mpos.y >= ePos.y && mpos.y <= ePos.y + eSize.y)
            ui::OpenPopup("editorCtx");
        if (const MenuStyle menu(menuFont); ui::BeginPopup("editorCtx")) {
            if (ui::MenuItem(uiText(UiKey::UiOpenDiffTab), nullptr, false, !d.archived && !diffJob.valid()) &&
                openDiffTab(root, d.path, local::Task::Diff)) {
                ui::EndPopup();
                return;
            }
            if (ui::MenuItem(tr(TextKey::IdeSnippet), nullptr, false, e.HasSelection())) {
                auto selected=e.GetSelectedText();
                if (selected.size()>48000) MessageBoxW(win,fromUtf(tr(TextKey::SnippetLimit)).c_str(),L"Helix",MB_ICONWARNING);
                else {
                    sideChat=true;
                    chats[chat].draft+="\n~~~"+shortName(d.path)+"\n"+selected+"\n~~~\n";
                    focus=true;
                }
            }
            const bool ro = e.IsReadOnly();
            const char* clip = ui::GetClipboardText();
            const bool canPaste = !ro && clip != NULL && clip[0] != 0;
            if (ui::MenuItem(tr(TextKey::Undo), "Ctrl+Z", false, e.CanUndo())) {
                e.Undo();
                ui::CloseCurrentPopup();
            }
            if (ui::MenuItem(tr(TextKey::Redo), "Ctrl+Y", false, e.CanRedo())) {
                e.Redo();
                ui::CloseCurrentPopup();
            }
            ui::Separator();
            if (ui::MenuItem(tr(TextKey::Cut), "Ctrl+X", false, !ro && e.HasSelection())) {
                e.Cut();
                ui::CloseCurrentPopup();
            }
            if (ui::MenuItem(tr(TextKey::Copy), "Ctrl+C", false, true)) {
                e.Copy();
                ui::CloseCurrentPopup();
            }
            if (ui::MenuItem(tr(TextKey::Paste), "Ctrl+V", false, canPaste)) {
                e.Paste();
                ui::CloseCurrentPopup();
            }
            ui::Separator();
            if (ui::MenuItem(tr(TextKey::SelectAll), "Ctrl+A", false, true)) {
                e.SelectAll();
                ui::CloseCurrentPopup();
            }
            ui::EndPopup();
        }
        if (!d.archived && e.IsTextChanged())
            d.dirty = true;
        if (!loading.empty())
            loadingBanner(right);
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
            text(cx + 10, hy + 6, uiText(UiKey::UiDECODE), muted, caption);
            const double curDec = t.live_decode_tps > 0.0 ? t.live_decode_tps : lm.tokens_per_sec.value_or(0.0);
            char valBuf[48];
            if (curDec > 0.0) std::snprintf(valBuf, sizeof(valBuf), "%.1f tok/s", curDec);
            else std::snprintf(valBuf, sizeof(valBuf), "-");
            text(cx + 10, hy + 23, valBuf, t.is_decoding ? accent : ink, bold);
            if (t.drafts_offered > 0) {
                char subBuf[64];
                const int accPct = int(100.0 * double(t.drafts_accepted) / double(t.drafts_offered));
                if (t.avg_draft_len > 0) std::snprintf(subBuf, sizeof(subBuf), "acc %d%%  dl %.1f", accPct, t.avg_draft_len);
                else std::snprintf(subBuf, sizeof(subBuf), "acc %d%%", accPct);
                text(cx + colW - width(caption, subBuf) - 10, hy + 6, subBuf, muted, caption);
            }
            drawSparkline(dl, cx + 10, hy + 46, colW - 20, heroH - 54, decH, accent, decFill, line);
        }

        // --- Hero Card 2: Prefill ---
        {
            const float cx = pad + colW + cardGap;
            rect(cx, hy, colW, heroH, card, 8);
            rect(cx, hy, colW, heroH, line, 8, true);
            text(cx + 10, hy + 6, uiText(UiKey::UiPREFILL), muted, caption);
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
            text(cx + 10, hy + 6, t.map_is_experts ? uiText(UiKey::UiEXPERTS) : uiText(UiKey::UiWEIGHTS), muted, caption);
            const string totalStr = t.loaded ? fmtBytesGib(t.map_total_bytes) : uiText(UiKey::UiNotLoaded);
            text(cx + 10, hy + 23, totalStr, ink, bold, colW - 140);
            if (t.expert_count > 0) {
                // Capacity, not a per-expert residency map.
                const float fill = clamp(float(t.expert_slots) / float(t.expert_count), 0.f, 1.f);
                const string cache = string(uiText(UiKey::UiEXPERTS)) + "  " + to_string(t.expert_slots) +
                    " / " + to_string(t.expert_count) + "   ·   VRAM cache " + to_string(t.expert_cache_mib) + " MiB";
                text(cx + 10, hy + 47, cache, muted, caption, colW - 20);
                rect(cx + 10, hy + heroH - 17, colW - 20, 7, hover, 3);
                if (fill > 0) rect(cx + 10, hy + heroH - 17, (colW - 20) * fill, 7, vramCol, 3);
            } else {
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
                drawLeg(uiText(UiKey::UiFile), fileCol);
                drawLeg("RAM", ramCol);
                drawLeg("VRAM", vramCol);
                drawWeightMap(dl, cx + 10, hy + 46, colW - 20, heroH - 54,
                              t.map_homes, vramCol, peerCol, ramCol, fileCol, hover);
            }
        }

        // --- Detail Tabs Bar ---
        const float tabY = hy + heroH + 6.f;
        const char *tabNames[] = {uiText(UiKey::UiStats), uiText(UiKey::UiHardware), uiText(UiKey::UiRequests), uiText(UiKey::UiLogs)};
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
            ui::Text(uiText(UiKey::UiContextSSD), fmtTokK(usedCtx).c_str(), fmtTokK(nCtx).c_str(), ctxPct);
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
            ui::TextDisabled(uiText(UiKey::UiPromptLldTokCachedLld),
                             (long long)lm.prompt_tokens, (long long)lm.reused_prompt_tokens, hitPct,
                             (long long)lm.generated_tokens, (long long)lm.reasoning_tokens, (long long)lm.visible_tokens,
                             lm.ttft_first_visible_ms.value_or(lm.ttft_first_generated_ms.value_or(0.0)),
                             lm.total_ms.value_or(0.0));
            if (t.drafts_offered > 0) {
                const double acc = 100.0 * double(t.drafts_accepted) / double(t.drafts_offered);
                if (t.avg_draft_len <= 0)
                    ui::TextDisabled("Spec: %.1f%% (%lld / %lld)  |  max %d", acc,
                                     (long long)t.drafts_accepted, (long long)t.drafts_offered, t.spec_window);
                else ui::TextDisabled(uiText(UiKey::UiSpeculativeDrafter1fAcceptedLld),
                                 acc, (long long)t.drafts_accepted, (long long)t.drafts_offered, t.avg_draft_len, t.spec_window);
            } else {
                ui::TextDisabled(uiText(UiKey::UiSpeculativeDrafterWindowCapD), t.spec_window);
            }
        } else if (monitorTab == 1) {
            // Hardware: GPU, VRAM bar, KV pool
            if (t.loaded) ui::Text(uiText(UiKey::UiModelInputS), llm.vision ? uiText(UiKey::UiTextAndImages) : uiText(UiKey::UiTextOnly));
            ui::Text("GPU: %s", t.gpu_name.empty() ? (t.loaded ? "N/A" : uiText(UiKey::UiNotLoadedIdle)) : t.gpu_name.c_str());
            if (t.loaded) {
                auto reading = [](optional<unsigned> n, const char* unit) {
                    return n ? to_string(*n) + unit : string("N/A");
                };
                auto watts = t.power_mw ? to_string((*t.power_mw + 500) / 1000) + " W" : "N/A";
                ui::Text(uiText(UiKey::UiPowerSTemperatureSGPU), watts.c_str(),
                         reading(t.temperature_c, " C").c_str(), reading(t.utilization_pct, "%").c_str(),
                         reading(t.sm_mhz, " MHz").c_str());
            }
            if (t.vram_total_mib > 0) {
                const float frac = clamp(float(t.vram_used_mib) / float(t.vram_total_mib), 0.f, 1.f);
                if (t.kv_vram_mib < 0)
                    ui::Text("VRAM: %lld / %lld MiB  |  KV: %s", (long long)t.vram_used_mib,
                             (long long)t.vram_total_mib, t.kv_format.c_str());
                else ui::Text(uiText(UiKey::UiVRAMLldLldMiBUsed),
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
                ui::TextDisabled(uiText(UiKey::UiKVPoolS), t.kv_pool_line.c_str());
        } else if (monitorTab == 2) {
            // Requests table
            if (reqs.empty()) {
                ui::TextDisabled(uiText(UiKey::UiNoCompletedRequestsYetIn));
            } else if (ui::BeginTable("monReqs", 7, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp)) {
                ui::TableSetupColumn(uiText(UiKey::UiTime), ImGuiTableColumnFlags_WidthFixed, 68.f);
                ui::TableSetupColumn(uiText(UiKey::UiMode), ImGuiTableColumnFlags_WidthFixed, 76.f);
                ui::TableSetupColumn(uiText(UiKey::UiPrompt));
                ui::TableSetupColumn(uiText(UiKey::UiCacheHit));
                ui::TableSetupColumn(uiText(UiKey::UiOutput));
                ui::TableSetupColumn(uiText(UiKey::UiSpeed));
                ui::TableSetupColumn(uiText(UiKey::UiTTFTTotal));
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
                ui::TextDisabled(uiText(UiKey::UiNoEngineEventsLoggedYet));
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
        i18n::displayLanguage = uiLanguage;
        auto &io = ui::GetIO();
        W = io.DisplaySize.x;
        H = io.DisplaySize.y;
        pollTranslationRelease();
        if (chats[chat].draftTranslationRequest != draftRequest || (ide && !sideChat))
            sendAfterDraftTranslation = false;
        if (W < 100 || H < 100)
            return;
        pollTools();
        pollLoads();
        if (showMonitor)
            llm.pollTelemetry();
        if (llm.busy && llm.poll(chats[chat])) {
            if (llm.filesChanged.exchange(false))
                reloadCleanDocs();
            if (showMonitor)
                llm.pollTelemetry(true);
            persist();
            sidebarStale = true; // WS-02: the finished chat re-indexes the sidebar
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
        left = sidebar ? clamp(W * .197f, uiLanguage == i18n::Language::Hungarian ? 255.f : 241.f, 286.f) : 0;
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
             llm.busy     ? (llm.loaded ? uiText(UiKey::UiGeneratingLabel) : uiText(UiKey::UiLoadingModelLabel))
             : llm.loaded ? uiText(UiKey::UiModelReady)
                          : uiText(UiKey::UiModelIdle),
             muted, caption);
        text(173, H - 24,
             (agentMode ? uiText(UiKey::UiAgentLabel) + profile + ")" : string(uiText(UiKey::UiChatOnly))) + "   /   " + provider().name + " " + to_string(model().context / 1024) + "k",
             muted, caption);
        string stats = "Vulkan";
        if (showMetrics && !llm.busy && llm.metrics.prompt_tokens) {
            auto &m = llm.metrics;
            stats = to_string(m.prompt_tokens) + uiText(UiKey::UiTokens) +
                    to_string(100 * m.reused_prompt_tokens / m.prompt_tokens) + uiText(UiKey::UiCached);
            if (m.tokens_per_sec)
                stats += "     " + to_string(int(*m.tokens_per_sec)) + " tok/s";
            if (m.ttft_first_visible_ms)
                stats += "     " + to_string(int(*m.ttft_first_visible_ms)) + " ms TTFT";
            if (m.vram_used_mib)
                stats += "     " + to_string(*m.vram_used_mib) + " MiB";
        }
        if (ide && !docs.empty() && !docs[active]->diff) {
            auto cursor = docs[active]->editor.GetCursorPosition();
            stats = uiText(UiKey::UiLn) + to_string(cursor.mLine + 1) + uiText(UiKey::UiCol) + to_string(cursor.mColumn + 1) +
                    "     UTF-8     " + stats;
        }
        text(W - width(caption, stats) - 44, H - 24, stats, muted, caption);
        if (hit("toggleMonitor", W - 34, H - 27, 26, 24,
                showMonitor ? uiText(UiKey::UiHideBasaltMonitor) : uiText(UiKey::UiShowBasaltMonitor))) {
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
