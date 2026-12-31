# HELIX roadmap progress — candy worktree

Worktree: `candy` (branch `candy`, base `feat/local-subagent` @ `6005769`).
Roadmap: `dev/docs/helix-development-roadmap.md` (attached doc, copied into repo).

## Current handoff

- Current Release executable is `build/ui/Release/Helix.exe`. Reuse the populated build tree. Avoid `--clean-first` for UI and translation work.
- Translation only: see `dev/translation/README.md`. The standalone `tests/translation_regression` project avoids both CUDA and Basalt. The adapter lives in `third_party/runtime/opus_mt`. The UI uses `ui/translation_preview.cpp` and `ui/translation_state.hpp`.
- LANG-01 and LANG-05 implementation is complete. Remaining acceptance checks are listed below. LANG-02 infrastructure is complete. LANG-03 catalogs are integrated in ui/i18n. DATA-01 through DATA-04 were moved ahead of UI-03. See dev/docs/history-v2.md. WS-02 can now use the per-workspace index. UI-04 is complete; next roadmap task is WS-02.

Rules for this log:
- One task at a time; complete and verify before starting the next.
- Tasks that cannot be tested (missing credentials/resources/apps) are marked **UNTESTED** with the reason.
- Blender (APP-01) and ComfyUI (APP-02) require the app to be actually open for those tasks to count as tested; otherwise mark UNTESTED.
- Log progress here after each verified step. Keep entries short.

## Status overview

| Stage | Task | Status | Notes |
|---|---|---|---|
| 1 | UI-01 | DONE | Fix + Release build verified; GUI acceptance UNTESTED (see log) |
| 1 | UI-02 | DONE | Composer menu + read-only chat-text menu implemented; Release build verified; GUI acceptance UNTESTED (see log) |
| 1 | IDE-01 | DONE | Audit + Shift-click fix + editor menu implemented; Release build verified; GUI acceptance UNTESTED (see log) |
| 1 | IDE-02 | DONE | Size-tiered async loading, paged viewer, cancel, highlight cap; Release build verified; GUI acceptance UNTESTED (see log) |
| 1 | IDE-03 | DONE | Image doc type + viewer (fit/1:1/zoom/pan/reload); shared Artifact decoder; Release build verified; GUI acceptance UNTESTED (see log) |
| 1 | WS-01 | DONE | Workspace chip on composer row; Release build verified; GUI acceptance UNTESTED (see log) |
| 1 | CFG-01 | DONE | Page renamed to "Agent"; build verified |
| 1 | POL-01 | DONE | Single effective-policy table; Release build verified; blocked-shell/search/declined-download tests UNTESTED |
| 2 | CFG-02 | DONE | Model folder + dropdown; Release build verified; runtime tests UNTESTED |
| 2 | CFG-03 | DONE | Custom profiles (new/clone/edit/rename/delete); Release build verified; runtime tests UNTESTED |
| 2 | LANG-04 | DONE | Native C++ translator (ORT 1.27.0 + SentencePiece 0.2.1); build verified, fixture parity PASS; GUI acceptance UNTESTED |
| 2 | LANG-01 | DONE | Release preferences 6/6, cancellation, delayed errors, both directions, release, re-enable and shutdown passed. Manual GUI check outstanding. |
| 2 | LANG-05 | IMPLEMENTED | Native packaging and tested model installer. Clean Windows VM acceptance UNTESTED. |
| 2 | LANG-02 | DONE | Embedded UTF-8 catalogs, persistent selector and compile-time checks. Visual coverage belongs to LANG-03. |
| 2 | LANG-03 | IMPLEMENTED | 439 EN/HU keys. Release and 22 checks passed. Desktop acceptance UNTESTED. |
| 2 | UI-03 | DONE | Preview dialog reworked to the main-dialog pattern (viewport-sized wrapping result, separator, fixed-height localized buttons); Release build clean; GUI acceptance UNTESTED |
| 2 | UI-04 | DONE | About reworked: version + build-revision line, copyable diagnostics without personal paths, credits table generated from THIRD_PARTY.txt + manifests (libgit2 entry added, drift-checked); Release package inventory verified; GUI acceptance UNTESTED |
| 3 | DATA-01 | IMPLEMENTED | Stable IDs and explicit ordered turns, events, retries and completion states. |
| 3 | DATA-02 | IMPLEMENTED | SQLite per conversation, atomic migration and rebuildable index. Three local copies tested. |
| 3 | DATA-03 | IMPLEMENTED | Recorded model frames and immutable context snapshots before shortening. |
| 3 | DATA-04 | IMPLEMENTED | Validated publication, inspection, export, branch restore and manual deletion. See UNTESTED below. |
| 3 | WS-02 | PENDING | Cross-workspace chat grouping |
| 4 | TOOL-01 | PENDING | Tool capability audit |
| 4 | TOOL-02 | DONE | Inclusive read_lines and outline pages, UTF-8 continuation, reverse tail by lines or bytes. Isolated Release core tests passed. |
| 4 | TOOL-03 | PENDING | Git inspection |
| 4 | TOOL-04 | PENDING | Git changes |
| 4 | POL-02 | PENDING | Shell isolation hardening |
| 4 | NET-01 | PENDING | SSH/SFTP |
| 4 | NET-02 | PENDING | FTP/FTPS |
| 5 | MCP-01 | PENDING | MCP settings page |
| 5 | MCP-02 | PENDING | MCP interop tests |
| 5 | PEER-01 | PENDING | Instance pairing |
| 5 | PEER-02 | PENDING | Bounded delegation |
| 5 | API-01 | PENDING | Cloud provider abstraction |
| 5 | API-02 | PENDING | Privacy/reliability for cloud |
| 5 | APP-01 | PENDING | Blender integration (requires Blender open) |
| 5 | APP-02 | PENDING | ComfyUI integration (requires ComfyUI open) |
| — | RT-01 | DEFERRED | Out of delivery sequence |
| — | RT-02 | DEFERRED | Out of delivery sequence |

## Log

### 2026-12-31 — Restart
- Previous run abandoned (agent looped in thinking phase). PROGRESS.md emptied and re-logged.
- Worktree state verified: branch `candy` @ `6005769`, submodules initialized, `build/` has generated VS projects.
- Starting UI-01 per roadmap suggested first change.

### 2026-12-31 — UI-01 (monitor toggle pushes logo to top edge)
- Root cause: the empty-chat welcome panel in `agent()` (`ui/view.hpp`) centers on `bodyH` with no bounds. Opening the Basalt monitor shrinks `bodyH` by `monitorH` (default 268 px); on a restored/narrow window the logo center `(bodyH-40)*.5 - 172` lands at or above the 54 px header — "pushed into the top edge" until a resize grows `bodyH` back. Compact mode (`base = bodyH * .37f`) had the same unclamped math.
- Fix (`ui/view.hpp`, `agent()`): clamp the panel anchor into the content area (header bottom 54 → monitor/status top `bodyH - 30`). Non-compact `y` clamped to `[259, bodyH-236]`; compact `base` to `[146, bodyH-124]`, with `max(lo, …)` fallback so the logo always stays visible. Uses the same `bodyH` bounds the monitor layout/draw uses (roadmap: "same bounds for layout and drawing"); clamp only engages on overflow, so normal-size windows keep the centered layout unchanged.
- Verified: `cmake --build build --config Release --target Helix` → `build/ui/Release/Helix.exe` builds clean.
- **UNTESTED** (manual GUI acceptance): open/close/resize/reopen the monitor from an empty chat requires driving the Win32 GUI; no desktop GUI automation available here. Compile-verified only.

### 2026-12-31 — UI-02 part 1: composer right-click menu (implemented)
- New `ui/stb_textedit_state.hpp` completes `ImStb::STB_TexteditState` (vendored imstb_textedit.h has only struct defs; imgui_widgets.cpp completes it itself). Layout matches: CHARTYPE=char via imgui_internal.h, POSITIONTYPE=int default. Added to `ui/CMakeLists.txt` sources.
- `ui/view.hpp` composer(): after `InputTextMultiline` + `PopStyleColor`, capture `promptId = ui::GetItemID()` (== the input-text id; `InputTextEx` restores `LastItemData.ID = id` at end, imgui_widgets.cpp:5388–5394), then `BeginPopupContextItem()` menu with Undo, Redo | Cut, Copy, Paste | Select All, shortcuts "Ctrl+Z/Y/X/C/V/A".
- Mechanics (all verified against vendored 1.91.9b source):
  - Undo/Redo: `st->OnKeyPressed(0x20000A/0x20000B)` (= STB_TEXTEDIT_K_UNDO/REDO, imgui_widgets.cpp:4134–4135) + `ClearSelection()` + `c.draft.assign(st->TextA.Data, st->TextLen)` — same stb path as Ctrl+Z/Y, so menu and keyboard stay consistent. No `WantReloadUserBuf` (avoids a spurious reconcile record).
  - Disabled states: Undo when `st->Stb->undostate.undo_point == 0`; Redo when `redo_point == IMSTB_TEXTEDIT_UNDOSTATECOUNT` (99) — matches stb's own guards (imstb_textedit.h:1249, 1317). Fresh state: both disabled. Cut/Copy gated on `HasSelection()` (matches built-in multiline gating, imgui_widgets.cpp:4838–4839); Paste gated on non-NULL, non-empty clipboard; Select All always enabled (when state exists).
  - Cut (no stb entry point outside imgui_widgets.cpp): clipboard-copy selection, `c.draft.erase(lo, hi-lo)`, then `WantReloadUserBuf = true; ReloadSelectionStart = ReloadSelectionEnd = lo`. Next-frame reload (imgui_widgets.cpp:4565–4581) + `InputTextReconcileUndoState` make the cut undoable.
  - Paste: byte filter keeping `b == '\n' || b >= 0x20` (UTF-8-safe; strips \r/controls/tabs — matches built-in behavior, whose DEL=127 filter applies only to keyboard input), `c.draft.replace(lo, hi-lo, pasted)` + reload + caret override to `lo + pasted.size()`. Only edits the draft; Enter still owns submission, so pasting never sends. Multiline Hungarian text preserves line breaks.
  - Unfocused composer (`GetInputTextState(promptId) == NULL`): set `focus = true` (one-shot, view.hpp:577–580) so state exists next frame (caret at 0). All st derefs guarded.
  - Selection/caret persist while the popup is open (right-click doesn't activate the composer: `user_clicked = hovered && io.MouseClicked[0]`, imgui_widgets.cpp:4557). Popup auto-positions at mouse; `CloseCurrentPopup()` after every action.
- Verified: `cmake --build build --config Release --target Helix` (+ forced recompile of the view.hpp TU) → builds clean under `/W4`, no warnings; `Helix.exe` produced. MenuItem 4-arg overload, GetInputTextState, stb undo fields, K_UNDO/K_REDO constants all confirmed in vendored headers/source.
- **UNTESTED** (manual GUI acceptance): right-click menu behavior in the running app requires driving the Win32 GUI; no desktop GUI automation available here. Compile-verified + source-verified only.
- Remaining UI-02 work: read-only chat-text menu → done, see part 2 entry below.

### 2026-12-31 — UI-02 part 2: read-only chat-text menu (implemented)
- Per user's clarified spec: per-message Copy buttons stay as-is; add mouse + keyboard text selection over chat messages and a right-click context menu with Copy (selection) and Copy All (whole transcript).
- Selection model (`ui/view.hpp`, View members): contiguous message-block range `selLo..selHi` (-1 = none). Switching chats clears the selection and cached hit rects (`chatRectChat` guard at top of `agent()`).
- Hit rects: per-message screen-y ranges captured in the "messages" loop (`msgRects`, rebuilt each frame from `GetCursorScreenPos()` before/after each block). Selected blocks render as a translucent accent band via the child window's own draw list — theme-aware, same RGB as `accent` with low alpha (dark `IM_COL32(183,166,255,50)`, light `IM_COL32(101,70,204,40)`, mirroring the existing `decFill` pattern).
- Mouse (inside the child, skipped while any popup is open): left press selects the clicked message and starts a drag; dragging extends the range (min/max of anchor and cursor hit); release finalizes; left-click in empty space clears; right-click release pre-selects the clicked message only when nothing is selected. Drag start additionally gated on `GetActiveID() == 0` so presses on in-message buttons (Copy/Artifact/To HU) aren't stolen.
- Menu: `BeginPopupContextWindow("chatctx")` inside the "messages" child — opens on right-button release, positioned at the mouse (imgui.cpp:11881–11893, `OpenMousePos`). Items: Select All (Ctrl+A) | Copy (selection; disabled when no selection) | Copy All (whole transcript); `CloseCurrentPopup()` after each action. Copy joins selected non-empty contents with blank lines via the `chatSelection()` helper (skips empty streaming placeholders).
- Keyboard (in `draw()`, gated on `GetActiveID() == 0 && !io.WantCaptureKeyboard && no popup open`): Ctrl+A selects all messages; Ctrl/Shift+Up/Down extend the range boundary (starting at first/last message when nothing is selected). The gating avoids conflicts with the composer (InputText owns Ctrl+A while active), the code editor (ImGuiColorTextEdit sets `io.WantCaptureKeyboard` when its window is focused), the existing global Ctrl+Shift+G/A and Ctrl+letter shortcuts, and Escape (reserved for cancel/find-close/approval).
- Verified: forced recompile of the view.hpp TU → builds clean under `/W4`, zero warnings; `build/ui/Release/Helix.exe` produced. `GetActiveID`, `GetMousePos`, `IsMouseReleased`, `BeginPopupContextWindow` confirmed in vendored headers/source; anchor/clear-on-chat-switch logic re-checked by reading the final code in context.
- **UNTESTED** (manual GUI acceptance): drag-selection, context menu, and shortcut behavior in the running app require driving the Win32 GUI; no desktop GUI automation available here. Compile-verified + source-verified only.
- UI-02 complete (both parts). Next roadmap task: IDE-01.

### 2026-12-31 — WS-01 (active workspace on Skills/Model/Think row)
- User asked to start with WS-01 (IDE-01..03 still PENDING, skipped by request).
- `ui/view.hpp`: new `workspaceChip()` in `composer()` between Think and EN/Send (never hides them). Shows folder name with ellipsis; icon-only when < 90 px; hidden if < 33 px. Hover tooltip = full path; click opens menu (name, full path, Open workspace..., New workspace...), disabled while a request runs.
- `workspaceLabel()`: "No project" when `root` is empty; `parent/name` when the folder name equals the HELIX home name but the path differs (same-name roots distinguishable).
- Switching uses existing `changeWorkspace()` -> updates `root`, the same value passed to the agent as tool root, so label and tool root change together. "New workspace" uses a `wsNewRequested` flag opened at top level in `newWorkspaceDialog()` to avoid ID-stack issues.
- Verified: `cmake --build build --config Release --target Helix` in the candy worktree -> builds clean, `Helix.exe` produced.
- **UNTESTED** (manual GUI): 4K/scaling, compact layouts, hover/click menu, workspace switch in running app (no GUI automation).

### 2026-12-31 — CFG-01 (rename settings page)
- `ui/settings.cpp`: `pages[]` entry "Agent Window" -> "Agent" (used for nav label, page heading and child id). No other "Agent Window" strings in ui/. Agent options live in the single shared `Preferences` (applied via `static_cast<Preferences&>(*this) = p`), so Agent and IDE both read them; no keys changed, so existing prefs are not reset.
- Verified: Release build clean. **UNTESTED**: visual check in the running app.

### 2026-12-31 — POL-01 (permission accuracy)
- `include/helix/guardrails.hpp`: new `effective_policy(can_edit)` table (tool, label, Disabled/Allowed/Approval, per-operation network statement) + `model_policy_text()`. Shell/build: no network (AppContainer); web_search: public HTTPS, allowed; download_file: approval, one HTTPS URL ≤ 64 MiB, no redirects; edits: allowed/disabled by workspace writability.
- Consumers from the same table: Guardrails page (`ui/settings.cpp`) lists each tool with state + network line; model system prompt (`src/core/agent_core.cpp`) uses `model_policy_text()` (previously omitted web/download and implied no network anywhere). Approval wording in `permission_manager.cpp` now states network per operation.
- Limitation: approval strings in `permission_manager.cpp` are still literals aligned with the table, not generated from it.
- Verified: Release build clean. **UNTESTED**: running a blocked shell request alongside a permitted search and a declined download (needs a loaded model + GUI).
- Stage 1 remaining: IDE-01, IDE-02, IDE-03.

### 2026-12-31 — CFG-02 (model discovery)
- `ui/preferences.hpp`: new `modelDirs` (provider id -> folder), persisted as extra `mdir <id> "<path>"` rows after the model rows (old readers skip them: context field doesn't parse). Existing settings load unchanged.
- `ui/settings.cpp` `backendPage()` (file-based providers): editable Model folder + Browse + Refresh, and a Model file dropdown filtered by the provider's file-filter extensions (depth ≤ 2, ≤ 400 files, permission-safe; duplicate names shown as relative paths). Folder seeded from the current valid model path when empty. Scan only lists files (runs when not typing / on Refresh); the model changes only on explicit dropdown/Browse selection, so a model outside the folder stays selected and a scan never unloads the active model (reload still happens only via Save as before). Missing folder -> message.
- Verified: Release build clean.
- **UNTESTED**: restart persistence, folder changes, busy backend, duplicate names, and visual layout (need running app).

### 2026-12-31 — CFG-03 (project profiles)
- `ui/preferences.hpp`: `CustomProfile {id "custom:N", name, instructions, actions}`; persisted as `cprof` rows (name/instructions escaped; old readers skip them). Built-ins HELIX-Engine / CoD1-GSC / General unchanged. `validateProfile` (name 1-48, no control chars, unique case-insensitive, not a built-in name; instructions 1-4000; actions ⊆ {build,test,check}). `resolveProfile` only keeps actions within that global set, so a profile cannot widen permissions (only action list is profile-controlled today; tool permissions remain global). Invalid rows are dropped on load; unknown/deleted/legacy `profile` value falls back to HELIX-Engine.
- `ui/state.hpp`: runtime resolves profiles via `request.resolveProfile` (custom or built-in).
- `ui/settings.cpp`: profile combo (built-ins + customs), New / Clone / Delete buttons, name + instructions + build-target checkboxes editor for custom profiles, built-ins read-only; inline validation error and Save disabled while any profile is invalid. Delete of the active profile switches to HELIX-Engine. Stable ids survive rename. Save pushes customs into `llm.request` and refreshes the live agent profile.
- Verified: Release build clean.
- **UNTESTED**: duplicate names, deleting active profile, restart, legacy settings fallback and UI layout (need running app).

### 2026-12-31 - IDE-01 (source editor input audit + Shift-click fix + editor menu)
- Audit (source-level, vendored ImGui 1.91.9b + ImGuiColorTextEdit):
  - Win32 routing standard: `ui/main.cpp` windowProc forwards messages normally; frame loop is NewFrame/Render; `WM_MOUSEHWHEEL` -> `MouseWheelH` handled by the vendored win32 backend (imgui_impl_win32.cpp:715), so the horizontal wheel works.
  - Focus model sound: clicking inside the editor child sets `HoveredWindow` to the child (`FindHoveredWindowEx` walks `g.Windows` newest-first, imgui.cpp:5832-5871), then `UpdateMouseMovingWindowEndFrame` -> `StartMouseMovingWindow` -> `FocusWindow(HoveredWindow)` -> `SetNavWindow(child)` + `SetActiveIdUsingAllKeyboardKeys()` (imgui.cpp:4937-4956, 5000-5039), satisfying the editor's `IsWindowFocused()` keyboard gate (TextEditor.cpp:704). Programmatic cursor moves also `SetWindowFocus()` (TextEditor.cpp:1112-1116).
  - Coordinate conversion correct on both axes: `ScreenPosToCoordinates` origin is `GetCursorScreenPos()` (TextEditor.cpp:323-326), which is scroll-adjusted on both axes (`DC.CursorPos = window->Pos - window->Scroll + local_pos`, imgui.cpp:10764, 10798-10820).
  - Hit regions clean: editor child rect `{left+8, findOpen?180:141}` size `{w-15, bodyH-(findOpen?215:176)}` (view.hpp editorView) - tab bar (y 54-96), path row (108), save/search buttons (100-132) and find bar (137-169) all sit above it; no overlap. Child uses `AlwaysHorizontalScrollbar`, so horizontal scrolling is always active.
  - Interaction checklist: click-to-place caret (TextEditor.cpp:831-841), double-click word select (813-826; Ctrl+click word, triple-click line), drag across lines (843-848), wheel scroll both axes - all present. **Defect: Shift+click was dead** - the entire mouse handler was gated on `if (!shift && !alt)` (786). Right-click did nothing (no menu existed).
- Fix 1 (`third_party/ImGuiColorTextEdit/TextEditor.cpp`, `HandleMouseInputs`): moved click/doubleClick/tripleClick detection out of the gate and added a Shift+click branch - extends the selection from the selection anchor (`mInteractiveStart`) to the clicked position, caret follows the click, via `SetSelection(..., SelectionMode::Normal)` (SetSelection normalizes order, 1427-1428); `mLastClick = -1.0f` so a shifted click can't seed a double/triple chain. Non-shift/non-alt behavior unchanged.
- Fix 2 (`ui/view.hpp`, `editorView()`): editor right-click menu. The editor's `Render()` owns its own child window, so `BeginPopupContextWindow` from the parent would capture the whole IDE view; instead a manual `OpenPopup("editorCtx")` gated on right-button release inside the editor rect (same rect expression as the Render call), then `BeginPopup`. Items mirror the UI-02 composer menu with the editor's own keyboard shortcuts: Undo (Ctrl+Z) | Redo (Ctrl+Y) | Cut (Ctrl+X) | Copy (Ctrl+C) | Paste (Ctrl+V) | Select All (Ctrl+A); `CloseCurrentPopup()` after each action. The editor ignores the right button, so caret and selection survive while the menu is open. Gating: Undo/Redo via `CanUndo()/CanRedo()` (false when read-only), Cut requires `!IsReadOnly() && HasSelection()`, Paste requires `!IsReadOnly()` + non-empty clipboard, Copy/Select All always enabled. Read-only tabs therefore allow selection/copy with no writes - matches the library's own read-only handling (`Paste` early-returns, 1955-1956; `Cut` falls back to `Copy`, 1930-1933; typing gated, 764).
- Monitor open + horizontal scrolling: the editor rect expression uses the same `bodyH` as layout and drawing (monitor shrinks `bodyH`), so hit regions always match the rendered child; horizontal wheel + `AlwaysHorizontalScrollbar` + scroll-adjusted coordinate conversion verified at source level.
- Verified: `cmake --build build --config Release --target Helix` builds clean under `/W4`, zero warnings (one iteration: `IMGUI_DEFINE_MATH_OPERATORS` is not defined in this build, so `ImVec2 + ImVec2` failed to compile - replaced with a component-wise rect test). `TextEditor.obj` and `Helix.exe` timestamps confirm both TUs recompiled and the exe regenerated.
- **UNTESTED** (manual GUI acceptance): click / double-click / Shift+click / drag / right-click-menu behavior in the running app requires driving the Win32 GUI; no desktop GUI automation available here. Compile-verified + source-verified only.
- IDE-01 complete. Next roadmap task: IDE-02.

### 2026-12-31 — IDE-02 (large-file support in the IDE)
- Roadmap spec (line 28): replace the 1 MiB gate; check size + encoding; load asynchronously; limit highlighting or page very large files; label any read-only fallback; verify 1 MiB+1 byte and 5 MiB UTF-8 files open/edit/save/reopen, a 100 MiB log, one very long line, cancellation, binary rejection, and unchanged CRLF/BOM; keep attachment/model/Artifact limits independent.
- Size tiers (new constants in `ui/state.hpp`): `IDE_EDIT_MAX` 8 MiB (editable via TextEditor), `IDE_VIEW_MAX` 256 MiB (hard reject up front), `IDE_LONG_LINE_MAX` 16 KiB (any longer line ⇒ paged read-only regardless of size — guards the line-indexed editable path), `IDE_HL_MAX` 2 MiB (colorizer forced off above, "No highlighting" caption), `IDE_MAX_LINES` 20,000,000 (bounds index memory). The old 1 MiB open-gate is gone.
- Async load (`ui/state.hpp`): `open()` does only sync pre-checks (already-open tab, same-path in-flight guard, `file_size`/regular-file, 256 MiB reject) then spawns `std::async(loadFile(path, cancel))` and switches to the IDE pane immediately — a loading banner shows while reading. Worker: chunked 1 MiB reads with cancel checks between chunks; early NUL rejection ("is binary, not text"); strict UTF-8 validation (`validUtf8()` — hand-rolled, matches `MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS)` semantics incl. overlongs, surrogates, >U+10FFFF); line-start index (`vector<int>` offsets into the bytes, BOM included) + longest display line (a CRLF pair's display length excludes the CR); cancel checked every 0x40000 index pushes. `Document` is constructed on the worker. UI picks results up in `pollLoads()` (called next to `pollTools()` in `draw()`), mirroring the proven `wait_for(0s)` pattern; errors ⇒ `MessageBoxW`, cancellation ⇒ silent drop.
- Cancellation: per-load `shared_ptr<atomic_bool>` (ownership keeps a retiring worker's reference alive); Cancel button in the loading banner. One load at a time: `open()` retires any in-flight load (set cancel, move future to `drain`) — retired futures are only destroyed once ready, because a non-ready `std::async` future's destructor blocks. `~State()` signals every in-flight read then waits on loading + drain futures before members are destroyed.
- Paged read-only viewer (`ui/view.hpp` `pagedView()`, used when `size > IDE_EDIT_MAX || maxLine > IDE_LONG_LINE_MAX`): custom draw-list renderer instead of TextEditor — child window `"##paged"+path` (per-doc scroll memory), visible lines only via `AddText` with the editor Consolas font, line-number gutter, horizontal scroll by slicing from `GetScrollX()` (tabs expanded), height/width reserved with the proven `SetCursorPos` + `Dummy` scroll-invariant pattern. Top-row labels "Lines X-Y of N" + "Read-only (paged)". BOM stripped on line 0 and trailing CR/LF stripped per line for display only — never written, so CRLF/BOM survive on disk untouched (paged docs never save). Paged docs get no Save/Find buttons and no right-click menu; `dirty` guarded with `!d.paged`.
- `Document` changes (`ui/state.hpp`): new `paged`, `lineStarts`, `maxLine` members; constructor gained defaulted params `(paged=false, starts={}, longest=0)` so existing 2-arg call sites (archived docs in `ui/tools_panel.cpp`) keep working; paged mode skips `SetText` and applies `SetReadOnly(true)`; `reloadIfClean()` early-returns for paged docs. Editable docs keep the existing save() BOM/CRLF heuristic unchanged.
- Highlighting cap: above 2 MiB the colorizer is forced off (`SetColorizerEnable(syntax && !noHl)`) with a "No highlighting" caption — the roadmap's "limit highlighting or use a paged view".
- Independence preserved: composer attachment limit (48 KB), image attachment limit (16 MB) and the Artifact 1 MiB limit (`ui/artifact.cpp`) untouched — the IDE open path no longer shares any limit with them.
- Incidental fix — pre-existing link break from an earlier interrupted run: `ui/local_process.cpp` had been switched to call `local::translateNative` (WIP LANG-04 native translator) whose `ui/translator.cpp` was never added to `ui/CMakeLists.txt` and whose deps (ONNX Runtime, SentencePiece) are absent from the repo, so the tree had been link-broken (`LNK2001 translateNative`). Restored the committed `translate()` (`git checkout -- ui/local_process.cpp`); `translator.cpp/hpp` left untouched as untracked WIP for a future LANG-04 session.
- Verified: `cmake --build build --config Release --target Helix` → `build/ui/Release/Helix.exe`; forced recompile of the view.hpp/state.hpp TU clean under `/W4`, zero warnings. Source-verified against vendored ImGui 1.91.9b behavior (scroll-invariant reserve, popup gating, draw-list text).
- **UNTESTED** (manual GUI acceptance): the roadmap's acceptance checks — open/edit/save/reopen a 1 MiB+1 byte and a 5 MiB UTF-8 file, a 100 MiB log, a single very long line, cancellation, binary rejection, unchanged CRLF/BOM — all require driving the running app; no desktop GUI automation available here. Compile-verified + source-verified only.
- IDE-02 complete. Next roadmap task: IDE-03.

### 2026-12-31 — IDE-03 (image viewer document type)
- Roadmap spec (line 29): image doc type alongside text docs; open supported images from tree + picker in independent IDE tabs; reuse safe decoding/texture management from Artifact; fit, actual size, zoom, pan, dimensions, reload; no text edits or Save; two images beside an unsaved source file with tab switch/close and texture release; useful errors for corrupt/oversized; Artifact stays for model output.
- Shared decoder (`ui/image_store.hpp/.cpp`, new): moved Artifact's WIC decoder + `PicCache` verbatim out of `artifact.cpp` into one unit — same format whitelist (PNG/JPEG/BMP/GIF via WIC container format), same limits (16384 px per side, 64 MP, 4096-px downscale, pixel budget), same LRU texture cache (16 M pixels, keyed by path+size+mtime), same error strings. `artifact.cpp` now delegates through a small adapter (specific decoder errors propagate; generic failures keep each caller's own fallback wording — byte-identical behavior), and `Artifact::releaseCache()` → `imgstore::clear()` (still called from `main.cpp` before shutdown, outside any frame — the texture.hpp contract). One decoder, one cache, two consumers; UI-thread-only as before.
- Image doc type (`ui/state.hpp`): `Document` gained `image`, `imgstore::Image img`, `zoom` (0 = fit); `reloadIfClean()` skips image docs. `isImageFile()` (case-insensitive .png/.jpg/.jpeg/.bmp/.gif — the WIC whitelist) + `IDE_IMAGE_MAX` (32 MiB, same as Artifact) + `IDE_IMAGE_PIXELS` (16 M) constants. `open()` branches before the text path: regular-file + size pre-checks, then synchronous `imgstore::decode` (texture uploads are UI-only, so no worker — images are capped and fast, and Artifact already decodes synchronously). Failures still open a tab showing the decoder's own error + Reload (mirrors Artifact's inline error, no modal). Both entry points converge here: the tree calls `open(f)` for every file, and the picker goes `openLocal()` → `open()`; the default `pick()` filter gained an "Images" group so the IDE picker advertises them.
- Viewer (`ui/view.hpp` `imageView()`): top row = path, "W × H · NN%" dimensions/zoom label, Fit / − / 1:1 / + controls (same semantics as Artifact's standalone preview, 0.005×–4× range, ×/÷1.25 steps) and a Reload button (re-decodes; cache hit makes an unchanged file instant; resets zoom to fit). Body child `"##img"+path` with horizontal scrollbar: centered when the image fits, top-left when it scrolls (`ui::Image` reserves the scaled area itself — scroll-invariant); drag inside the image pans (anchor + scroll-offset capture, release ends; only starts when an axis overflows), wheel/scrollbars pan too. Error state shows the decoder message (`TextUnformatted`, wrap-limited) + "Fix the file, then use Reload." No Save/Find/context-menu/text-edit path runs for image tabs (`editorView()` branches before the editor code; Ctrl+S no-ops since image docs are never dirty; `attachDoc()` on an image tab attaches the picture via `attachImage()` instead of empty text).
- Texture release: tab close erases the `Document` → releases its `shared_ptr<Texture>`; the cache holds at most 16 M pixels LRU and `imgstore::clear()` frees everything at shutdown (`Artifact::releaseCache` path). `Texture`'s virtual destructor frees the GPU resource on last release; `docs.clear()` on workspace switch releases tab-held textures the same way.
- Verified: `cmake --build build --config Release --target Helix` → all TUs (incl. new `image_store.cpp`) compile clean under `/W4`, zero warnings, `Helix.exe` produced. One build iteration: `SHCreateMemStream` lives in `Shlwapi.h` (artifact.cpp got it via view.hpp's include chain) — added the explicit include. Source-verified against the vendored ImGui 1.91.9b API (`SmallButton`, `Image`, `TextUnformatted`, `SetScrollX/Y`, drag flags) and the Artifact preview patterns.
- **UNTESTED** (manual GUI acceptance): the roadmap checks — opening two images beside an unsaved source file, switching/closing tabs, texture release, corrupt/oversized errors, pan/zoom behavior — require driving the running app; no desktop GUI automation available here. Compile-verified + source-verified only.
- IDE-03 complete. Stage 1 (UI-01, UI-02, IDE-01, IDE-02, IDE-03) is done. Next roadmap task: stage 2 (CFG-02/CFG-03 already done; LANG-04 native translation next).

### 2026-12-31 — LANG-04 (in-process native C++ translator)
- Roadmap spec (line 51): replace the per-request Python process with an in-process C++ translator shared by draft/chat/IDE previews — ONNX Runtime C++ + SentencePiece C++ on CPU with the existing HU↔EN OPUS-MT INT8 weights; inference off the UI thread; lazy per-direction session load + reuse; both directions verified against the Python fixtures (numbers, code fences, paths, URLs, JSON preserved); cold/warm latency + peak memory measured; original text kept on failure or cancellation.
- Vendored deps (`third_party/runtime/`, gitignored binaries, tracked License.txt + hashed MANIFEST.txt): ONNX Runtime 1.27.0 official `onnxruntime-win-x64-1.27.0.zip` (zip SHA256 `C5C81710938E68079FF1A192B04897FAABE4B43830D48F39F27ECD4E16138BFC` in MANIFEST) extracted to `onnxruntime/` (15 headers, `onnxruntime.dll` + import lib). SentencePiece 0.2.1 built via one-time vcpkg `x64-windows-static` (static `/MT`, matching Helix; pulls protobuf 7.37.1 + abseil 20260817.0 + utf8-range 7.36.2) and vendored to `sentencepiece/` (593 headers, 98 libs). A self-contained tokenizer codec was ruled out: the .spm carries the 237 KB `nmt_nfkc` charsmap, so real SentencePiece C++ is required. `.gitignore` excludes the vendored `include/`+`lib/` trees; restoration steps in `third_party/THIRD_PARTY.txt` + each MANIFEST header.
- Core (`ui/translator.cpp/.hpp`): spm pieces (unigram, 32 000, `▁`) mapped through vocab.json (62 522 ids) to ONNX ids — the same pairing the working Python reference uses — then greedy INT8 encoder/decoder decode; per-direction models loaded lazily and cached (session reuse); a global gate mutex serializes inference; `translationDir()` honors `HELIX_TRANSLATION_DIR` else walks ≤4 levels up from the exe for a `translation/` dir containing both `hu-en` and `en-hu` (finds `build/translation/`). Safety: >8192 bytes, `{}`-only, code-fence lines and non-whitelist lines pass through verbatim; digit-run mismatch, `<unk>`, >160 pieces or cancel ⇒ original text returned; en-hu "all tests passed" maps to the fixed `Minden teszt sikeresen lefutott.`; `releaseTranslators()` + `translatorStats()` exposed.
- Wiring: `ui/local_process.cpp` `translate()` routes native → Python (`#elif HELIX_TRANSLATOR_PYTHON`, kept until LANG-05 removes it) → helpful throw; `ui/CMakeLists.txt` detects both dep trees (`HELIX_NATIVE_TRANSLATOR` defined only when present), `helix_translation_deps()` links ORT + the spm/absl/protobuf closure (core set double-listed to break static-link cycles) and POST_BUILD-copies `onnxruntime.dll` next to each exe. New `helix_translator_test` target from `tests/translator_smoke.cpp` (mirrors `dev/translation/smoke.py`: 3 samples/direction printed raw, literal asserts, cancel-keeps-original, cold/median/peak stats via `GetProcessMemoryInfo`, exit 1 on any FAIL).
- Incidental fixes while integrating: spm 0.2.1 API differences (`Status::ok()`, `Encode(string_view*)`, `Decode` — no `DecodePieces`); C4458 shadowed `start`→`started`; C4996 `_wgetenv`→`_wgetenv_s`.
- Verified: Release build of `Helix` + `helix_translator_test` under `/W4` — zero warnings, zero errors; `helix_artifact_test` + `helix_tools_test` also relink clean (the shared `configure_ui` deps break nothing). Fixture parity: harness run in both directions, exit 0 each; all 6 translations **byte-identical** to live `smoke.py` output (captured through Python subprocess, not shell redirection — PowerShell's codepage re-encoding corrupted an earlier ref capture, discarded); all 7 protected literals (numbers, code fence, paths, URL, JSON) verbatim; cancellation keeps the original. Measurements (native vs Python, same machine): cold 628/681 vs 769/812 ms, warm median 103/116 vs 110/115 ms, peak 372 vs ~528 MiB — native wins cold start and uses ~30% less memory (no interpreter); inference runs off the UI thread as before (`std::async` at the `ui/view.hpp` call sites, future polled in `draw()`).
- **UNTESTED** (manual GUI acceptance): the roadmap's UI checks — live translation in draft/chat/IDE preview, onnxruntime.dll shipping next to the packaged exe — require the running app; no desktop GUI automation available. Build-verified + fixture-verified only.
- LANG-04 complete. Next roadmap task: LANG-01 (persistent translation switch; wire the unused `cancel` parameter of `translateNative` at the `ui/view.hpp` call sites).

### TOOL-02 - precision reads (Codex)

- Resume with start=next_start and skip_bytes. For mode=tail use lines (default 20) or bytes, then pass the returned exclusive before cursor for older data.
- Isolated MSVC Release passed helix_read_tools_test, helix_skills_test and helix_guardrails_test (46/46 in a writable temp workspace). Running guardrails from the protected user-profile checkout fails its writable-workspace assumption. No changes to the shared build.


### LANG-01 and LANG-05 — native integration

- Release linked successfully after completing missing models.lib and helix_backend_basalt.lib. All 53 pre-existing Basalt libraries retained their timestamps.
- Both language packs verified against pinned upstream revisions. CMake offline install, SHA-256 rejection and online repair passed. Runtime licenses packaged. Helix imports onnxruntime.dll. No Python helper in Release. MCP unchanged.
- Release preferences 6/6 and helix_tools_test --translate passed. Native tests with System32-only PATH passed HU to EN, EN to HU, missing files and corrupt ONNX. All 42 comparison fixtures passed, including lifecycle checks on the actual UI state class.
- UNTESTED: interactive GUI acceptance and a clean, disconnected Windows VM without Python installed.

### LANG-02 — interface language

- Settings → General → Interface language stores en or hu on Save. English is the default for legacy files and unsupported codes. The preview switch and model prompts are independent.
- Added 58 paired keys covering the General page, settings navigation, selected workspace and chat controls, editing menus and formatted labels. Add HELIX_TEXT entries to ui/i18n/en.inc and hu.inc. Use numbered fields such as {0} and {1}. Leave stable IDs, paths, commands, profiles and prompts outside the catalogs.
- Release Helix built incrementally with project references disabled. Preferences passed 12/12. MSVC rejected both a missing Hungarian key and mismatched placeholder counts in isolated catalog copies.
- UNTESTED: interactive language switching, Hungarian font rendering, clipping and layout at different desktop scales, draft and selection retention during live switching. Remaining translations and visual checks belong to LANG-03.

### LANG-03 — English and Hungarian coverage

- 439 paired UTF-8 keys for navigation, Agent and IDE controls, dialogs, Settings, approvals, Git, archive and artifact panels, monitor labels, common tool errors and a basic About page. UI-04 still owns complete credits, build metadata and copyable diagnostics.
- The display layer translates known error messages and approval headings. Raw commands, URL and path payloads, user content, provider values, model prompts and protocol identifiers stay unchanged. Unknown third-party diagnostics and raw logs retain their original wording.
- Incremental Release Helix built without rebuilding Basalt. Preferences and localization tests passed 22/22, including accent preservation, singular/plural forms, approval payload integrity, filename preservation and fallback behavior. Catalog compilation checks numbered and printf fields.
- UNTESTED: interactive desktop language switches, draft and selection retention during active work, glyph rendering, clipping, truncation and long labels across DPI scales. Package-level About acceptance remains with UI-04.

### DATA-01 to DATA-04 — conversation storage and recovery

- Incremental Release build passed. History tests passed on synthetic fixtures and isolated copies of all three local legacy histories. Originals remain unchanged. Preferences passed 22/22. Skill tests reported zero failures.
- Covered interrupted migration and restart, duplicate titles, empty histories, index reconstruction, cancellation, retry and tool order, two rapid snapshots, export without overwrite, branch isolation, broken attachment, write failure and reconstruction of recorded inputs.
- UNTESTED: physical disk exhaustion, process termination during the final rename, interactive desktop actions, high-volume performance, live model regeneration and concurrent Helix instances. No automatic replay of tools or external effects.

### 2026-12-31 — UI-03 (translation preview dialog rework)
- Roadmap spec (line 44): rework the translation preview with the main dialog typography, spacing, colors, focus and button styles; size it to the viewport, wrap long text, keep actions visible; check both themes, narrow windows, Escape, keyboard navigation, loading, failure and a draft edited while the preview runs.
- Committed state re-verified after the worktree move to `F:\HELIX\TOOL\.worktrees\candy`: fresh CMake configure (stale C:-path build cache purged, `build/translation/` fixtures kept, native translator auto-detected); Release build of Helix + helix_prefs_test + helix_translator_test with zero warnings in project TUs; preferences 22/22; translator exit 0 in both directions (hu-en cold 733 / median 117 ms, en-hu cold 695 / median 118 ms, peak ~372 MiB, Hungarian accents intact); `--expect-missing` and `--expect-corrupt` regressions exit 0 (empty dir, and valid aux files + garbage ONNX, steered via `HELIX_TRANSLATION_DIR`).
- Rework (`ui/view.hpp`, composer draft-preview modal — the only translation dialog; the inline chat preview stays message-flow text and is unchanged):
  - `WindowPadding {18,16}` pushed around the modal, same as `approvalModal()` (the theme's global padding is {0,0}).
  - Result child `draft-result` resized from the fixed {460,180} to the viewport-relative `{min(600, display.x*.8), min(260, display.y*.45)}` — the approval dialog's own expression. Text wraps at the child width and scrolls inside it, so a long or growing result never pushes the actions away.
  - `Spacing → Separator → Spacing` between result and actions; buttons changed from auto-width to fixed 32 px height with widths computed from the current UI language's label (`max(150, width(body, label) + 28)`), so Hungarian ("Eredeti megtartása", "Angol változat") cannot clip.
  - Unchanged by design: Escape closes the modal (draft kept), Tab navigation (keyboard nav is enabled app-wide), the loading ("Translating on CPU...") and failure (`i18n::diagnostic`) states, the "Use English draft" disable guard when the draft is edited mid-preview, and theme colors (`TextDisabled` + style). No new catalog keys were needed.
- Verified: incremental Release rebuild of Helix → exit 0, zero project-TU warnings, `build/ui/Release/Helix.exe` regenerated.
- **UNTESTED** (manual GUI acceptance): the visual checks — dialog at 4K and 150/200 % scaling, narrow restored window, both themes, live Escape/Tab behavior, loading, failure and draft-edited-mid-preview — require driving the running Win32 app; no desktop GUI automation available here. Compile-verified + source-verified only.
- UI-03 complete. Next roadmap task: UI-04 (About and credits).

### 2026-12-31 — UI-04 (About and credits)
- Roadmap spec (line 45): About with description, version, build revision and copyable diagnostics without personal paths; credits generated from `third_party/THIRD_PARTY.txt`, manifests and shipped components with authors, links, licenses and accessible notices for Basalt, Dear ImGui, ImGuiColorTextEdit, libgit2, FFmpeg, 7-Zip and other distributed dependencies; verify against a clean Release package.
- Version + build revision: `ui/git_stamp.cmake` (mirrors basalt's `git_stamp.cmake`) writes `build/stamp/helix_build.h` with `HELIX_VERSION` (from `project(helix_tool VERSION 0.1.0)`), the 10-char commit and a tracked-files dirty flag; the `helix_build_stamp` target refreshes it on every build (rewritten only on change, so no spurious recompiles) plus once at configure time. The About page shows "Helix 0.1.0" and "build <sha>, <clean/local changes>, Release" (Release/Debug from `NDEBUG`); it correctly reports dirty while the worktree has uncommitted changes.
- Credits: `ui/credits.hpp` — 8-component table (Basalt, Dear ImGui + Win32/Vulkan example, ImGuiColorTextEdit incl. the local Shift+click patch, libgit2, FFmpeg 8.0, 7-Zip 24.09, ONNX Runtime 1.27.0, SentencePiece 0.2.1 + its static protobuf/abseil/utf8-range), generated from THIRD_PARTY.txt, the runtime MANIFEST.txt files, libgit2's COPYING and the licenses/ folder actually shipped next to the exe. **libgit2 was missing from THIRD_PARTY.txt** — added (1.9.8, GPL-2.0 with linking exception, full text ships as libgit2-COPYING.txt).
- Drift guard: `ui/credits_check.cmake` (inside `helix_build_stamp`) hashes THIRD_PARTY.txt + the four manifests + libgit2's COPYING and compares with the hash recorded in credits.hpp; a stale table warns every build with the current hash (verified: silent in sync, warns when tampered; CMake hash output is lowercase, normalized to uppercase). Warning, not basalt flag_table's FATAL_ERROR: credits are informational UI content, not runtime correctness.
- Diagnostics: "Copy diagnostics" button → `ImGui::SetClipboardText` (the vendored imgui 1.91.9b Win32 default implementation writes CF_UNICODETEXT through the real clipboard API — no backend hook needed). Content: version, commit + dirty state, build configuration, Dear ImGui version, UI language, translator built-in state, platform — no paths, workspace names or file contents; a hint under the button states this in both UI languages. Four new catalog keys (UiBuildClean, UiBuildDirty, UiCopyDiagnostics, UiDiagnosticsScope) in EN + HU, compile-time checked.
- About page: version/build line → description → separator → diagnostics button + scope hint → credits (name; author · license · link; notice per component) → shipped-files pointer (existing AboutFiles). Button width computed from the current UI language's label, same anti-clipping pattern as UI-03.
- Verified: Release build of Helix → exit 0, zero project-TU warnings; helix_artifact_test + helix_tools_test (also compile settings.cpp via configure_ui) → exit 0; stamp header correct (0.1.0 / 536fdaf407 / dirty 1 pre-commit); credits check silent in-build; Release package next to Helix.exe confirmed: THIRD_PARTY.txt (now with libgit2), libgit2-COPYING.txt, licenses/onnxruntime + licenses/sentencepiece notices, ffmpeg/, 7zip/, onnxruntime.dll.
- **UNTESTED** (manual GUI acceptance): rendering of the new About page in both themes and at DPI scales, live clipboard content, credits legibility in the narrow settings child — require driving the running Win32 app; no desktop GUI automation available here. Compile-verified + source-verified + package-inventory-verified only.
- UI-04 complete. Next roadmap task: WS-02.
