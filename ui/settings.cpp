#include <windows.h>
#include "view.hpp"
#include <helix/connectors.hpp>
#include "helix_build.h"
#include "credits.hpp"

namespace {
void field(const char *label) {
    ui::PushID(label);
    ui::AlignTextToFramePadding();
    ui::TextUnformatted(label);
    ui::SameLine(max(200.f, ui::CalcTextSize(label).x + 14.f));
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
    if (ui::BeginCombo("##value", i18n::message(value.c_str()))) {
        for (auto &item : items)
            if (ui::Selectable(i18n::message(item.c_str()), value == item))
                value = item;
        ui::EndCombo();
    }
    ui::PopID();
}
void profileEditor(Preferences &p) {
    field(uiText(UiKey::UiProjectProfile));
    if (ui::BeginCombo("##value", p.profileLabel(p.profile).c_str())) {
        for (const char *b : {"HELIX-Engine", "CoD1-GSC", "General"})
            if (ui::Selectable(b, p.profile == b))
                p.profile = b;
        for (const auto &c : p.customProfiles) {
            ui::PushID(c.id.c_str());
            if (ui::Selectable(c.name.c_str(), p.profile == c.id))
                p.profile = c.id;
            ui::PopID();
        }
        ui::EndCombo();
    }
    ui::PopID();
    auto uniqueName = [&](const string &base) {
        string name = base;
        for (int n = 2;; ++n) {
            CustomProfile probe{"", name, "x", {}};
            if (p.validateProfile(probe).empty())
                return name;
            name = base + " " + to_string(n);
        }
    };
    auto nextId = [&]() {
        int top = 0;
        for (const auto &c : p.customProfiles)
            top = max(top, atoi(c.id.c_str() + 7));
        return "custom:" + to_string(top + 1);
    };
    auto *cur = const_cast<CustomProfile *>(p.custom(p.profile));
    if (ui::Button(uiText(UiKey::UiNewProfile))) {
        p.customProfiles.push_back({nextId(), uniqueName(uiText(UiKey::UiNewProfile)),
                                    helix::get_builtin_profile("General").system_prompt, profileActions()});
        p.profile = p.customProfiles.back().id;
        return;
    }
    ui::SameLine();
    if (ui::Button(uiText(UiKey::UiClone))) {
        auto src = p.resolveProfile(p.profile);
        p.customProfiles.push_back({nextId(), uniqueName(p.profileLabel(p.profile) + uiText(UiKey::CloneSuffix)),
                                    src.system_prompt, src.allowed_helix_actions});
        p.profile = p.customProfiles.back().id;
        return;
    }
    if (cur) {
        ui::SameLine();
        if (ui::Button(uiText(UiKey::UiDelete))) {
            const string gone = cur->id;
            std::erase_if(p.customProfiles, [&](const CustomProfile &c) { return c.id == gone; });
            p.profile = "HELIX-Engine";
            return;
        }
    }
    if (!cur) {
        ui::TextDisabled(uiText(UiKey::UiBuiltInProfileReadOnly));
        return;
    }
    ui::PushID(cur->id.c_str());
    ui::SetNextItemWidth(-1);
    ui::InputTextWithHint("##pname", uiText(UiKey::UiProfileName), &cur->name);
    ui::InputTextMultiline("##pins", &cur->instructions, {-1, 110});
    ui::TextUnformatted(uiText(UiKey::UiAllowedBuildTargetsNeedApproval));
    for (const auto &a : profileActions()) {
        bool on = std::find(cur->actions.begin(), cur->actions.end(), a) != cur->actions.end();
        if (ui::Checkbox(a.c_str(), &on)) {
            if (on)
                cur->actions.push_back(a);
            else
                std::erase(cur->actions, a);
        }
        ui::SameLine();
    }
    ui::NewLine();
    ui::PopID();
    const string err = p.validateProfile(*cur);
    if (!err.empty())
        ui::TextColored({0.9f, 0.35f, 0.35f, 1.f}, "%s", i18n::diagnostic(err).c_str());
    ui::TextDisabled(uiText(UiKey::UiProfilesCannotAddPermissionsBeyond));
}
void agentPage(Preferences &p) {
    ui::Checkbox(uiText(UiKey::UiAgentModeTools), &p.agentMode);
    ui::SameLine(max(200.f, ui::GetItemRectSize().x + 16.f));
    ui::Checkbox(uiText(UiKey::UiThinking), &p.thinking);
    ui::BeginDisabled(!p.agentMode);
    profileEditor(p);
    const bool hu = p.uiLanguage == helix::i18n::Language::Hungarian;
    ui::Spacing();
    ui::SeparatorText(hu ? "Segédagentek" : "Subagents");
#ifdef HELIX_CPU_RANKER
    ui::Checkbox(hu ? "Kódkeresési találatok rangsorolása CPU-n" : "Rank code search results on CPU", &p.cpuRanker);
    if (p.cpuRanker && p.provider().id == "strata")
        ui::TextWrapped("%s", hu ? "A Strata lapzárolt szakértői gyorsítótára legfeljebb 2 GiB lesz. A modell újratöltődik."
                               : "Strata will reload with a 2 GiB cap on the page-locked expert cache.");
#endif
    ui::Checkbox(hu ? "Fordítási hibák csoportosítása (Build triage)" : "Group compiler and build errors (Build triage)", &p.buildTriage);
    ui::Checkbox(hu ? "Szerkesztések automatikus ellenőrzése (Change review)" : "Review edits for risks (Change review)", &p.changeReview);
    ui::Checkbox(hu ? "Nagy Git diffek és státusz összefoglalása (Git triage)" : "Summarize large Git diffs and status (Git triage)", &p.gitTriage);
    ui::Spacing();
    slider(uiText(UiKey::UiStepsPerTurn), p.steps, 1, 32);
    slider(uiText(UiKey::UiTimePerTurn), p.timeout, 30, 600, uiText(UiKey::UiDS));
    slider(uiText(UiKey::UiTokensPerAgentStep), p.agentTokens, 256, 8192);
    ui::EndDisabled();
    ui::Spacing();
    ui::SeparatorText(uiText(UiKey::UiGeneration));
    slider(uiText(UiKey::UiChatResponseLimit), p.chatTokens, 256, 8192, uiText(UiKey::UiDTokens));
    field(uiText(UiKey::UiTemperature));
    ui::SetNextItemWidth(170);
    ui::SliderFloat("##value", &p.temperature, 0.f, 1.5f, "", ImGuiSliderFlags_AlwaysClamp);
    ui::SameLine();
    ui::Text("%.2f", p.temperature);
    ui::PopID();
    ui::TextDisabled(uiText(UiKey::UiLowerValuesMakeResponsesMore));
}
void idePage(Preferences &p, ImFont *font) {
    slider(uiText(UiKey::UiEditorFontSize), p.fontSize, 14, 24, "%d px");
    slider(uiText(UiKey::UiTabWidth), p.tabSize, 1, 8, uiText(UiKey::UiDSpaces));
    field(uiText(UiKey::UiGitEngine));
    int engine = p.externalGit ? 1 : 0;
    const char *engines[] = {uiText(UiKey::InternalLib), uiText(UiKey::ExternalExe)};
    if (ui::Combo("##gitEngine", &engine, engines, IM_ARRAYSIZE(engines)))
        p.externalGit = engine == 1;
    ui::PopID();
    if (p.externalGit)
        ui::TextWrapped("%s", local::gitExe().empty() ? uiText(UiKey::UiGitForWindowsNotFound) : utf(local::gitExe()).c_str());
    ui::TextDisabled("7-Zip: %s", local::sevenZip().empty() ? uiText(UiKey::UiNotInstalled) : uiText(UiKey::UiAvailable));
    ui::Checkbox(uiText(UiKey::UiSyntaxHighlighting), &p.syntax);
    ui::Checkbox(uiText(UiKey::UiShowWhitespace), &p.whitespace);
    ui::Checkbox(uiText(UiKey::UiShowAgentPanelInThe), &p.sideChat);
    ui::Spacing();
    ui::SeparatorText(uiText(UiKey::UiPreview));
    ui::PushFont(font);
    ui::TextUnformatted("void update() {");
    ui::TextUnformatted((string(p.tabSize, p.whitespace ? '.' : ' ') + "render();").c_str());
    ui::TextUnformatted("}");
    ui::PopFont();
}
struct ModelScan {
    string key, error;
    vector<fs::path> files;
};
// Non-recursive beyond depth 2, bounded, permission-safe. Extensions come from the
// provider's file filter (second string of the first description/pattern pair).
ModelScan scanModels(const string &key, const fs::path &dir, const wchar_t *filter) {
    ModelScan result;
    result.key = key;
    vector<wstring> exts;
    if (filter && *filter) {
        const wchar_t *patterns = filter + wcslen(filter) + 1;
        wstring all = patterns, one;
        for (size_t i = 0; i <= all.size(); ++i) {
            if (i == all.size() || all[i] == L';') {
                if (one.size() > 1 && one[0] == L'*')
                    exts.push_back(one.substr(1));
                one.clear();
            } else
                one += all[i];
        }
    }
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) {
        result.error = "Folder not found.";
        return result;
    }
    fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
    if (ec) {
        result.error = "Cannot read this folder.";
        return result;
    }
    int visited = 0;
    for (; it != end && visited < 5000 && result.files.size() < 400; it.increment(ec)) {
        if (ec)
            break;
        ++visited;
        if (it.depth() >= 2)
            it.disable_recursion_pending();
        if (!it->is_regular_file(ec))
            continue;
        wstring ext = it->path().extension().wstring();
        CharLowerBuffW(ext.data(), DWORD(ext.size()));
        if (exts.empty() || std::find(exts.begin(), exts.end(), ext) != exts.end())
            result.files.push_back(it->path());
    }
    std::sort(result.files.begin(), result.files.end());
    return result;
}
void backendPage(Preferences &p, HWND owner) {
    const auto &list = ui_backend::providers();
    field(uiText(UiKey::UiActiveBackend));
    if (ui::BeginCombo("##provider", p.provider().name.c_str())) {
        for (size_t i = 0; i < list.size(); ++i)
            if (ui::Selectable(list[i].name.c_str(), i == p.providerIndex))
                p.providerIndex = i;
        ui::EndCombo();
    }
    ui::PopID();
    field(uiText(UiKey::UiContextWindow));
    auto &config = p.model();
    if (ui::BeginCombo("##context", (to_string(config.context / 1024) + uiText(UiKey::UiKTokens)).c_str())) {
        for (int size : {8192, 16384, 32768, 65536})
            if (ui::Selectable((to_string(size / 1024) + uiText(UiKey::UiKTokens)).c_str(), config.context == size))
                config.context = size;
        ui::EndCombo();
    }
    ui::PopID();
    const auto &provider = p.provider();
    ui::TextDisabled("%s", i18n::message(provider.modelHint.c_str()));
    if (provider.fileFilter) {
        // CFG-02: default model folder + filtered dropdown. A scan only lists files; it
        // never touches the loaded model. Explicit selection outside the folder is kept
        // (config.model is only changed by the dropdown or Browse).
        {
            string &dir = p.modelDirs[provider.id];
            std::error_code ec;
            if (dir.empty() && fs::is_regular_file(fromUtf(config.model), ec))
                dir = utf(fromUtf(config.model).parent_path());
            static ModelScan scan;
            field(uiText(UiKey::UiModelFolder));
            ui::SetNextItemWidth(-170);
            ui::InputTextWithHint("##dir", uiText(UiKey::UiFolderWithModelFiles), &dir);
            const bool typing = ui::IsItemActive();
            ui::SameLine();
            if (ui::Button(uiText(UiKey::UiBrowse), {76, 28})) {
                auto chosen = workspace::choose(owner, fromUtf(dir), fromUtf(uiText(UiKey::UiModelFolder)).c_str());
                if (!chosen.empty())
                    dir = utf(chosen);
            }
            ui::SameLine();
            const bool refresh = ui::Button(uiText(UiKey::UiRefresh), {-1, 28});
            ui::PopID();
            const string key = provider.id + "|" + dir;
            if (!dir.empty() && !typing && (refresh || scan.key != key))
                scan = scanModels(key, fromUtf(dir), provider.fileFilter);
            if (dir.empty())
                ui::TextDisabled(uiText(UiKey::UiChooseAFolderToList));
            else if (!scan.error.empty())
                ui::TextDisabled("%s", i18n::message(scan.error.c_str()));
            else
                ui::TextDisabled("%s", i18n::format(i18n::displayLanguage,
                    scan.files.size() == 1 ? UiKey::ModelsOne : UiKey::ModelsMany, scan.files.size()).c_str());
            field(uiText(UiKey::UiModelFile));
            const auto current = fromUtf(config.model);
            if (ui::BeginCombo("##modelfile", shortName(current).c_str())) {
                std::map<string, int> names;
                for (auto &f : scan.files)
                    ++names[shortName(f)];
                for (auto &f : scan.files) {
                    string label = shortName(f);
                    if (names[label] > 1) {
                        std::error_code rc;
                        label = utf(fs::relative(f, fromUtf(dir), rc));
                    }
                    ui::PushID(utf(f).c_str());
                    if (ui::Selectable(label.c_str(), utf(f) == config.model))
                        config.model = utf(f);
                    ui::PopID();
                }
                if (scan.files.empty())
                    ui::TextDisabled(uiText(UiKey::UiNoModelsInTheFolder));
                ui::EndCombo();
            }
            ui::PopID();
        }
        const auto path = fromUtf(config.model);
        ui::AlignTextToFramePadding();
        ui::PushTextWrapPos(340);
        ui::TextUnformatted(shortName(path).c_str());
        ui::PopTextWrapPos();
        if (ui::IsItemHovered())
            ui::SetTooltip("%s", config.model.c_str());
        ui::SameLine(350);
        if (ui::Button(uiText(UiKey::UiBrowse), {-1, 28})) {
            auto selectedFile = pick(owner, provider.fileFilter);
            if (!selectedFile.empty())
                config.model = utf(selectedFile);
        }
    } else {
        ui::SetNextItemWidth(-1);
        ui::InputText("##model", &config.model);
        ui::TextUnformatted("Chat completions URL");
        ui::SetNextItemWidth(-1);
        ui::InputText("##endpoint", &config.values.at("endpoint"));
        ui::TextWrapped("Loopback HTTP needs no key. For HTTPS set %s_ENDPOINT and %s_API_KEY in the environment.",
                        provider.id == "azure" ? "HELIX_AZURE" : "HELIX_CLOUD",
                        provider.id == "azure" ? "HELIX_AZURE" : "HELIX_CLOUD");
    }
    if (!provider.options.empty())
        ui::SeparatorText(provider.name.c_str());
    for (const auto &option : provider.options)
        choice(i18n::message(option.label.c_str()), config.values.at(option.key), option.choices);
}

// UI-04: build configuration for the About page and clipboard diagnostics.
constexpr const char *buildConfig() {
#ifdef NDEBUG
    return "Release";
#else
    return "Debug";
#endif
}

// UI-04: copyable diagnostics — version and build facts only. Never add paths,
// workspace names or file contents here.
string diagnostics(helix::i18n::Language language) {
    string d = "Helix " HELIX_VERSION "\n";
    d += "Build: " HELIX_BUILD_GIT;
    d += HELIX_BUILD_DIRTY ? " (local changes)\n" : " (clean)\n";
    d += "Configuration: ";
    d += buildConfig();
    d += "\nDear ImGui: ";
    d += ui::GetVersion();
    d += "\nUI language: ";
    d += language == helix::i18n::Language::Hungarian ? "Magyar\n" : "English\n";
#ifdef HELIX_NATIVE_TRANSLATOR
    d += "Offline translation: built in\n";
#else
    d += "Offline translation: not built in\n";
#endif
    d += "Platform: Windows x64\n";
    return d;
}
} // namespace

void View::chatModelPicker(bool clicked, float x, float y, float width) {
    constexpr auto popup = "chat-model-picker";
    const auto &backend = provider();
    const auto dir = modelDirs.find(backend.id);
    const auto current = fromUtf(model().model);
    const auto isCurrent = [&](const fs::path &file) {
        std::error_code ec;
        return file == current || (!current.empty() && fs::equivalent(file, current, ec));
    };
    if (clicked) {
        chatModelFiles.clear();
        if (backend.fileFilter && dir != modelDirs.end() && !dir->second.empty())
            chatModelFiles = scanModels({}, fromUtf(dir->second), backend.fileFilter).files;
        if (std::none_of(chatModelFiles.begin(), chatModelFiles.end(),
                         [&](const fs::path &file) { return !isCurrent(file); })) {
            showSettings(Page::Backend);
            return;
        }
        ui::OpenPopup(popup);
    }
    if (!ui::IsPopupOpen(popup)) return;

    ui::SetNextWindowPos({x, y - 4}, ImGuiCond_Appearing, {0, 1});
    ui::SetNextWindowSizeConstraints({width, 0}, {max(width, ui::GetIO().DisplaySize.x * .65f),
                                                ui::GetIO().DisplaySize.y * .5f});
    if (const MenuStyle menu(menuFont); ui::BeginPopup(popup)) {
        ui::BeginDisabled(llm.busy);
        std::map<string, int> names;
        for (const auto &file : chatModelFiles) ++names[shortName(file)];
        for (const auto &file : chatModelFiles) {
            const auto path = utf(file);
            auto label = shortName(file);
            if (names[label] > 1)
                label = path;
            const bool selected = isCurrent(file);
            ui::PushID(path.c_str());
            if (ui::MenuItem(label.c_str(), nullptr, selected) && !selected) {
                std::error_code ec;
                if (fs::is_regular_file(file, ec)) {
                    Preferences updated = *this;
                    updated.model().model = path;
                    if (saveSettings(updated)) {
                        llm.unload();
                        model().model = path;
                    } else
                        MessageBoxW(win, fromUtf(uiText(UiKey::UiCouldNotSaveSettingsCheck)).c_str(),
                                    L"Helix", MB_ICONERROR);
                }
            }
            ui::PopID();
        }
        ui::EndDisabled();
        ui::EndPopup();
    }
}

void View::skillPage() {
    if (!catalog) {
        catalog.emplace(root);
        ui::SetKeyboardFocusHere();
    }
    ui::SetNextItemWidth(-128);
    ui::InputTextWithHint("##skillFilter", uiText(UiKey::UiSearchSkillsByNameOr), &skillQuery);
    ui::SameLine();
    if (ui::Button(uiText(UiKey::UiRefresh), {-1, 28}))
        catalog.emplace(root);
    ui::TextDisabled(uiText(UiKey::UiZuAvailableZuSelectedFor), catalog->list().size(), skillNames.size());
    ui::TextUnformatted(uiText(UiKey::UiSelectOneOrMoreSkills));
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
            ui::TextWrapped(uiText(UiKey::UiNoMatchesAddASKILL));
    }
    ui::EndChild();
    if (ui::SmallButton(uiText(UiKey::UiClearSelection))) skillNames.clear();
    ui::SameLine();
    ui::TextDisabled(uiText(UiKey::UiInstructionsOnlyToolPermissionsStill));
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
    const char *pages[] = {tr(TextKey::Agent), tr(TextKey::Editor), tr(TextKey::Languages), tr(TextKey::Backends), tr(TextKey::Skills), tr(TextKey::Guardrails), tr(TextKey::General), tr(TextKey::Mcp), tr(TextKey::About)};
    constexpr const char *glyphs[] = {"\uE8BD", "\uE943", "\uE8C1", "\uE968", "\uE82D", "\uEA18", "\uE713", "\uE708", "\uE946"};
    static_assert(IM_ARRAYSIZE(pages) == IM_ARRAYSIZE(glyphs));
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
        text(x + 24, y + 24, tr(TextKey::Settings), ink, bold);
        for (int i = 0; i < IM_ARRAYSIZE(pages); i++) {
            if (button("page" + to_string(i), x + 12, y + 65 + i * 41.f, 176, glyphs[i], pages[i],
                       settingsPage == Page(i)))
                settingsPage = Page(i);
        }
        text(x + 227, y + 24, pages[int(settingsPage)], ink, bold);
        bool closePanel = button("dismiss", x + w - 48, y + 14, 32, "\uE711", "", false, tr(TextKey::CloseEsc));
        rect(x + 201, y + 62, w - 201, 1, line);
        ui::SetCursorPos({227, 80});
        ui::BeginChild(ui::GetID(("settings-page-" + to_string(int(settingsPage))).c_str()), {w - 251, h - 157}, ImGuiChildFlags_None);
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
                ui::SeparatorText(uiText(UiKey::UiBasaltMediaRuntime));
                ui::TextWrapped("%s", i18n::message(local::mediaStatus().c_str()));
                ui::TextDisabled(uiText(UiKey::UiLibraryCheckOnlyChatInput));
            }
            if (llm.loaded && ui::Button(uiText(UiKey::UiUnloadModelNow)) && confirmUnload())
                llm.unload();
            break;
        case Page::Skills:
            skillPage();
            break;
        case Page::Guardrails:
            ui::Checkbox(uiText(UiKey::UiPreferWindowsPowerShell), &p.powershell);
            ui::TextWrapped(uiText(UiKey::UiTestAScriptInThe));
            ui::Separator();
            ui::TextUnformatted(tr(TextKey::Workspace));
            ui::TextWrapped("%s", utf(root).c_str());
            ui::TextColored(guardrails::writable(root, root) ? ui::ColorConvertU32ToFloat4(accent)
                                                            : ui::ColorConvertU32ToFloat4(muted),
                            "%s", guardrails::writable(root, root) ? uiText(UiKey::UiReadAndWrite) : uiText(UiKey::UiReadOnly));
            ui::Separator();
            ui::TextUnformatted(uiText(UiKey::UiReadOnlyLocations));
            ui::TextWrapped("%s", tr(TextKey::ProtectedFolders));
            ui::Spacing();
            ui::TextUnformatted(uiText(UiKey::UiTemporaryStorageAndSandbox));
            ui::TextWrapped("%s", utf(guardrails::temp()).c_str());
            ui::TextWrapped("%s", utf(guardrails::sandbox()).c_str());
            ui::Separator();
            ui::TextUnformatted(uiText(UiKey::UiToolPermissionsAndNetworkAccess));
            for (const auto &t : guardrails::effective_policy(guardrails::writable(root, root))) {
                string_view tool = t.tool;
                bool managed = tool=="ssh" || tool=="ftp" || tool=="comfyui" || tool=="blender";
                const bool off = t.access == guardrails::Access::Disabled ||
                    (managed && helix::connectors::profiles(t.tool).empty());
                ui::TextColored(ui::ColorConvertU32ToFloat4(off ? muted : accent), "%s: %s", i18n::message(t.label),
                                i18n::message(guardrails::access_name(off ? guardrails::Access::Disabled : t.access)));
                ui::PushTextWrapPos(0.f);
                ui::TextDisabled("%s", i18n::message(t.network));
                ui::PopTextWrapPos();
            }
            ui::TextWrapped(uiText(UiKey::UiSkillsCannotGrantPermission));
            break;
        case Page::About: {
            ui::Text("Helix %s", HELIX_VERSION);
            ui::TextDisabled("build %s, %s, %s", HELIX_BUILD_GIT,
                             HELIX_BUILD_DIRTY ? uiText(UiKey::UiBuildDirty) : uiText(UiKey::UiBuildClean),
                             buildConfig());
            ui::TextWrapped("%s", tr(TextKey::AboutDescription));
            ui::Separator();
            const string copyLabel = uiText(UiKey::UiCopyDiagnostics);
            if (ui::Button(copyLabel.c_str(), {max(150.f, width(body, copyLabel) + 28.f), 32}))
                ui::SetClipboardText(diagnostics(p.uiLanguage).c_str());
            ui::PushTextWrapPos(0.f);
            ui::TextDisabled("%s", uiText(UiKey::UiDiagnosticsScope));
            ui::PopTextWrapPos();
            ui::SeparatorText(tr(TextKey::AboutCredits));
            for (const auto &c : credits::components) {
                ui::Text("%s", c.name);
                ui::TextDisabled("%s · %s · %s", c.author, c.license, c.link);
                if (c.note && *c.note)
                    ui::TextDisabled("%s", c.note);
                ui::Spacing();
            }
            ui::Separator();
            ui::TextWrapped("%s", tr(TextKey::AboutFiles));
            break;
        }
        case Page::Languages: {
            const char *languages[] = {"English", "Magyar", "Deutsch"};
            int selected = int(p.uiLanguage);
            ui::TextUnformatted(tr(TextKey::Language));
            ui::SetNextItemWidth(240.f);
            if (ui::Combo("##uiLanguage", &selected, languages, IM_ARRAYSIZE(languages)))
                p.uiLanguage = static_cast<i18n::Language>(selected);
            ui::TextDisabled("%s", tr(TextKey::LanguageHint));
            ui::SeparatorText(tr(TextKey::OnnxTranslation));
#ifdef HELIX_NATIVE_TRANSLATOR
            if (packDownload.valid() && packDownload.wait_for(chrono::seconds(0)) == future_status::ready) {
                try {
                    packDownload.get();
                    packDownloaded = true;
                } catch (const exception &error) {
                    if (!downloadCancel.load()) packError = error.what();
                }
            }
            ui::Checkbox(tr(TextKey::Previews), &p.translatePreviews);
            const char *names[] = {"Magyar ↔ English", "Deutsch ↔ English", "Français ↔ English"};
            bool installed[IM_ARRAYSIZE(names)]{};
            for (int i = 0; i < IM_ARRAYSIZE(names); ++i)
                installed[i] = local::translationInstalled(static_cast<local::TranslationPack>(i));
            ui::TextUnformatted(tr(TextKey::ActiveTranslationPack));
            ui::SetNextItemWidth(240.f);
            if (ui::BeginCombo("##activeTranslation", names[int(p.activeTranslation)])) {
                for (int i = 0; i < IM_ARRAYSIZE(names); ++i) {
                    ui::BeginDisabled(!installed[i]);
                    if (ui::Selectable(names[i], int(p.activeTranslation) == i))
                        p.activeTranslation = static_cast<local::TranslationPack>(i);
                    ui::EndDisabled();
                }
                ui::EndCombo();
            }
            ui::SeparatorText(tr(TextKey::TranslationPacks));
            for (int i = 0; i < IM_ARRAYSIZE(names); ++i) {
                ui::PushID(i);
                ui::TextUnformatted(names[i]);
                ui::SameLine(230.f);
                if (installed[i]) ui::TextDisabled("%s", tr(TextKey::TranslationInstalled));
                else {
                    ui::BeginDisabled(packDownload.valid());
                    if (ui::Button(tr(TextKey::DownloadTranslationPack))) {
                        packDownloaded = false;
                        packError.clear();
                        downloadCancel.store(false);
                        packDownload = std::async(std::launch::async, local::downloadTranslation,
                                                  static_cast<local::TranslationPack>(i), std::cref(downloadCancel));
                    }
                    ui::EndDisabled();
                }
                ui::PopID();
            }
            if (packDownload.valid()) {
                ui::TextDisabled("%s", tr(TextKey::TranslationDownloading));
                if (ui::Button(tr(TextKey::CancelTranslationDownload))) downloadCancel.store(true);
            }
            if (packDownloaded) ui::TextDisabled("%s", tr(TextKey::TranslationDownloadComplete));
            if (!packError.empty()) ui::TextWrapped("%s", packError.c_str());
#else
            ui::TextDisabled("%s", tr(TextKey::PreviewMissing));
#endif
            break;
        }
        case Page::General: {
            ui::Checkbox(tr(TextKey::DarkTheme), &p.dark);
            ui::Checkbox(tr(TextKey::Sidebar), &p.sidebar);
            ui::Checkbox(tr(TextKey::Metrics), &p.showMetrics);
            ui::Checkbox(tr(TextKey::Monitor), &p.showMonitor);

            ui::Spacing();
            overlayMenu();
            refreshOverlay = false;
            break;
        }
        case Page::Mcp: {
            auto &m = p.mcp;
            static string config, note;
            static Preferences::Mcp tested;
            static const char *clients[]{"codex","opencode","cursor","antigravity"};
            ui::TextWrapped("%s",tr(TextKey::UiReadOnlyScope));
            ui::TextWrapped("Basalt loads per request. LM Studio reuses a local model. Timeout 125 s. The requesting client can receive project text.");
            auto input = [&](const char *name, string &path) {
                field(name);
                ui::InputText("##path", &path);
                ui::PopID();
            };
            input("Python",m.python);
            input("Workspace",m.workspace);
            input("Model / lmstudio:ID",m.model);
            input("HELIX CLI",m.cli);
            ui::Combo("Client",&m.client,clients,IM_ARRAYSIZE(clients));
            if (m != tested) { config.clear(); note.clear(); }
            if (ui::Button("Test")) {
                config.clear();
                tested = m;
                try {
                    config = local::mcpConfig(fromUtf(m.python), home / "dev/mcp/server.py",
                        fromUtf(m.workspace),fromUtf(m.model),fromUtf(m.cli),fromUtf(clients[m.client]).native());
                    note = "Paths and Python imports OK. No inference performed.";
                } catch (const exception &e) { note = e.what(); }
            }
            ui::SameLine();
            ui::BeginDisabled(config.empty());
            if (ui::Button("Copy")) ui::SetClipboardText(config.c_str());
            ui::SameLine();
            if (ui::Button("Export")) {
                auto path = storage / (string("helix-") + clients[m.client] +
                    (m.client == 0 ? ".toml" : ".json"));
                HANDLE hFile = CreateFileW(path.c_str(), GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr);
                DWORD written = 0;
                if (hFile == INVALID_HANDLE_VALUE) note = "Cannot create " + utf(path) + " (never overwritten).";
                else {
                    bool ok = WriteFile(hFile,config.data(),DWORD(config.size()),&written,nullptr) && written == config.size();
                    CloseHandle(hFile);
                    note = ok ? "Exported " + utf(path) : "Export failed.";
                }
            }
            ui::EndDisabled();
            ui::TextWrapped("%s",note.c_str());
            ui::TextWrapped("%s",config.c_str());
            break;
        }
        }
        ui::EndDisabled();
        ui::EndChild();
        rect(x + 201, y + h - 64, w - 201, 1, line);
        const bool reload = p.providerIndex != providerIndex || p.model() != model() ||
            (p.provider().id == "strata" && p.cpuRanker != cpuRanker);
        if (llm.busy)
            text(x + 225, y + h - 40, tr(TextKey::Wait), muted, caption);
        else if (reload)
            text(x + 225, y + h - 40, tr(TextKey::NextRequest), muted, caption);
        else if (profile != p.profile)
            text(x + 225, y + h - 40, tr(TextKey::ResetAgent), muted, caption);
        ui::SetCursorPos({w - 235, h - 49});
        closePanel |= ui::Button(tr(TextKey::Cancel), {94, 34});
        ui::SameLine();
        ui::PushStyleColor(ImGuiCol_Button, rgb(0x7051d9));
        ui::PushStyleColor(ImGuiCol_ButtonHovered, rgb(0x6243c8));
        ui::PushStyleColor(ImGuiCol_ButtonActive, rgb(0x5438be));
        ui::PushStyleColor(ImGuiCol_Text, IM_COL32_WHITE);
        ui::BeginDisabled(llm.busy || !p.firstProfileError().empty());
        const bool skillsChanged = originalSkills != skillNames;
        if (ui::Button(skillsChanged ? tr(TextKey::Apply) : tr(TextKey::SaveChanges), {112, 34}) && (!reload || confirmUnload())) {
            if (saveSettings(p)) {
                if (reload)
                    llm.unload();
                llm.request.customProfiles = p.customProfiles;
                if (profile != p.profile || p.custom(p.profile))
                    llm.setProfile(p.profile);
                // LANG-01: switch turned off -> cancel in-flight previews, drop late
                // results and release translation sessions (the coding model stays).
                const bool translationChanged = (translatePreviews && !p.translatePreviews) || activeTranslation != p.activeTranslation;
                static_cast<Preferences &>(*this) = p;
                if (translationChanged)
                    stopTranslations();
                if (skillsChanged) {
                    string prefix;
                    for (auto &name : skillNames) prefix += "$" + name + " ";
                    chats[chat].draft = prefix + skillTask;
                    if (ide) sideChat = true;
                    focus = true;
                }
                closePanel = true;
            } else
                MessageBoxW(win, fromUtf(uiText(UiKey::UiCouldNotSaveSettingsCheck)).c_str(), L"Helix",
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
                       fromUtf(uiText(UiKey::UiUnloadingThisModelClearsThe)).c_str(),
                       L"Helix", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES;
}
