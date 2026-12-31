#include <windows.h>
#include "view.hpp"

namespace {
void field(const char *label) {
    ui::PushID(label);
    ui::AlignTextToFramePadding();
    ui::TextUnformatted(label);
    ui::SameLine(200);
    ui::SetNextItemWidth(-1);
}
void slider(const char *label, int &value, int lo, int hi, const char *format = "%d") {
    field(label);
    ui::SetNextItemWidth(170);
    ui::SliderInt("##value", &value, lo, hi, "", ImGuiSliderFlags_AlwaysClamp);
    ui::SameLine();
    ui::Text(format, value);
    ui::PopID();
}
void choice(const char *label, string &value, const vector<string> &items) {
    field(label);
    if (ui::BeginCombo("##value", value.c_str())) {
        for (auto &item : items)
            if (ui::Selectable(item.c_str(), value == item))
                value = item;
        ui::EndCombo();
    }
    ui::PopID();
}
void agentPage(Preferences &p) {
    ui::Checkbox("Agent mode (tools)", &p.agentMode);
    ui::SameLine(200);
    ui::Checkbox("Thinking", &p.thinking);
    ui::BeginDisabled(!p.agentMode);
    choice("Project profile", p.profile, {"HELIX-Engine", "CoD1-GSC", "General"});
    slider("Steps per turn", p.steps, 1, 32);
    slider("Time per turn", p.timeout, 30, 600, "%d s");
    slider("Tokens per agent step", p.agentTokens, 256, 8192);
    ui::EndDisabled();
    ui::Spacing();
    ui::SeparatorText("Generation");
    slider("Chat response limit", p.chatTokens, 256, 8192, "%d tokens");
    field("Temperature");
    ui::SetNextItemWidth(170);
    ui::SliderFloat("##value", &p.temperature, 0.f, 1.5f, "", ImGuiSliderFlags_AlwaysClamp);
    ui::SameLine();
    ui::Text("%.2f", p.temperature);
    ui::PopID();
    ui::TextDisabled("Lower values make responses more predictable.");
}
void idePage(Preferences &p, ImFont *font) {
    slider("Editor font size", p.fontSize, 14, 24, "%d px");
    slider("Tab width", p.tabSize, 1, 8, "%d spaces");
    field("Git engine");
    int engine = p.externalGit ? 1 : 0;
    if (ui::Combo("##gitEngine", &engine, "Internal (libgit2)\0External (git.exe)\0"))
        p.externalGit = engine == 1;
    ui::PopID();
    if (p.externalGit)
        ui::TextWrapped("%s", local::gitExe().empty() ? "Git for Windows not found" : utf(local::gitExe()).c_str());
    ui::TextDisabled("7-Zip: %s", local::sevenZip().empty() ? "Not installed" : "Available");
    ui::Checkbox("Syntax highlighting", &p.syntax);
    ui::Checkbox("Show whitespace", &p.whitespace);
    ui::Checkbox("Show Agent panel in the IDE", &p.sideChat);
    ui::Spacing();
    ui::SeparatorText("Preview");
    ui::PushFont(font);
    ui::TextUnformatted("void update() {");
    ui::TextUnformatted((string(p.tabSize, p.whitespace ? '.' : ' ') + "render();").c_str());
    ui::TextUnformatted("}");
    ui::PopFont();
}
void backendPage(Preferences &p, HWND owner) {
    const auto &list = ui_backend::providers();
    field("Active backend");
    if (ui::BeginCombo("##provider", p.provider().name.c_str())) {
        for (size_t i = 0; i < list.size(); ++i)
            if (ui::Selectable(list[i].name.c_str(), i == p.providerIndex))
                p.providerIndex = i;
        ui::EndCombo();
    }
    ui::PopID();
    field("Context window");
    auto &config = p.model();
    if (ui::BeginCombo("##context", (to_string(config.context / 1024) + "k tokens").c_str())) {
        for (int size : {8192, 16384, 32768, 65536})
            if (ui::Selectable((to_string(size / 1024) + "k tokens").c_str(), config.context == size))
                config.context = size;
        ui::EndCombo();
    }
    ui::PopID();
    const auto &provider = p.provider();
    ui::TextDisabled("%s", provider.modelHint.c_str());
    if (provider.fileFilter) {
        const auto path = fromUtf(config.model);
        ui::AlignTextToFramePadding();
        ui::PushTextWrapPos(340);
        ui::TextUnformatted(shortName(path).c_str());
        ui::PopTextWrapPos();
        if (ui::IsItemHovered())
            ui::SetTooltip("%s", config.model.c_str());
        ui::SameLine(350);
        if (ui::Button("Browse...", {-1, 28})) {
            auto selectedFile = pick(owner, provider.fileFilter);
            if (!selectedFile.empty())
                config.model = utf(selectedFile);
        }
    } else {
        ui::SetNextItemWidth(-1);
        ui::InputText("##model", &config.model);
    }
    if (!provider.options.empty())
        ui::SeparatorText(provider.name.c_str());
    for (const auto &option : provider.options)
        choice(option.label.c_str(), config.values.at(option.key), option.choices);
}
} // namespace

void View::skillPage() {
    if (!catalog) {
        catalog.emplace(root);
        ui::SetKeyboardFocusHere();
    }
    ui::SetNextItemWidth(-128);
    ui::InputTextWithHint("##skillFilter", "Search skills by name or description", &skillQuery);
    ui::SameLine();
    if (ui::Button("Refresh", {-1, 28}))
        catalog.emplace(root);
    ui::TextDisabled("%zu available    /    %zu selected for this message", catalog->list().size(), skillNames.size());
    ui::TextUnformatted("Select one or more skills, or type $name before the prompt.");
    if (ui::BeginChild("skillResults", {0, -37})) {
        const auto query = fromUtf(skillQuery);
        int matches = 0;
        for (auto &entry : catalog->list()) {
            if (!skillQuery.empty() && !StrStrIW(fromUtf(entry.name + " " + entry.description).c_str(), query.c_str()))
                continue;
            ++matches;
            auto it = find(skillNames.begin(), skillNames.end(), entry.name);
            bool checked = it != skillNames.end();
            ui::PushID(entry.name.c_str());
            const auto org = ui::GetCursorScreenPos();
            const float available = ui::GetContentRegionAvail().x;
            bool click = ui::Selectable("##row", checked, ImGuiSelectableFlags_DontClosePopups, {0, 46});
            if (click) {
                if (checked) skillNames.erase(it);
                else skillNames.push_back(entry.name);
            }
            if (ui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
                ui::BeginTooltip();
                ui::PushTextWrapPos(450);
                ui::TextUnformatted(entry.description.c_str());
                ui::TextDisabled("%s", utf(entry.file).c_str());
                ui::PopTextWrapPos();
                ui::EndTooltip();
            }
            auto previous = dl;
            dl = ui::GetWindowDrawList();
            text(org.x+6, org.y+6, checked ? "\uE73E" : "\uE739", checked ? accent : muted, icon);
            text(org.x+33, org.y+2, entry.name, checked ? accent : ink, bold, available-126);
            text(org.x+available-89, org.y+3, entry.source, muted, caption);
            text(org.x+33, org.y+24, entry.description, muted, caption, available-42);
            dl = previous;
            ui::PopID();
        }
        if (!matches)
            ui::TextWrapped("No matches. Add a SKILL.md under .helix/skills/<name>/ and refresh.");
    }
    ui::EndChild();
    if (ui::SmallButton("Clear selection")) skillNames.clear();
    ui::SameLine();
    ui::TextDisabled("Instructions only. Tool permissions still apply.");
}

void View::settingsPanel() {
    constexpr const char *popup = "Settings###preferences";
    if (settingsRequested) {
        settingsRequested = false;
        draftSettings = *this;
        catalog.reset();
        skillQuery.clear();
        skillTask = chats[chat].draft;
        originalSkills = skillNames = Skills::take_prefix(skillTask);
        refreshOverlay = true;
        ui::OpenPopup(popup);
    }
    if (!ui::IsPopupOpen(popup))
        return;
    constexpr const char *pages[] = {"Agent Window", "IDE", "Backends", "Skills", "Guardrails", "General"};
    constexpr const char *glyphs[] = {"\uE8BD", "\uE943", "\uE968", "\uE82D", "\uEA18", "\uE713"};
    auto &p = draftSettings;
    const float w = clamp(W * .58f, 728.f, 1040.f);
    ui::SetNextWindowSize({w, min(H - 24, clamp(H * .71f, 536.f, 820.f))});
    ui::SetNextWindowPos({W / 2, H / 2}, ImGuiCond_Always, {.5f, .5f});
    ui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ui::PushStyleVar(ImGuiStyleVar_WindowRounding, 14.f);
    ui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {9, 9});
    ui::PushStyleColor(ImGuiCol_Header, tint);
    ui::PushStyleColor(ImGuiCol_SliderGrab, accent);
    ui::PushStyleColor(ImGuiCol_SliderGrabActive, accent);
    ui::PushStyleColor(ImGuiCol_FrameBgHovered, hover);
    ui::PushStyleColor(ImGuiCol_FrameBgActive, tint);
    if (ui::BeginPopupModal(popup, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove)) {
        auto saved = dl;
        dl = ui::GetWindowDrawList();
        const auto pos = ui::GetWindowPos();
        float x = pos.x, y = pos.y, h = ui::GetWindowHeight();
        dl->AddRectFilled(pos, {x + 201, y + h}, panel, 14, ImDrawFlags_RoundCornersLeft);
        rect(x + 200, y, 1, h, line);
        text(x + 24, y + 24, "Settings", ink, bold);
        for (int i = 0; i < IM_ARRAYSIZE(pages); i++) {
            if (button("page" + to_string(i), x + 12, y + 65 + i * 41.f, 176, glyphs[i], pages[i],
                       settingsPage == Page(i)))
                settingsPage = Page(i);
        }
        text(x + 24, y + h - 45, provider().name, muted, caption, 146);
        text(x + 227, y + 24, pages[int(settingsPage)], ink, bold);
        bool closePanel = button("dismiss", x + w - 48, y + 14, 32, "\uE711", "", false, "Close   Esc");
        rect(x + 201, y + 62, w - 201, 1, line);
        ui::SetCursorPos({227, 80});
        ui::BeginChild(pages[int(settingsPage)], {w - 251, h - 157}, ImGuiChildFlags_None);
        ui::BeginDisabled(llm.busy);
        switch (settingsPage) {
        case Page::Agent:
            agentPage(p);
            break;
        case Page::Editor:
            idePage(p, editorFonts[p.fontSize - 14]);
            break;
        case Page::Backend:
            backendPage(p, win);
            if (p.provider().id == "basalt") {
                ui::SeparatorText("Basalt media runtime");
                ui::TextWrapped("%s", local::mediaStatus().c_str());
                ui::TextDisabled("Library check only. Chat input is text-only.");
            }
            if (llm.loaded && ui::Button("Unload model now") && confirmUnload())
                llm.unload();
            break;
        case Page::Skills:
            skillPage();
            break;
        case Page::Guardrails:
            ui::Checkbox("Prefer Windows PowerShell", &p.powershell);
            ui::TextWrapped("Test a script in the sandbox at session start. Use cmd.exe if blocked.");
            ui::Separator();
            ui::TextUnformatted("Workspace");
            ui::TextWrapped("%s", utf(root).c_str());
            ui::TextColored(guardrails::writable(root, root) ? ui::ColorConvertU32ToFloat4(accent)
                                                            : ui::ColorConvertU32ToFloat4(muted),
                            "%s", guardrails::writable(root, root) ? "Read and write" : "Read-only");
            ui::Separator();
            ui::TextUnformatted("Read-only locations");
            ui::TextWrapped("Windows, Program Files, Program Files (x86), Users and AppData. "
                            "Opening a protected folder as a workspace keeps it read-only.");
            ui::Spacing();
            ui::TextUnformatted("Temporary storage and sandbox");
            ui::TextWrapped("%s", utf(guardrails::temp()).c_str());
            ui::TextWrapped("%s", utf(guardrails::sandbox()).c_str());
            ui::Separator();
            ui::TextWrapped("The agent can inspect the workspace and temporary files. "
                            "Shell and CMake actions require approval every time. They run in a disposable AppContainer copy without network capabilities. Skills cannot grant permission.");
            break;
        case Page::General:
            ui::Checkbox("Dark theme", &p.dark);
            ui::Checkbox("Show workspace sidebar", &p.sidebar);
            ui::Checkbox("Show performance metrics", &p.showMetrics);
            ui::Checkbox("Show Basalt monitor panel", &p.showMonitor);
            ui::Spacing();
            overlayMenu();
            refreshOverlay = false;
            break;
        }
        ui::EndDisabled();
        ui::EndChild();
        rect(x + 201, y + h - 64, w - 201, 1, line);
        const bool reload = p.providerIndex != providerIndex || p.model() != model();
        if (llm.busy)
            text(x + 225, y + h - 40, "Wait for the current request.", muted, caption);
        else if (reload)
            text(x + 225, y + h - 40, "Loads on the next request.", muted, caption);
        else if (profile != p.profile)
            text(x + 225, y + h - 40, "Resets the agent session.", muted, caption);
        ui::SetCursorPos({w - 235, h - 49});
        closePanel |= ui::Button("Cancel", {94, 34});
        ui::SameLine();
        ui::PushStyleColor(ImGuiCol_Button, rgb(0x7051d9));
        ui::PushStyleColor(ImGuiCol_ButtonHovered, rgb(0x6243c8));
        ui::PushStyleColor(ImGuiCol_ButtonActive, rgb(0x5438be));
        ui::PushStyleColor(ImGuiCol_Text, IM_COL32_WHITE);
        ui::BeginDisabled(llm.busy);
        const bool skillsChanged = originalSkills != skillNames;
        if (ui::Button(skillsChanged ? "Apply" : "Save changes", {112, 34}) && (!reload || confirmUnload())) {
            if (saveSettings(p)) {
                if (reload)
                    llm.unload();
                if (profile != p.profile)
                    llm.setProfile(p.profile);
                static_cast<Preferences &>(*this) = p;
                if (skillsChanged) {
                    string prefix;
                    for (auto &name : skillNames) prefix += "$" + name + " ";
                    chats[chat].draft = prefix + skillTask;
                    if (ide) sideChat = true;
                    focus = true;
                }
                closePanel = true;
            } else
                MessageBoxW(win, L"Could not save settings. Check the local settings folder.", L"Helix",
                            MB_ICONERROR);
        }
        ui::EndDisabled();
        ui::PopStyleColor(4);
        if (closePanel || llm.hasApprovalPending() || ui::IsKeyPressed(ImGuiKey_Escape))
            ui::CloseCurrentPopup();
        ui::EndPopup();
        dl = saved;
    }
    ui::PopStyleColor(5);
    ui::PopStyleVar(3);
}
bool View::confirmUnload() {
    return !llm.hasUndo() ||
           MessageBoxW(win,
                       L"Unloading this model clears the current session and its undo history. Continue?",
                       L"Helix", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES;
}
