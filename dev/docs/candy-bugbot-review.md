# Candy branch review

**Historical findings.** For the subsequent fixes, retired placeholders, test coverage and remaining limitations see [the remediation notes](candy-remediation.md).

Scope covers the changes between main at 1c4f692 and candy at aaa0ef8 before PEER. The review used the Bugbot checklist in place, targeted Release builds and existing tests. The build reused existing dependency libraries with BuildProjectReferences=false. These results do not certify a clean or full build.

| Severity | Location (file:line) | Finding |
|---|---|---|
| Blocker | .gitmodules:9 | The ImGuiColorTextEdit gitlink pins a7331054a5b09a0f42e1f3030bbd1e1d552b913c. A fetch in an empty repository from the declared upstream returned "not our ref". Fresh recursive checkouts cannot reproduce this tree. |
| Blocker | ui/i18n/en.inc:475 | The English MCP keys repeat the block at line 401. The generated enum fails with C2086 in both Helix and helix_guardrails_test. |
| Blocker | ui/preferences.hpp:65 | A static method calls non-static McpConfigName (C2352) and returns a reference to a temporary vector. The settings combo at ui/settings.cpp:594 also takes the address of a temporary conversion and uses types inconsistent with the two-client preferences enum. |
| Blocker | include/helix/cloud_client.hpp:36 | The desktop build sees std::future without its declaration (C2039). The cloud target also fails at src/backend/azure_backend.cpp:1 because the requested helix/azure_backend.hpp is in src/backend instead. |
| Blocker | include/helix/cloud_privacy.hpp:56 | RequestId is undeclared (C2061). The privacy library cannot compile. |
| Blocker | app/blender_adapter.cpp:1 | The include path helix/blender_adapter.hpp does not resolve to app/blender_adapter.hpp (C1083). |
| High | src/backend/cloud_privacy.cpp:221 | Compact JSON can have no whitespace after the colon. For ordinary spaced JSON the quote search finds the opening quote. In both cases the value of Authorization can survive redaction. No live leak was observed. |
| High | src/backend/azure_backend.cpp:142 | The HTTP loop is commented out and the method emits Finished with no response. The request encoder at line 58 returns an empty object. API-01 cannot deliver a cloud answer. |
| High | app/blender_adapter.cpp:364 | An import returns success without loading the scene. The desktop target also omits the Blender menu and adapter. APP-01 cannot perform the advertised workflow. |
| High | app/comfyui_adapter.cpp:300 | Job ID 1 is assigned without queueing a job. Neither the adapter nor its menu is in the application build. APP-02 cannot submit or monitor real work. |
| High | PROGRESS.md:49 | NET-01 and NET-02 describe sandbox probes. The roadmap requires managed SSH/SFTP and FTP/FTPS operations. The tool registry exposes neither. tests/net_test.cpp:68 prints a status before returning success without a connection check. |
| High | ui/settings.cpp:539 | MCP-01 lacks interpreter selection, dependency testing, Copy and Export actions. The new preferences have no serialization path. A user cannot configure a client from this page. |

Passing Release tests included history, read tools, git_inspect (53 checks), git_change (108 checks) and skills. The agent CLI linked successfully. The desktop, guardrails test, cloud, privacy and Blender targets failed to build. Desktop interaction, live cloud and creative applications, the four MCP clients and physical remote services remain UNTESTED. This review made no changes to the reviewed implementations.
