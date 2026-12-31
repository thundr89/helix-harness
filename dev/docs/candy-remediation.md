# Candy review follow-up

Scope covers the twelve findings in [the original review](candy-bugbot-review.md). Tests ran in the Windows Candy worktree, using existing Basalt libraries.

| Area | Change and verification |
|---|---|
| Editor | Upstream ca2f9f1 fetched into an empty repository. CMake applies the Shift-click patch to a generated copy. The resulting TextEditor.cpp blob equals 5eab6d57f3689a420272272ef6c31e326ba81e83 from the previously unpublished commit. |
| Desktop | Removed duplicate English keys. Release builds of Helix and helix_agent_cli succeeded. Guardrails passed 46 checks, preferences 24 and CLI unit tests 21. |
| MCP | Replaced the invalid settings code. Paths and client selection persist. Test runs the isolated server config command. Copy and exclusive Export support four clients. Generated JSON and TOML parsed successfully. With the SDK client, Qwen and Nemotron completed real reviews and preserved the fixture. |
| API | [Compatible provider](API-01-summary.md) and [privacy](API-02-summary.md) now build. Local HTTP fixture covered streaming content, split tool arguments, cancellation, truncated and malformed streams, 401 and 429 cooldown. Header redaction handles compact, spaced and invalid inputs. |
| NET | Replaced the console-only net_test with real checks. [Managed connectors](../connectors/README.md) require host-defined profiles and approvals. A loopback FTP server verified list, download and unique upload. Mock tests checked SSH rejection, transfer boundaries, TLS verification settings and interruption. |
| Blender | Version, three objects and a Workbench PNG from a disposable fixture using Blender 5.2. The original file hash was unchanged. |
| ComfyUI | The agent connector uses real HTTP requests and actual prompt IDs. Mock tests covered missing nodes, upload rejection, queue submission, status, cancellation of an owned pending job and rejection of other IDs. |
| PEER | Seven regression tests passed. The [live bridge test](../peer/README.md) used local TCP, simulated human confirmations, a temporary workspace and a real native worker. Final run passed Qwen 3.5 9B and Nemotron 3 Nano 4B. Llama 3.2 1B failed. A turn with no successful inspection now fails instead of returning a fabricated answer. |

## Remaining limits

- **UNTESTED** full clean checkout build, Linux runtime, interactive UI, four actual MCP client applications, public API accounts, two physical peer devices, remote SSH/SFTP and live FTPS.
- Live ComfyUI on loopback port 8188 passed discovery, validation, submission and status checks with EmptyImage and PreviewImage. One 64 × 64 temporary preview completed without loading a checkpoint. Remote collection and live cancellation remain **UNTESTED**.
- A hidden-window Vulkan regression test reproduced the settings focus loss in Agent and IDE with side chat. Both passed after restricting composer focus requests. Run helix_settings_focus_test for input switching, typing, chat isolation, Escape and Skills search.
- Blender tests used a trusted default scene. Script auto-execution is disabled but opening a document in another application is not sandboxed. The previous mock app targets and standalone menu stubs were replaced by agent tools.
- NET and creative connectors use an optional Python worker behind native permission checks. The native translation runtime is unchanged. The existing WinHTTP web paths are tracked as RT-03.
- Tests with an actual peer model can vary between runs. Read success does not guarantee a correct summary.
