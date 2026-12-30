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

void View::settingsPanel() {
    constexpr const char *popup = "Settings###preferences";
    if (settingsRequested) {
        settingsRequested = false;
        draftSettings = *this;
        refreshOverlay = true;
        ui::OpenPopup(popup);
    }
    if (!ui::IsPopupOpen(popup))
        return;
    constexpr const char *pages[] = {"Agent Window", "IDE", "Backends", "General"};
    constexpr const char *glyphs[] = {"\uE8BD", "\uE943", "\uE968", "\uE713"};
    auto &p = draftSettings;
    ui::SetNextWindowSize({728, min(536.f, H - 24)});
    ui::SetNextWindowPos({W / 2, H / 2}, ImGuiCond_Appearing, {.5f, .5f});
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
        for (int i = 0; i < 4; i++) {
            if (button("page" + to_string(i), x + 12, y + 65 + i * 41.f, 176, glyphs[i], pages[i],
                       settingsPage == Page(i)))
                settingsPage = Page(i);
        }
        text(x + 24, y + h - 45, provider().name, muted, caption, 146);
        text(x + 227, y + 24, pages[int(settingsPage)], ink, bold);
        bool closePanel = button("dismiss", x + 680, y + 14, 32, "\uE711", "", false, "Close   Esc");
        rect(x + 201, y + 62, 527, 1, line);
        ui::SetCursorPos({227, 80});
        ui::BeginChild(pages[int(settingsPage)], {477, h - 157}, ImGuiChildFlags_None);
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
            if (llm.loaded && ui::Button("Unload model now") && confirmUnload())
                llm.unload();
            break;
        case Page::General:
            ui::Checkbox("Dark theme", &p.dark);
            ui::Checkbox("Show workspace sidebar", &p.sidebar);
            ui::Checkbox("Show performance metrics", &p.showMetrics);
            ui::Spacing();
            overlayMenu();
            refreshOverlay = false;
            break;
        }
        ui::EndDisabled();
        ui::EndChild();
        rect(x + 201, y + h - 64, 527, 1, line);
        const bool reload = p.providerIndex != providerIndex || p.model() != model();
        if (llm.busy)
            text(x + 225, y + h - 40, "Wait for the current request.", muted, caption);
        else if (reload)
            text(x + 225, y + h - 40, "Loads on the next request.", muted, caption);
        else if (profile != p.profile)
            text(x + 225, y + h - 40, "Resets the agent session.", muted, caption);
        ui::SetCursorPos({493, h - 49});
        closePanel |= ui::Button("Cancel", {94, 34});
        ui::SameLine();
        ui::PushStyleColor(ImGuiCol_Button, rgb(0x7051d9));
        ui::PushStyleColor(ImGuiCol_ButtonHovered, rgb(0x6243c8));
        ui::PushStyleColor(ImGuiCol_ButtonActive, rgb(0x5438be));
        ui::PushStyleColor(ImGuiCol_Text, IM_COL32_WHITE);
        ui::BeginDisabled(llm.busy);
        if (ui::Button("Save changes", {112, 34}) && (!reload || confirmUnload())) {
            if (saveSettings(p)) {
                if (reload)
                    llm.unload();
                if (profile != p.profile)
                    llm.setProfile(p.profile);
                static_cast<Preferences &>(*this) = p;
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
