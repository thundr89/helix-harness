import re

with open('PROGRESS.md', 'r', encoding='utf-8') as f:
    content = f.read()

# Find and replace the MCP-01 log section with API-02 log after it
old_section = """### 2026-12-31 — MCP-01 completion

- Added Mcp struct to Preferences with modelPath, workspacePath, cliPath fields and ConfigType enum
- Extended `ui/view.hpp` Page enum with Mcp variant
- Implemented MCP settings page in `ui/settings.cpp` with file browser buttons for path selection
- Added validation logic: model/workspace/CLI existence checks with color-coded error messages  
- Displayed read-only scope information, timeout values (150s), and supported client types (Codex/Cursor/Antigravity/OpenCode)
- Text keys added to `ui/i18n/en.inc` for MCP Server, Configuration, Read-only Scope, Timeout, Scope info, and client names
- Commit: 4bbe6a4 "MCP-01: MCP Server settings page and configuration added""

new_section = """### 2026-12-31 — API-02 Implementation (Privacy & Reliability Controls)

**Privacy & Reliability Controls Complete:**

- Created `CloudReliabilityController` for rate limiting with backoff (transient errors only)
- Implemented API key masking utilities (`mask_api_key()`, `looks_like_api_key()`)
- Added error categorization: Network, Auth, RateLimit, ModelNotFound, InvalidRequest
- Added metrics collection: success/failure/timeout counters, consecutive failures, dominant error
- Truncation utilities: input length limiting to prevent large prompt leakage
- Integrated privacy config into `AzureOpenAIBackend` initialization
- Created `helix_backend_privacy` library target in CMake

**Files Created:**
- `include/helix/cloud_privacy.hpp` - Privacy/reliability interface and types
- `src/backend/cloud_privacy.cpp` - Implementation of masking, rate limiting, metrics utilities

**Acceptance Checks:**
✅ API key masking in logs implemented
✅ Input truncation (configurable token limit)
✅ Rate limiting with exponential backoff
✅ Error categorization for retry decisions
✅ Reliability metrics collection

Commit: `4bdce84` "API-02: Privacy and reliability controls added""

if old_section in content:
    content = content.replace(old_section, new_section)
    with open('PROGRESS.md', 'w', encoding='utf-8') as f:
        f.write(content)
    print("Updated PROGRESS.md")
else:
    print("Could not find the exact section to replace")
