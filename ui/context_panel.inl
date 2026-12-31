// Included inside View. A branch restores history only, never queued operations.
vector<helix::history::Snapshot> copies;
string snapshotText;
int selectedCopy = -1;

void reloadCopies() {
    copies = histories.snapshots(chats[chat]);
    selectedCopy = -1;
    snapshotText.clear();
}

void inspectCopy(const helix::history::Snapshot &copy) {
    helix::history::Db db(copy.path);
    snapshotText = i18n::format(uiLanguage, TextKey::SnapshotDetails, copy.lastTurn,
                               db.one("SELECT count(*) FROM frames"), db.one("SELECT count(*) FROM images"));
    snapshotText += "\n\n";
    if (db.one("SELECT count(*) FROM turns WHERE state='legacy_unknown'") != "0")
        snapshotText += string(tr(TextKey::LegacyHistory)) + "\n";
    helix::history::Statement rows(db.db,
        "SELECT role,body FROM inputs WHERE frame=(SELECT id FROM frames ORDER BY rowid DESC LIMIT 1) "
        "ORDER BY seq");
    while (rows.row() && snapshotText.size()<64000)
        snapshotText += "\n[" + rows.text() + "]\n" + helix::history::excerpt(rows.text(1),8000) + "\n";
    helix::history::Statement last(db.db,
        "SELECT role,body FROM messages WHERE turn=(SELECT last_turn FROM snapshot) ORDER BY seq");
    while (last.row() && snapshotText.size()<64000)
        snapshotText += "\n[" + last.text() + "]\n" + helix::history::excerpt(last.text(1),8000) + "\n";
}

void exportCopy(const helix::history::Snapshot &copy) {
    if (MessageBoxW(win,fromUtf(tr(TextKey::ExportWarning)).c_str(),L"Helix",
                    MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK) return;
    wchar_t file[32768]{};
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner=win;
    dialog.lpstrFile=file;
    dialog.nMaxFile=32768;
    dialog.lpstrFilter=L"SQLite\0*.sqlite\0";
    dialog.lpstrDefExt=L"sqlite";
    dialog.Flags=OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_NOREADONLYRETURN;
    if (!GetSaveFileNameW(&dialog)) return;
    if (!guardrails::writable(root,file) || fs::exists(file))
        throw runtime_error(tr(TextKey::ExportWarning));
    histories.exportTo(copy,file);
}

void contextPanel(float top) {
    if (preview || !historyReady || chats[chat].id.empty()) return;
    const string popupTitle=string(tr(TextKey::ContextCopies))+"###saved-context";
    if (button("contextCopies",left-46,top-36,30,"\uE81C","",false,
               tr(TextKey::ContextCopies)) && !llm.busy) {
        try {
            reloadCopies();
            ui::OpenPopup(popupTitle.c_str());
        } catch (const exception &e) { historyError(e); }
    }
    ui::SetNextWindowSize({min(740.f,W-40),min(560.f,H-40)});
    bool openPanel=true;
    if (!ui::BeginPopupModal(popupTitle.c_str(),&openPanel,ImGuiWindowFlags_NoResize)) return;
    auto &c=chats[chat];
    ui::TextWrapped("%s",tr(TextKey::CompactExplain));
    ui::BeginDisabled(llm.busy || c.pending || c.firstKept>=c.messages.size());
    const bool compact=ui::Button(tr(TextKey::CompactNow));
    ui::EndDisabled();
    uintmax_t bytes=0;
    for (const auto &s : copies) bytes+=s.bytes;
    ui::TextDisabled("%s",i18n::format(uiLanguage,TextKey::SnapshotUsage,copies.size(),(bytes+1023)/1024).c_str());
    int inspect=-1;
    ui::BeginChild("snapshotList",{0,116},ImGuiChildFlags_Borders);
    if (copies.empty()) ui::TextDisabled("%s",tr(TextKey::NoSnapshots));
    for (size_t i=0;i<copies.size();++i) {
        const auto &s=copies[i];
        time_t t=time_t(s.created/1000);
        tm date{};
        localtime_s(&date,&t);
        char stamp[32]{};
        strftime(stamp,sizeof(stamp),"%Y-%m-%d %H:%M:%S",&date);
        auto label=string(stamp)+"  "+tr(s.reason=="manual"?TextKey::ManualReason:TextKey::AutoReason)+
                   "  "+s.id.substr(0,12)+"  "+to_string((s.bytes+1023)/1024)+" KiB###"+s.id;
        if (ui::Selectable(label.c_str(),selectedCopy==int(i),ImGuiSelectableFlags_NoAutoClosePopups))
            inspect=int(i);
    }
    ui::EndChild();
    ui::BeginChild("snapshotView",{0,-55},ImGuiChildFlags_Borders);
    ui::TextWrapped("%s",snapshotText.empty()?tr(TextKey::SnapshotInspect):snapshotText.c_str());
    ui::EndChild();
    ui::BeginDisabled(selectedCopy<0 || llm.busy);
    const bool restore=ui::Button(tr(TextKey::RestoreBranch));
    ui::SameLine();
    const bool saveCopy=ui::Button(tr(TextKey::ExportSnapshot));
    ui::SameLine();
    const bool removeCopy=ui::Button(tr(TextKey::RemoveCopy));
    ui::EndDisabled();
    try {
        if (compact) {
            histories.compact(c,c.messages.size(),"manual");
            llm.resetSession();
            reloadCopies();
        } else if (inspect>=0) {
            inspectCopy(copies.at(inspect));
            selectedCopy=inspect;
        } else if (restore) {
            Chat branch;
            static_cast<helix::history::Conversation &>(branch)=histories.branch(copies.at(selectedCopy));
            chats.insert(chats.begin(),move(branch));
            chat=0;
            artifact.clear();
            llm.resetSession();
            scroll=true;
            search.clear();
            ui::CloseCurrentPopup();
            persist();
            sidebarStale = true; // WS-02: the restored branch joins the listing
        } else if (saveCopy) exportCopy(copies.at(selectedCopy));
        else if (removeCopy && MessageBoxW(win,fromUtf(tr(TextKey::RemoveConfirm)).c_str(),
                             L"Helix",MB_YESNO|MB_DEFBUTTON2|MB_ICONWARNING)==IDYES) {
            fs::remove(copies.at(selectedCopy).path);
            reloadCopies();
        }
    } catch (const exception &e) { historyError(e); }
    if (ui::IsKeyPressed(ImGuiKey_Escape)) ui::CloseCurrentPopup();
    ui::EndPopup();
}
