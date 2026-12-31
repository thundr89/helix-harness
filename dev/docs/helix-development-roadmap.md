# HELIX development roadmap

Planning baseline `feat/local-subagent` at `6005769`. This is a proposed work order for the next implementation sessions. All items are open. The two deferred runtime investigations are outside the delivery sequence.

## Delivery order

Pick one ID per change. Each row gives the task type, scope and a check that a reviewer can repeat. The order below lets UI fixes ship while storage and integration work is still in progress.

| Stage | Tasks | Outcome |
|---|---|---|
| 1. Everyday use | UI-01, UI-02, IDE-01, IDE-02, IDE-03, WS-01, CFG-01, POL-01 | Fix mouse input and layout, open project files and show the active workspace and actual permissions. |
| 2. Settings and languages | CFG-02, CFG-03, LANG-04, LANG-01, LANG-05, LANG-02, LANG-03, UI-03, UI-04 | Select models and profiles, ship native offline translation and localize the interface. |
| 3. History and context | DATA-01 through DATA-04, WS-02 | Make chats addressable, group them by workspace and preserve context before reducing it. |
| 4. Agent tools | TOOL-01 through TOOL-04, POL-02, NET-01, NET-02 | Improve precise reads and Git access, then add controlled remote operations. |
| 5. Integrations | MCP-01, MCP-02, PEER-01, PEER-02, API-01, API-02, APP-01, APP-02 | Configure delegation, pair two HELIX instances and add providers and creative tools. |

**Suggested first change** — UI-01. Reproduce the first frame after opening the monitor before changing layout code. Capture the same window before opening, immediately after opening and after a one-pixel resize.

## 1. Window layout and editing

Start in `ui/view.hpp`, `ui/state.hpp`, `ui/main.cpp`, `ui/artifact.cpp` and the editor integration. Keep editor-specific changes in the HELIX adapter where possible.

| ID | Type | Work and acceptance check |
|---|---|---|
| UI-01 | Layout defect | Opening the bottom Basalt monitor can push the HELIX logo into the top edge until a resize. Trace the monitor toggle, available body height, welcome panel centering and clip rectangles. Use the same bounds for layout and drawing on the first frame. Open, close, resize and reopen from an empty chat. The logo stays inside the content area without a manual resize or visible jump. |
| UI-02 | Input feature | Add a right-click menu to the chat composer with Undo, Redo, Cut, Copy, Paste and Select All. Keep the selection and caret when the menu opens. Offer Copy and Select All for read-only chat text. Disable invalid actions. Pasting multiline Hungarian text must preserve line breaks and must never submit the draft. |
| IDE-01 | Input defect | Check Win32 input routing, ImGui focus, scrolling, hit regions and editor coordinate conversion before adding the source editor menu. Verify click-to-place, double-click word selection, Shift-click, drag across lines, wheel scrolling and right-click on a selection. Match UI-02 shortcuts and edit actions. Read-only tabs allow selection and copying, with no writes. Repeat with the monitor open and horizontal scrolling active. |
| IDE-02 | Large-file support | Replace the 1 MiB gate in the IDE open path. Check size and encoding, load asynchronously, and limit highlighting or use a paged view for very large files. Clearly label any read-only fallback. Open, edit, save and reopen valid UTF-8 files of 1 MiB plus one byte and 5 MiB. Check a 100 MiB log, a single very long line, cancellation, binary rejection and unchanged CRLF/BOM. Keep attachment, model and Artifact limits independent. |
| IDE-03 | Image viewer | Introduce an image document type alongside text documents. Open supported images from the tree and file picker in independent IDE tabs. Reuse safe decoding and texture management from Artifact. Provide fit, actual size, zoom, pan, dimensions and reload. Disable text edits and Save. Open two images beside an unsaved source file, switch and close tabs, and verify texture release. Corrupt or oversized images must give a useful error. Artifact remains available for model output. |

**Desktop test matrix** — Use the reported 28-inch 3840 × 2160 setup at 100%, 150% and 200% Windows scaling, plus a narrow restored window. Check both themes, Agent and IDE, maximized and restored states, and a monitor with a different scale where available.

## 2. Workspace navigation and product settings

Start in `ui/view.hpp`, `ui/workspace.hpp`, `ui/settings.cpp`, `ui/preferences.hpp`, `ui/backend_registry.cpp` and `src/core/permission_manager.cpp`.

| ID | Type | Work and acceptance check |
|---|---|---|
| WS-01 | Navigation | Show the active workspace on the Skills / Model / Think row. Keep its folder name visible on 4K. Expose the full path and workspace switcher on hover and click. Shorten long names in compact layouts without hiding Send or Think. Distinguish same-name roots and explicitly show when no project is open. Switching updates the label and the actual tool root together. |
| WS-02 | Navigation and data | After DATA-01 and DATA-02, show the latest three chats across workspaces at the top of the Agent sidebar. Group all remaining chats under collapsible workspace headings, sorted by last activity. Show each chat once and identify its workspace in Recent. Search across groups. Opening another workspace's chat must handle unsaved work, missing roots and active requests before switching. Test four projects, duplicate folder names, zero to three chats and restart. |
| CFG-01 | Naming | Rename the shared settings page from “Agent Window” to “Agent”. Check headings, help text and navigation. Verify that changing an agent option affects both Agent and IDE without resetting existing preferences. |
| CFG-02 | Model discovery | Add an editable default model directory with Browse, Refresh and a model dropdown filtered by the selected backend. Seed the directory from the current valid model path when available. Preserve explicit file selection outside that folder. Store the resolved selection, handle missing folders and duplicate names, and never unload the active model merely because a scan completed. Test restart, folder changes and a busy backend. |
| CFG-03 | Project profiles | Keep HELIX-Engine, CoD1-GSC and General as built-in templates. Allow creating, cloning, editing, renaming, assigning and deleting custom profiles with stable IDs. Validate names, instructions, tool permissions and build targets. A profile cannot expand global permissions. Test duplicate names, deletion of an active profile, restart and fallback for legacy settings. |
| UI-03 | Visual consistency | Rework the translation preview using the main dialog typography, spacing, colors, focus and button styles. Size it to the viewport, wrap long text and keep actions visible. Check both themes, narrow windows, Escape, keyboard navigation, loading, failure and a draft edited while the preview is running. |
| UI-04 | About and credits | Add About with a short description of the local coding agent and IDE, version, build revision and copyable diagnostics without personal paths. Generate credits from `third_party/THIRD_PARTY.txt`, manifests and shipped components. Include authors, project links, licenses and accessible notices for Basalt, Dear ImGui, ImGuiColorTextEdit, libgit2, FFmpeg, 7-Zip and other distributed dependencies. Verify against a clean Release package. |

## 3. Translation and internationalization

| ID | Type | Work and acceptance check |
|---|---|---|
| LANG-04 | Native C++ inference | Replace the per-request Python process in `ui/local_process.cpp` with an in-process C++ translator shared by draft, chat and IDE previews. Use the existing HU ↔ EN OPUS-MT INT8 weights with the ONNX Runtime C++ API and SentencePiece C++ on CPU. Run inference off the UI thread, load each direction on first use and reuse its sessions. Compare both directions with the Python test fixtures, including numbers, code fences, paths, URLs and JSON. Measure cold and warm latency and peak memory. Keep the original text on failure or cancellation. |
| LANG-01 | Runtime preference | After LANG-04, add a persistent translation switch for all previews. When off, do not initialize the translator, load weights or fetch models. Switching off during a request must cancel it, discard late results and release translation sessions, tokenizers and buffers without unloading the coding model. Test repeated toggling, restart and switching language direction. |
| LANG-05 | Packaging and regression tests | After LANG-04 and LANG-01, remove translator-specific Python discovery, `HELIX_TRANSLATOR_PYTHON` and the `helix_translate.py` copy step from `ui/CMakeLists.txt`. Package the native dependencies and notices. Provide a verified model installation path that works without Python. On a clean Windows machine without Python, install the model files, disconnect the network and test both directions in Release. Confirm no interpreter or helper process starts. Test missing and corrupt files. Keep Python translation code only as an optional test reference. Leave the MCP server unchanged. |
| LANG-02 | Localization infrastructure | Move UI strings into keyed UTF-8 resource catalogs with English fallback. Add a language selector independent of LANG-01 and the model's reply language. Keep commands, paths, preference keys, tool schemas and protocol values stable. Add automated missing-key and placeholder checks. |
| LANG-03 | Language coverage | Ship English and Hungarian catalogs for navigation, dialogs, settings, approvals, tool errors and About. Test Hungarian accents, plural forms, truncation and longer labels at the desktop scales above. Switching languages preserves drafts, selections and active work. |

## 4. Conversation identity and lossless snapshots

The existing workspace history writes message text and reconstructs roles by position. The UI also limits restored history. A restoration limit and a model context compaction are separate operations. Verify each place where context can be lost before adding a compaction trigger.

| ID | Type | Work and acceptance check |
|---|---|---|
| DATA-01 | Storage schema | Assign persistent IDs to workspaces, conversations, turns and messages. A turn identifies a question and its answer, including intermediate tool calls and results. Link retries and regenerated answers to the original question using distinct message IDs. Persist explicit roles, timestamps, order and completion state. IDs survive rename, reorder, cancellation and restart. |
| DATA-02 | Migration | Store each conversation in its own directory under the existing workspace history location. Maintain a small index for WS-02. Migrate legacy histories once using a backup and atomic replacement. Preserve available text and mark missing historical data. Test interrupted migration, duplicate titles, empty chats and rebuilding the index from disk. |
| DATA-03 | Context preservation | Before any automatic or manual compaction, serialize the complete ordered context available to HELIX. Include system and profile instructions, expanded skills, tool definitions, calls and results, messages, model settings and immutable attachment copies or verified local references. Give every snapshot a unique ID, timestamp, reason and last included turn ID. Keep credentials and provider authentication outside the context. |
| DATA-04 | Recovery and retention | Write to a temporary file, validate and atomically publish it before replacing live context. If saving fails, preserve the original and report the failure. Link the summary to its source snapshot. Allow inspection, export and restoration into a new branch of the conversation. Show disk use and require explicit retention choices. Test two compactions in rapid succession, full disk, broken attachment, restart and exact replay of stored inputs. |

Proposed layout under each workspace's private history directory

~~~text
conversations/
  index.json
  <conversation-id>/
    conversation.json
    messages.jsonl
    attachments/
    snapshots/
      <snapshot-id>.json
~~~

A pre-compaction snapshot must be recoverable independently of the current chat file. Never silently replace the only complete copy with a summary.

## 5. Guardrails and agent tools

Start in `src/core/agent_core.cpp`, `src/core/read_tools.cpp`, the tool schemas, permission manager, shell runner and `ui/git.cpp`. Review actual capabilities before expanding the tool list.

| ID | Type | Work and acceptance check |
|---|---|---|
| POL-01 | Permission accuracy | Describe network access per operation. The AppContainer shell and build are isolated, while web search and approved HTTPS downloads have separate network paths. Generate the Guardrails page, model instructions and approval wording from the same effective policy. Show disabled, allowed and approval-required states. Test a blocked shell request alongside a permitted search and a declined download. |
| TOOL-01 | Capability audit | Inventory every tool's schema, implementation, limits, permission checks, cancellation, logging and failure behavior. Record gaps with reproduction cases. Check both model-visible tools and UI-only capabilities. Keep MCP delegation read-only unless deliberately expanded. |
| TOOL-02 | Precision file reads | Extend existing `read_lines` range and outline support. Specify one-based inclusive ranges, return actual line numbers, EOF, truncation reason and the next unread position. Add bounded `tail` by lines or bytes using reverse reads. Test CRLF, UTF-8 boundaries, missing final newline, empty files, long lines and a growing log. |
| TOOL-03 | Git inspection | Expose structured status, diff, staged diff, log, show, blame and branch listing using the existing internal and external Git backends. Scope requests to the selected repository. Disable interactive prompts and helpers for inspection. Compare normalized output on a fixture with renames, untracked files, Unicode paths and binary changes. |
| TOOL-04 | Git changes | Add explicit operations for stage, unstage, commit and branch creation. Preview the exact target and changes before approval. Keep network operations and destructive actions separately gated. Test cancellation, concurrent file changes, conflicts and preservation of unrelated staged work. |
| POL-02 | Shell isolation | Keep network access out of generic shell and build execution. Check direct launches, nested interpreters, scripts and project build hooks. Use sandbox capabilities as the enforcement boundary. Confirm a denied network action cannot gain access by renaming a program or launching a child process. |
| NET-01 | SSH and SFTP | After POL-01 and POL-02, add named connections, host identity verification, credential references, explicit remote roots and separate permissions for reading, uploading and running remote commands. Show host, account, path and operation before approval. Test changed host keys, denied writes, timeouts, cancellation and secret-free logs. |
| NET-02 | FTP and FTPS | Provide list, download and upload using managed connections. Prefer encrypted transfers. Require explicit opt-in and a visible warning for plain FTP. Validate TLS for FTPS, constrain destinations, avoid silent overwrite and clean up partial transfers. Test invalid certificates, path traversal and interrupted transfers. |

## 6. MCP, paired HELIX instances and providers

| ID | Type | Work and acceptance check |
|---|---|---|
| MCP-01 | Settings | Add an MCP page for the existing `dev/mcp/server.py` stdio server. Select the workspace, model, CLI and interpreter. Validate paths and dependencies. Show the read-only scope, startup cost, timeout and what a cloud client may receive. Provide Test, Copy and Export for Codex, Antigravity, Cursor and OpenCode without overwriting existing client settings. |
| MCP-02 | Interoperability | Automate initialization, tool listing and a real `helix_review` task against a fixture. Verify the fixture is unchanged. Record client version and outcome separately for each of the four clients. Test a busy worker, missing model, timeout and requests outside the workspace. |
| PEER-01 | Pairing | Add explicit host and join flows for two HELIX instances. Use an established authenticated pairing protocol with a short-lived single-use PIN, attempt limits and confirmation on both devices. Show the peer identity and requested scope. Persist revocable trust using OS credential storage. Test expired and reused PINs, wrong peers and revocation. |
| PEER-02 | Delegation | After PEER-01 and DATA-01, delegate a bounded read-only task to the paired instance. Bind it to an approved workspace and task ID, stream progress, support cancellation and prevent delegation loops. Test disconnection, duplicate delivery, cancellation and a revoked device. |
| API-01 | Provider abstraction | Extend the backend registry with a cloud provider and a configurable compatible endpoint. Support base URL, model discovery or explicit ID, credential references, capability reporting, streaming, cancellation and structured tools. Keep Basalt available offline. Test with a local mock endpoint and missing or unsupported capabilities. |
| API-02 | Privacy and reliability | Show the selected destination and content categories before sending project data remotely. Apply POL-01 to requests and attachments. Never switch from local to cloud silently. Handle authentication errors, rate limits, timeouts and partial responses without replaying tool side effects. Test logs for secret leakage. |

## 7. Creative application tools

| ID | Type | Work and acceptance check |
|---|---|---|
| APP-01 | Blender integration | Discover or select Blender and report its version. Start with scene inspection, object listing and a preview render from a disposable project copy. Separate read-only inspection from scene changes and script execution. Require approval for writes, preserve the original .blend and return a workspace-relative preview. Test missing Blender, cancellation and an untrusted file. |
| APP-02 | ComfyUI integration | Configure a local or approved remote endpoint. Discover available nodes and models, validate a selected workflow, preview inputs and outputs, submit a job, monitor it, cancel it and collect generated files. Treat custom nodes and uploaded workflows as untrusted. Test a missing node, unavailable endpoint, rejected upload and cancellation without affecting unrelated jobs. |

## Deferred runtime backlog

| ID | Type | Reopen when |
|---|---|---|
| RT-01 | Native Gemma 4 12B vision | A compatible conversion path or the resources for a dedicated implementation are available. The current 12B pack lacks the image embedder. Validate conversion, image positions, preprocessing and image answers against a reference before enabling the capability. |
| RT-02 | VRAM reclamation | Dedicated GPU profiling time is available. Reproduce the approximately 336 MiB decrease in free VRAM per repeated Qwen4 unload. Separate persistent runtime caches from live allocations. Verify at least ten load, inference and unload cycles with model switching, cancellation and both KV modes. Record memory after synchronization and check that usage stabilizes. |
| RT-03 | Portable HTTP transport | Migrate the WinHTTP web search and download paths to the same libcurl transport as the compatible API provider. Keep policy checks before every connection, TLS verification, redirect and private address restrictions, response limits, timeouts, streaming and cancellation. Verify proxy handling, CA stores and failure cases on Windows and Linux Mint before removing WinHTTP. |

See [the local runtime measurements](local-subagent-plan.md) for the current model tests and known limitations.
