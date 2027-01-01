#include <windows.h>
#include "view.hpp"

void View::openLocal(fs::path p) {
    if (p.empty())
        return;
    if (!local::archiveType(p)) {
        open(p);
        return;
    }
    if (tools.listing.valid())
        return;
    if (!guardrails::within(root, p)) {
        tools.notice = "Choose an archive in this workspace.";
        return;
    }
    ide = true;
    sidebar = true;
    for (auto at = p; !at.empty() && at != root && at != at.root_path(); at = at.parent_path())
        expanded.insert(at);
    selectedFolder = p.parent_path();
    tools.pending = p;
    tools.reveal = p;
    tools.listing = async(launch::async, local::list, root, p);
}

void View::archiveRows(const fs::path &archive, const wstring &parent, int level, int &row) {
    auto tree = tools.archives.find(archive);
    float x = min(left - 66, 21.f + 14.f * level);
    if (tree == tools.archives.end() || !tree->second.error.empty()) {
        const auto info = tree == tools.archives.end() ? string(uiText(UiKey::UiReadingArchive)) : i18n::diagnostic(tree->second.error);
        float y = 158.f + row++ * 29 - ui::GetScrollY();
        text(x, y + 5, info, muted, caption, left - x - 18);
        if (hit("archiveError" + utf(archive), x, y, left - x - 16, 26, info.c_str(), false))
            tools.notice = info;
        return;
    }
    auto it = tree->second.children.find(parent);
    if (it == tree->second.children.end())
        return;
    for (auto &entry : it->second) {
        auto path = fs::path(parent) / entry.name;
        auto key = make_pair(archive, path.native());
        const bool open = tools.expanded.contains(key);
        float y = 158.f + row++ * 29 - ui::GetScrollY();
        if (y > 126 && y < bodyH - 28) {
            auto label = utf(path);
            if (hit("member" + utf(archive) + "|" + label, 7, y, left - 21, 28, label.c_str())) {
                if (entry.folder) {
                    if (open)
                        tools.expanded.erase(key);
                    else
                        tools.expanded.insert(key);
                } else if (!tools.reading.valid()) {
                    tools.memberPath = archive / path;
                    tools.reading =
                        async(launch::async, local::member, root, archive, path.native(), entry.size);
                }
            }
            text(x, y + 7, entry.folder ? (open ? "\uE70D" : "\uE76C") : "\uE943", muted, icon);
            text(x + 22, y + 5, utf(entry.name), entry.folder ? ink : accent, body, left - x - 38);
        }
        if (entry.folder && open)
            archiveRows(archive, path.native(), level + 1, row);
    }
}
void View::pollTools() {
    auto ready = [](auto &f) { return f.valid() && f.wait_for(chrono::seconds(0)) == future_status::ready; };
    if (ready(tools.listing)) {
        auto result = tools.listing.get();
        if (expanded.contains(tools.pending))
            tools.archives[tools.pending] = move(result);
    }
    if (ready(tools.reading)) {
        try {
            auto bytes = tools.reading.get();
            auto path = tools.memberPath;
            auto ext = path.extension().wstring();
            CharLowerBuffW(ext.data(), DWORD(ext.size()));
            bool image =
                ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".bmp" || ext == L".gif";
            if (!image &&
                (bytes.size() > 1024 * 1024 || bytes.find('\0') != string::npos ||
                 (!bytes.empty() && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(),
                                                         int(bytes.size()), nullptr, 0))))
                throw runtime_error("Preview supports UTF-8 files up to 1 MiB and images up to 32 MiB.");
            if (image || ext == L".md" || ext == L".markdown") {
                artifact.archived(path, bytes, image);
                ide = false;
            } else {
                auto doc = make_unique<Document>(path, bytes);
                doc->archived = true;
                doc->editor.SetReadOnly(true);
                auto it = find_if(docs.begin(), docs.end(),
                                  [&](auto &d) { return d->archived && d->path == path; });
                active = int(it - docs.begin());
                if (it == docs.end())
                    docs.push_back(move(doc));
                else
                    *it = move(doc);
                ide = true;
            }
        } catch (const exception &e) {
            tools.notice = e.what();
        }
    }
    if (!tools.notice.empty()) {
        MessageBoxW(win, fromUtf(i18n::diagnostic(tools.notice)).c_str(), fromUtf(uiText(UiKey::UiArchivePreview)).c_str(), MB_ICONINFORMATION);
        tools.notice.clear();
    }
    if (ready(tools.job)) {
        auto r = tools.job.get();
        if (r.task == local::Task::Diff || r.task == local::Task::Cached) {
            tools.result.detail = move(r.detail);
            tools.result.error = move(r.error);
        } else if (!r.error.empty()) {
            tools.result.error = move(r.error);
        } else {
            if (r.task == local::Task::Commit)
                tools.commitMessage.clear();
            tools.result = move(r);
            tools.selected.clear();
        }
    }
}
void View::showGit() {
    if (tools.job.valid())
        return;
    tools.external = externalGit;
    tools.gitOpen = true;
    tools.result = {};
    tools.selected.clear();
    tools.repositories.clear();
    auto addRepo = [&](const fs::path &dir) {
        error_code ec;
        if (fs::exists(dir / ".git", ec) && guardrails::within(root, dir))
            tools.repositories.push_back(dir);
    };
    addRepo(root);
    error_code ec;
    for (fs::directory_iterator it(root,fs::directory_options::skip_permission_denied,ec),end; !ec && it!=end; it.increment(ec)) {
        if (it->is_directory(ec) && !it->is_symlink(ec)) addRepo(it->path());
    }
    tools.repoRoot = tools.repositories.empty()?root:tools.repositories.front();
    tools.commitMessage.clear();
    tools.start(tools.repoRoot, local::Task::Refresh);
}
void View::gitPanel() {
    using local::Task;
    const auto popup = uiText(UiKey::UiSourceControlGitPanel);
    if (tools.gitOpen) {
        ui::OpenPopup(popup);
        tools.gitOpen = false;
    }
    if (!ui::IsPopupOpen(popup))
        return;
    ui::SetNextWindowSize({min(W - 40, 1080.f), min(H - 40, 740.f)});
    ui::SetNextWindowPos({W / 2, H / 2}, ImGuiCond_Always, {.5f, .5f});
    ui::PushStyleColor(ImGuiCol_TitleBgActive, panel);
    ui::PushStyleColor(ImGuiCol_TitleBg, panel);
    ui::PushStyleVar(ImGuiStyleVar_WindowPadding, {18, 16});
    ui::PushStyleVar(ImGuiStyleVar_WindowRounding, 12.f);
    ui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {8, 8});
    bool opened = true;
    if (ui::BeginPopupModal(popup, &opened, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
        auto &r = tools.result;
        bool busy = tools.job.valid();
        ui::BeginDisabled(busy || llm.busy);
        ui::SetNextItemWidth(-110);
        if (ui::BeginCombo("##repository", utf(tools.repoRoot).c_str())) {
            for (auto &repo:tools.repositories)
                if (ui::Selectable(utf(repo).c_str(),repo==tools.repoRoot) && repo!=tools.repoRoot) {
                    tools.repoRoot=repo;
                    tools.commitMessage.clear();
                    tools.selected.clear();
                    r={};
                    tools.start(repo,Task::Refresh);
                    busy=true;
                }
            ui::EndCombo();
        }
        ui::EndDisabled();
        ui::SameLine();
        ui::BeginDisabled(busy || llm.busy || !r.repo.writable || !r.error.empty());
        if (ui::Button("Push", {92,0}) && MessageBoxW(win, (tools.repoRoot.wstring()+L"\nGit push origin HEAD?").c_str(), L"Helix", MB_YESNO|MB_DEFBUTTON2)==IDYES) {
            tools.start(tools.repoRoot,Task::Push);
            busy=true;
        }
        ui::EndDisabled();
        ui::AlignTextToFramePadding();
        ui::TextColored(ui::ColorConvertU32ToFloat4(accent), "%s",
                        tools.external ? uiText(UiKey::UiExternalGit) : uiText(UiKey::UiInternalGit));
        ui::SameLine();
        if (ui::Button(uiText(UiKey::UiRefresh)) && !busy)
            tools.start(tools.repoRoot, Task::Refresh);
        ui::SameLine();
        if (busy)
            ui::TextDisabled(uiText(UiKey::UiWorking));
        else
            ui::TextUnformatted(r.repo.branch.c_str());
        if (!r.error.empty())
            ui::TextWrapped("%s", i18n::diagnostic(r.error).c_str());
        else if (!busy && !r.repo.writable)
            ui::TextDisabled(uiText(UiKey::UiReadOnlyLinkedWorktreeOr));
        ui::Separator();
        const float h = max(140.f, ui::GetContentRegionAvail().y - 76);
        ui::BeginChild("changes", {315, h}, ImGuiChildFlags_Borders);
        if (!busy && r.error.empty() && r.repo.changes.empty())
            ui::TextDisabled(uiText(UiKey::UiNoLocalChanges));
        bool staged = false;
        for (int group = 0; group < 2; ++group) {
            bool headingShown = false;
            for (auto &change : r.repo.changes) {
                char status = group ? change.index : change.work;
                if (status == ' ')
                    continue;
                if (group)
                    staged = true;
                if (!headingShown) {
                    ui::SeparatorText(group ? uiText(UiKey::UiStaged) : uiText(UiKey::UiChanges));
                    headingShown = true;
                }
                string key = to_string(group) + change.path;
                ui::PushID(key.c_str());
                ui::BeginDisabled(busy || !r.repo.writable || llm.busy || status == 'U');
                if (ui::SmallButton(group ? "-" : "+"))
                    tools.start(tools.repoRoot, group ? Task::Unstage : Task::Stage, change.path);
                if (ui::IsItemHovered())
                    ui::SetTooltip("%s", group ? uiText(UiKey::UiUnstage) : uiText(UiKey::UiStage));
                ui::EndDisabled();
                ui::SameLine();
                auto label = string(1, status) + "   " + change.path;
                if (ui::Selectable(label.c_str(), tools.selected == key,
                                   ImGuiSelectableFlags_NoAutoClosePopups) &&
                    !busy) {
                    tools.selected = key;
                    r.detail.clear();
                    tools.start(tools.repoRoot, group ? Task::Cached : Task::Diff, change.path);
                }
                if (ui::IsItemHovered())
                    ui::SetTooltip("%s", change.path.c_str());
                ui::PopID();
            }
        }
        ui::EndChild();
        ui::SameLine();
        ui::BeginChild("diff", {0, h}, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
        bool showLog = tools.selected.empty();
        ui::SeparatorText(showLog ? uiText(UiKey::UiRecentCommits) : uiText(UiKey::UiDiff));
        if (!showLog && ui::SmallButton(uiText(UiKey::UiShowHistory)))
            tools.selected.clear();
        ui::PushFont(mono);
        auto &data = showLog ? r.repo.log : r.detail;
        if (!busy && data.empty())
            ui::TextDisabled(uiText(UiKey::UiNoPreviewAvailable));
        istringstream input(data);
        string s;
        while (getline(input, s)) {
            auto c = showLog               ? ink
                     : s.starts_with('+')  ? green
                     : s.starts_with('-')  ? rgb(0xde6069)
                     : s.starts_with("@@") ? accent
                                           : ink;
            ui::PushStyleColor(ImGuiCol_Text, c);
            ui::TextUnformatted(s.c_str());
            ui::PopStyleColor();
        }
        ui::PopFont();
        ui::EndChild();
        ui::SetNextItemWidth(-170);
        ui::InputTextWithHint("##commitMessage", uiText(UiKey::UiCommitMessage), &tools.commitMessage);
        ui::SameLine();
        ui::BeginDisabled(!staged || !r.repo.writable || busy || llm.busy || tools.commitMessage.empty());
        if (ui::Button(uiText(UiKey::UiCommitStaged), {-1, 29})) {
            if (MessageBoxW(win, fromUtf(uiText(UiKey::UiCreateALocalCommitFrom)).c_str(), fromUtf(uiText(UiKey::UiSourceControl)).c_str(),
                            MB_YESNO | MB_DEFBUTTON2) == IDYES)
                tools.start(tools.repoRoot, Task::Commit, tools.commitMessage);
        }
        ui::EndDisabled();
        ui::TextDisabled(uiText(UiKey::UiSwitchEngineInSettingsIDE));
        if (ui::IsKeyPressed(ImGuiKey_Escape) || llm.hasApprovalPending())
            ui::CloseCurrentPopup();
        ui::EndPopup();
    }
    ui::PopStyleVar(3);
    ui::PopStyleColor(2);
}
