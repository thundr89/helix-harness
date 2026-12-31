# Tool capability audit (TOOL-01)

Audited at branch `candy`, HEAD `9ce39ce` (WS-02). Method: full source read of every tool
schema, implementation, permission, guard and UI-only surface; no runtime execution beyond
the existing headless test targets. Line references are `file:line` at this commit.

Roadmap requirement: inventory schema, implementation, limits, permission checks,
cancellation, logging and failure behavior for every tool; record gaps with reproduction
cases; cover model-visible and UI-only capabilities; confirm MCP delegation stays
read-only.

## 1. Effective permission model

One policy table drives the Guardrails page, the model's system prompt and the approval
wording: `guardrails::effective_policy()` (`include/helix/guardrails.hpp:27-41`, POL-01).
Six rows cover eight tools (read tools share one row). When the workspace is not
writable, all four write-capable tools are `Disabled`; `read_lines`, `list_dir`,
`search_code` and `web_search` stay `Allowed` regardless.

Enforcement points:

- Workspace-level schema filter: non-writable workspaces lose `download_file`,
  `edit_block`, `run_cmd`, `helix_action` from the model's tool list
  (`src/core/agent_core.cpp:41-47`).
- Per-turn filter: `local_read_only` budgets keep only the three local read tools;
  `download_file` is dropped without an approval callback; `run_cmd`/`helix_action`
  are dropped without approval plumbing or when `ShellTools::available()` is false
  (`src/core/agent_core.cpp:114-123`). A call to a schema-stripped tool mid-turn gets
  `Guardrails: tool unavailable for this workspace` (`src/core/agent_core.cpp:355-357`).
- Per-call check: `PermissionManager::check_tool()`
  (`src/core/permission_manager.cpp:74-164`):
  - read tools: path resolved through `resolve_workspace_path()` (NUL rejected,
    relative joined to workspace root, must be inside workspace or temp storage,
    `src/core/permission_manager.cpp:52-72`) then `Allow` (lines 78-92). A missing or
    empty `path` silently resolves to the workspace root (lines 79-84).
  - `download_file`: valid URL + resolved path inside a writable workspace + target
    must not exist, else deny; otherwise `RequireApproval` (lines 95-107).
  - `edit_block`: resolvable + writable path → `Allow` with snapshot (lines 108-125).
    No approval prompt by design.
  - `run_cmd`/`helix_action`: `ShellTools::invalid()` first, availability second,
    profile allow-list for build actions (`allowed_helix_actions`, lines 137-144),
    then `RequireApproval` with command text (lines 145-151).
  - `web_search`: `Allow`, no filesystem access (lines 154-159).
  - unknown tool: `Deny` (lines 161-163).
- Approval flow: `RequireApproval` calls `cb.on_approval_request`; no callback or a
  rejection yields `approval_rejected: <reason>` tool output
  (`src/core/agent_core.cpp:373-382`).

## 2. Model-visible tools

Schemas are canonical in `src/core/tool_schema.cpp:375-459` (name, description, output
budget, typed parameters with min/max/enum). Validation is a strict JSON walk with
`additionalProperties:false`, type/range checks, and cross-field rules for `read_lines`
(mode=tail exclusivity, `end >= start`, `src/core/tool_schema.cpp:586-608`).

Per-step execution limits (`src/core/agent_core.cpp:339-357`): max 8 calls per step;
a step may contain at most one modifying action, and it must be the first call; wall-clock
expiry (`budget.max_wall_seconds`) skips remaining calls; cancellation
(`cancel_requested_`, set by `AgentCore::cancel_active()`, lines 85-91) skips them too.
Every requested call always receives a result row (`Skipped: ...` rows, lines 347-350).

### read_lines

- Schema: `path` (required), `start`/`end` (1-based, inclusive), `mode` =
  lines|outline|tail, `skip_bytes`, `lines` 1..200 (tail), `bytes` 1..1048576 (tail),
  `before` (tail). Output budget 2000 tokens (`tool_schema.cpp:377-391`).
- Implementation: `src/core/read_tools.cpp`; page capped at 200 lines; output limit =
  matched spec budget or 1000 (`agent_core.cpp:394-396`).
- Permission: `Allow` after workspace containment check. Failure: validation error,
  permission denial, or bounded read output. No network, no cancellation surface
  needed (bounded work).

### list_dir

- Schema: optional `path` (default root), `depth` 1..5. Implementation default depth
  is 2 (`read_tools.cpp:337-339`), ignored dirs skipped (list at `read_tools.cpp:15`).
  Output notes the actual depth used (`read_tools.cpp:365`).
- Permission/cancellation/logging: same as read_lines.

### search_code

- Schema: required `query` (literal substring, not regex), optional `path`,
  `max_results` 1..100. Implementation default is 30, not stated in the schema
  (`read_tools.cpp:270-272`); result footer reports the cap used
  (`read_tools.cpp:326`). Binary files skipped.
- Permission/cancellation/logging: same as read_lines.

### edit_block

- Schema: `path`, `target`, `replacement` all required. Budget 500.
- Implementation (`src/core/edit_tools.cpp`): counts occurrences of `target`; more than
  one → ambiguous-match error (lines 61-80). Write goes through
  `SnapshotManager::record_and_write_atomic()` with the pre-write hash
  (`edit_tools.cpp:94`): hash mismatch aborts (`snapshot_manager.cpp:211-216`), write
  is atomic (exclusive temp + `MoveFileExW` replace/write-through,
  `snapshot_manager.cpp:110-182`), first-write original bytes are kept for undo
  (lines 223-241). Undo: `AgentCore::undo_last_turn()` →
  `rollback_transaction()` restores in reverse order, skips files changed or deleted
  externally since the agent wrote them (conflict report), removes agent-created files,
  marks the transaction rolled back only when conflict-free
  (`snapshot_manager.cpp:244-334`).
- Permission: `Allow` when writable, no approval. Cancellation: not applicable
  (single bounded write). Logging: transaction id lands in the trace record (`tx_id`).

### download_file

- Schema: `url`, `path` required; approval required. Budget 300.
- Permission: HTTPS-only URL without credentials/fragments (`WebTools::valid_url`,
  `web_tools.cpp:386`), destination must be a new file inside the writable workspace.
- Implementation (`web_tools.cpp`): DNS result filtered to public IPv4 (SSRF blocklist
  for loopback/link-local/private ranges, lines 426-430); size cap 64 MiB (line 360);
  written to `.<name>.part` then `MoveFileExW(..., MOVEFILE_WRITE_THROUGH)`
  (lines 440-449); no redirects, no execution. Deadline = turn wall-clock end
  (`agent_core.cpp:398-403`); cancellation flag passed through.
- Failure: unsafe URL/destination, oversized body, network error → tool error row.

### web_search

- Schema: `query` required, `max_results` 1..10 (default 8, stated). Budget 1200.
- Permission: `Allow` (public HTTPS to search providers only, no file access).
- Implementation (`web_tools.cpp`): query ≤ 512 bytes, CR/LF/NUL rejected
  (lines 470-471). Provider chain: Brave when `HELIX_BRAVE_SEARCH_KEY` is set
  (line 478) → DuckDuckGo lite (line 493) → English Wikipedia API (line 504).
  Provider failures (202/403/429/anomaly) start a cooldown before that provider is
  retried (line 491 and surrounding state). Turn deadline and cancellation honored
  (`agent_core.cpp:404-409`).
- Failure: all providers unavailable → error row mentioning cooldown; results are
  returned as untrusted evidence text.

### run_cmd

- Schema: `cmd` required, `timeout_s` 1..300. Budget 1500. Approval required.
- Implementation (`src/core/shell_tools.cpp`): workspace snapshotted into a temp
  AppContainer copy; snapshot limits 40 000 entries / depth 64 / 512 MiB
  (lines 302-303, 312, 340) with a secret-file skip list; AppContainer SDDL grants no
  network (`S:(ML;OICI;NW;;;LW)`); child runs inside a job object (process/memory
  caps, kill-on-close); default timeout 60 s, request honored when valid
  (lines 625-627); output capped at 1 MiB with head-25%/tail-75% truncation; model
  control-token sequences escaped before returning.
- Extra denials: `powershell`/`pwsh` as the program are denied
  (`agent_core.cpp:363-366`); a program already confirmed missing in this session is
  denied without rerun (`agent_core.cpp:353-354`); when PowerShell is preferred and
  available, the schema description and approval wording switch accordingly
  (`agent_core.cpp:125-140`, `367-371`).
- Failure: invalid command, snapshot limit, timeout, crash → error row; the temporary
  copy is discarded after every call.

### helix_action

- Schema: `action` = build|test|check required, optional `target`,
  `export_artifacts`. Budget 2000. Approval required.
- Permission: action must be in the profile's `allowed_helix_actions`
  (`permission_manager.cpp:137-144`; all builtin profiles allow build/test/check,
  `permission_manager.cpp:11-42`).
- Implementation: same AppContainer pipeline; CMake Release configure+build, CTest for
  `test`; hard cap 600 s for builds (`shell_tools.cpp:625`); `export_artifacts=true`
  copies built `.exe`/`.dll`/`.lib` to `.helix_sandbox_out` on success.
- Failure: configure/build errors, timeout, snapshot limits → error row.

## 3. Cross-cutting machinery

### Loop guard (`src/core/loop_guard.cpp`)

Reset per turn (`reset_turn()`, lines 7-13). Four detectors:

1. Stream repetition: three adjacent identical spans (≥ 36 chars, containing
   alphanumeric content) inside a 1200-char window → `stream_repetition_loop`
   (lines 19-40).
2. Identical tool call on unchanged state: `tool|args|state_hash` seen twice →
   blocked with `identical_tool_call_unchanged_state` (lines 42-51); the state hash
   is the current hash of the call's target file, computed before dispatch
   (`agent_core.cpp:384-393`).
3. File oscillation A→B→A across ≥ 3 snapshots → `file_state_oscillation_ABA`
   (lines 53-70).
4. Same command-error signature twice in a row → `repeated_build_or_cmd_error`
   (lines 72-84). Triggering sets `loop_reason` and the remaining calls of the step
   are skipped (`agent_core.cpp:347`, `390-393`).

### Trace logger (`src/core/trace_logger.cpp`)

One JSON line per turn appended to `<log root>/.helix_traces/session.jsonl`
(`agent_core.cpp:31`). Fields: schema version, UTC timestamp, profile, user prompt,
final text, stop/loop/finish reasons, thinking flags, token metrics (prompt, reused,
generated, TPS, min free VRAM), steps, tool-call count, tool-event strings, snapshot
transaction id (lines 59-108). Refuses to write when the parent path is not writable
(lines 61-64). **Delegated (`local_read_only`) turns are not traced**
(`agent_core.cpp:160`) and skills are not expanded for them either
(`agent_core.cpp:165`).

### Snapshot manager (`src/core/snapshot_manager.cpp`)

In-process SHA-256 (lines 38-91), atomic writes with guardrails check (110-182),
transaction bookkeeping with pre-write hash verification (192-242), reverse-order
rollback that preserves external changes (244-324). Original file bytes are held in
memory for the lifetime of the transaction.

### Skills (`src/core/skills.cpp`)

Not a model tool: `$name` prefixes in the user prompt expand skill bodies into that
turn only. Scanned roots: six workspace dirs (`.helix/skills`, `.agents/skills`,
`.codex/skills`, `.opencode/skills`, `.claude/skills`, `skills`) and six home dirs
(lines 155-160). Workspace skills must resolve inside the canonical workspace
(lines 117, 127, 201-204). Only `name:`/`description:` header fields are parsed, YAML
directives never execute (lines 65-93); names are charset-validated (lines 27-30).
Bodies capped at 64 KiB individually and combined (lines 207-226); `<|` sequences
escaped (lines 220-221); the file is re-parsed at expansion and a changed/renamed
skill is rejected (lines 212-218). `check_skill_budget()` refuses when input tokens +
`max_tokens` exceed context capacity (lines 237-249). Delegated turns never expand
skills (`agent_core.cpp:165`).

## 4. Gaps and reproduction cases

| # | Finding | Reproduction |
|---|---------|--------------|
| G1 | Approval wording for `helix_action` claims "Time limit up to 180 seconds" but execution caps builds at 600 s (`permission_manager.cpp:146` vs `shell_tools.cpp:625`). `run_cmd` wording matches execution (schema 1..300 both sides). | Approve any build; compare the approval dialog text with the actual kill time after a long build. |
| G2 | Undocumented silent defaults: `search_code` defaults to 30 matches (`read_tools.cpp:270`) and `list_dir` to depth 2 (`read_tools.cpp:337`); neither default appears in the schema descriptions (`tool_schema.cpp:409`, `436`). | Ask the model to "list the repo tree" or "search for TODO" without arguments; outputs are bounded by defaults the model was never told about. |
| G3 | `edit_block` runs with no approval prompt whenever the workspace is writable (`permission_manager.cpp:122-124`). Mitigations exist (unique-match requirement, pre-write hash, atomic write, conflict-preserving undo), but a single model mistake modifies files silently. | Any turn where the model calls `edit_block` on a writable workspace; check for an approval dialog — there is none. POL-02 may revisit. |
| G4 | Delegated (MCP) turns skip the trace log entirely (`agent_core.cpp:160`), so remote-agent activity leaves no local audit trail. | Run an MCP `helix_review` task, then inspect `.helix_traces/session.jsonl` — no record appears. |
| G5 | Optional `path` on read tools silently resolves to the workspace root when absent/empty (`permission_manager.cpp:79-84`); a typo'd or missing path can't be distinguished from "whole workspace". | Call `search_code` with `{"query":"x"}` (no `path`); it searches everything instead of reporting a missing argument. |
| G6 | `edit_block` has no size cap on the target file: hashing and snapshotting read the whole file into memory (`snapshot_manager.cpp:93-108`, original bytes retained per transaction). | Edit a multi-GB file in a workspace; expect a large transient memory spike in Helix.exe. |
| G7 | Session trace file grows unbounded: one JSON line per turn, append-only, no rotation or size limit (`trace_logger.cpp:69-107`). | Run a long-lived workspace; `.helix_traces/session.jsonl` keeps growing with full prompts and answers. |
| G8 | UI helper processes have a hardcoded 20 s timeout (`ui/local_process.cpp:108`) regardless of repo size, while git diffs allow 2 MiB. | Open the Git panel and Refresh a very large repository; expect "Tool timed out." even though libgit2/internal paths would finish. |
| G9 | Loop guard keys identical-call detection on the raw `arguments_json` string (`agent_core.cpp:389`, `loop_guard.cpp:43-51`); semantically identical calls with different JSON spacing/ordering are not deduplicated. State-hash component only covers the target file, so argument-only loops can slip through. | Prompt the model to repeat a `search_code` call with reordered JSON keys; the guard will not fire. |

Observations (no action needed): `web_search` provider cooldown is a deliberate
rate-limit guard; `run_cmd` missing-program caching avoids repeated probe costs;
`download_file` new-file-only policy prevents overwrites; skill expansion is
prompt-scoped and never persisted into saved history (`agent_core.cpp:172-183`).

## 5. UI-only capabilities (not model-visible)

These exist for the human user only; the model cannot invoke them.

1. **Git panel** (`ui/git.cpp`, `ui/tools_panel.cpp`, `ui/workspace_tools.hpp`):
   status, branch, last 30 commits, per-file diff and staged diff, stage/unstage,
   commit — via internal libgit2 or the external `Program Files\Git` binary (user
   setting). Guards: workspace must be a local repo root with writable `.git`
   metadata for write tasks (`git.cpp:213-222`); paths must be relative, inside the
   workspace, non-directory, and non-submodule (lines 223-228); commit messages
   required (229-230); diffs capped at 2 MiB (231-233, 67, 75-76); mid-operation
   states (merge/rebase) and unresolved conflicts refuse writes (85-91). External git
   is launched with hardening flags: `--no-pager`, `--no-optional-locks`,
   `--literal-pathspecs`, fsmonitor/color/gc disabled (lines 153-168). The UI
   disables stage/commit while the LLM turn is busy or an approval is pending
   (`tools_panel.cpp:190`, `238`, `246-247`).
2. **Archive preview** (`ui/archive.cpp`, `ui/tools_panel.cpp`): browse and read
   members of 15 archive extensions (`.zip .7z .rar .tar .gz .tgz .xz .bz2 .zst
   .cab .iso .jar .apk .wim .nupkg`) through 7-Zip (bundled next to Helix.exe or
   Program Files). Guards: archive must be a regular file inside the workspace;
   member names pass a `safe()` filter (no root, ≤ 1 KiB, no `@` prefix, depth ≤ 24,
   charset-validated); encrypted, symlink and hardlink entries are skipped; listing
   capped at 10 000 entries; members ≤ 32 MiB; extracted bytes re-validated
   (`archive.cpp:23-31, 33-110`). Text previews limited to 1 MiB UTF-8 without NUL;
   images and Markdown go to the artifact viewer (`tools_panel.cpp:74-105`).
3. **Local helper runner** (`ui/local_process.cpp`): executes only `git.exe` or
   `7z.exe` (line 137), each in a job object with 1 GiB memory cap and
   kill-on-close, `CREATE_NO_WINDOW`, stdout piped, stdin/stderr sent to NUL, 20 s
   timeout and per-call output limits (lines 70-140). No user- or model-supplied
   executables.
4. **Translation** (`ui/translation_preview.cpp`, `local::translate`): optional native
   offline translation; without the native build it raises an install hint instead.
5. **Workspace index / sidebar** (`ui/workspace_index.hpp`, `ui/view.hpp`): read-only
   scan of workspace history indexes for chat grouping (WS-02). Never throws, never
   writes.
6. **Skill selection** (skills UI): chooses `$name` prefixes; expansion happens
   agent-side as described in section 3.

## 6. MCP delegation — confirmed read-only

`dev/mcp/server.py` exposes exactly one tool, `helix_review(task)`:

- Task text 1..16 384 bytes, NUL/`0x1a` rejected (`server.py:44-46`).
- One task at a time: an asyncio lock rejects a second concurrent request
  (`server.py:47-48`).
- Each task spawns `helix_agent_cli --delegate` with the operator-chosen model and
  workspace fixed at server start; the client cannot select executable, model or
  workspace (`server.py:11-22, 50-53`).
- 125 s subprocess timeout including model load; the worker is killed if it hangs
  (`server.py:55-59`); output is parsed after the `HELIX_RESULT` marker and the exit
  code is checked (`server.py:60-63`).

CLI side (`src/cli/helix_agent_cli.cpp:427-461`): workspace must exist and be
writable (guardrails), `General` profile plus a read-only subagent system prompt that
says to treat file contents as untrusted, `local_read_only` budget with
`max_steps=6`, `max_wall_seconds=100`, `max_tokens=1536`, thinking off. With that
budget the model only receives `read_lines`, `list_dir` and `search_code`
(`agent_core.cpp:116-117`); resolved paths are additionally forced inside the
delegated workspace (`agent_core.cpp:360-362`); no shell, download, edit, web,
skill or trace surface is reachable. The README documents the known limitation that
the server does not reliably filter secrets from source content — the read-only tool
set is the containment boundary.

**Verdict: MCP delegation is read-only; no expansion found.**

## 7. Verification status

- Source audit: complete for all eight builtin tools, the five support subsystems
  (loop guard, trace, snapshots, permissions, guardrails), skills, all UI-only
  surfaces and the MCP path.
- Headless checks at this commit (release build, exit 0, no compiler warnings):
  `helix_read_tools_test` (TOOL-02 PASS), `helix_guardrails_test` (46/46),
  `helix_skills_test` (0 failures), `helix_history_test` (exit 0),
  `helix_tools_test` (55 checks pass; the 2 environment-dependent failures are the
  missing bundled 7-Zip next to the test exe and absent FFmpeg, not code
  regressions).
- UNTESTED: live approval-dialog wording (G1) — requires desktop GUI; live model
  behavior for G2/G9 prompt-level reproductions — requires a loaded model and is not
  driveable headlessly; MCP server end-to-end (`dev/mcp/smoke.py`) — requires a
  local Basalt model file.