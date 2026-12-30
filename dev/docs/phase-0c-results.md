# Fázis 0C — Strukturált Eszközhívások & Grammar Guard Jegyzőkönyv

- **Dátum:** 2026-12-30
- **Bináris:** `F:\HELIX\TOOL\build\Release\helix_0c_cli.exe` (`Gemma-4-12B-it-NVFP4-F8.basalt`, `32k`, `--kv fp8 --kv-pool full`, `spec=7`)
- **Érintett modulok:** `include/helix/tool_schema.hpp`, `src/core/tool_schema.cpp`, `src/backend/basalt_local_backend.cpp` (`basalt::program::grammar::Guard` + `refine_drafts` + `resample_row`)

---

## 1. Unit tesztek (`SchemaValidator`)
- **Eredmény:** **`18 / 18 PASS`**
  - Mind a 6 tool érvényes hívása elfogadva (`read_lines`, `edit_block`, `search_code`, `list_dir`, `run_cmd`, `helix_action`).
  - Mind a 12 hibás / negatív eset elutasítva: hiányzó `call_id`, ismeretlen tool, félbeszakadt JSON, trailing garbage, duplikált kulcs, ismeretlen argumentum (`additionalProperties: false`), hiányzó `required`, rossz típus, érvénytelen enum, `end < start`, `span > 200`, üres `target`.

---

## 2. Alap promptköltség (system prompt + mind a 6 tool sémája)
- **Mért érték:** **`608` token** (tervezési cél: `< 1 500` token — **~30× kisebb**, mint a kiinduló 18k tokenes OpenCode overhead).

---

## 3. Élő 6-tool teszt (`Gemma 4 12B NVFP4-F8`, `spec=7`, `enable_thinking=false`)

| Tool | `grammar=OFF` | `grammar=ON` (`tool_choice="required"`) | Grammar misses / drafts pruned |
|---|---:|---:|---:|
| `read_lines` | PASS (`239.4 tok/s`, `97.8 ms`) | PASS (`278.9 tok/s`, `40.2 ms`) | `1 / 8` |
| `edit_block` | PASS (`298.6 tok/s`, `41.7 ms`) | PASS (`296.4 tok/s`, `39.3 ms`) | `1 / 8` |
| `search_code` | PASS (`279.6 tok/s`, `40.1 ms`) | PASS (`276.9 tok/s`, `38.7 ms`) | `1 / 7` |
| `list_dir` | PASS (`307.9 tok/s`, `39.4 ms`) | PASS (`296.7 tok/s`, `40.2 ms`) | `1 / 0` |
| `run_cmd` | PASS (`293.6 tok/s`, `40.0 ms`) | PASS (`282.1 tok/s`, `40.8 ms`) | `1 / 4` |
| `helix_action` | PASS (`288.7 tok/s`, `38.3 ms`) | PASS (`278.4 tok/s`, `40.9 ms`) | `1 / 5` |
| **Összesítés** | **6/6 PASS, átlag `284.6 tok/s`** | **6/6 PASS, átlag `284.9 tok/s`** | **~0% sebességveszteség** |

### Fázis 0C Verdict: **PASSED**
- A teljes **0. fázis (0A + 0B + 0C)** minden kilépési feltétele teljesült. Indulhat a **Fázis 1A** (`AgentCore` + read-only toolok + `PermissionManager` + projektprofilok).
