# Fázis 0B — In-Process Basalt C++20 Integrációs Jegyzőkönyv

- **Dátum:** 2026-12-30
- **Basalt commit:** `0ef033aee23e0db36a6c0f85b23f7b13fe97d952`
- **Bináris:** `F:\HELIX\TOOL\build\Release\helix_0b_cli.exe` (C++20, MSVC 19.44 `/MT`, CUDA 13.0 `sm_120`, közvetlen `ModelAdapter` + `ModelSession` + `Tokenizer` linkelés)
- **Modell:** `E:\basalt-v0.11.0-windows-x64\bin\models\Gemma-4-12B-it-NVFP4-F8.basalt` (`32768` context, `--kv fp8`, `--kv-pool full`, `spec=0` single-token decode)

---

## Elfogadási próbák eredménye (`--self-test`)

| Teszt | Eredmény | Fő számok |
|---|---|---|
| **TEST 1 — `Gemma4Dialect` chunk-határ & tool-call** | **PASS** | 3 bájtos darabolás mellett pontos `reasoning`, `content` és `tool_call` JSON (`read_lines`) |
| **TEST 2 — Turn 1 (hideg)** | **PASS** | `prompt=871`, `reused=0`, `ttft_gen=142.6 ms`, `69.3 tok/s`, `vram_used=10 063 MiB`, `vram_free_min=6 239 MiB` |
| **TEST 2 — Turn 2 (meleg append)** | **PASS** | `prompt=893`, `reused=871` (**`97.54%`**), `ttft_gen=43.7 ms`, `ttft_vis=1037.2 ms`, `71.6 tok/s` |
| **TEST 2 — Turn 3 (meleg append)** | **PASS** | `prompt=923`, `reused=893` (**`96.75%`**), `ttft_gen=41.9 ms`, `ttft_vis=1226.8 ms`, `72.3 tok/s` |
| **TEST 3A — Prefill cancel (első token előtt)** | **PASS** | `prompt=7 955`, `generated_before_cancel=0`, `cancel_to_done=19.11 ms`, `terminal_events=1` |
| **TEST 3B — Decode cancel (12 esemény után)** | **PASS** | `cancel_to_last_tok=0.00 ms`, `cancel_to_done=0.00 ms`, `terminal_events=1` |
| **TEST 4 — Post-cancel recovery & `reset_session`** | **PASS** | Post-cancel: `[READY]` (`gen=1`, `ttft_vis=109.3 ms`); Post-reset: `[READY]` (`reused=0`, `ttft_vis=106.3 ms`); `vram_free_min=6 175 MiB` |

---

## 2. Token-ID paritás (`helix_0b_cli --dump-tokens` vs. `serve/models/gemma4.py`)
- **Teszt bemenet:** `System("Be concise.")` + `User("Hello world")`, `enable_thinking=true`
- **Eredmény:** **100% byte-pontos és token-ID egyezés** (`21` token):
  - Renderelt prompt: `<bos><|turn>system\n<|think|>\nBe concise.<turn|>\n<|turn>user\nHello world<turn|>\n<|turn>model\n`
  - Token-ID-k: `2,105,9731,107,98,107,3912,63510,236761,106,107,105,2364,107,9259,1902,106,107,105,4368,107`

---

## 3. `spec=0` vs. `spec=7` (neural drafter) összehasonlítás (`--self-test`)

| Metrika | `spec=0` | `spec=7` (drafter) | Különbség |
|---|---:|---:|---:|
| Turn 1 (cold) sebesség | 69.3 tok/s (`1 528 ms`) | **217.5 tok/s (`598 ms`)** | **3.14×** |
| Turn 2 (warm, `97.54%` cache) | 71.6 tok/s (`ttft_gen 43.7 ms`) | **209.6 tok/s (`ttft_gen 45.9 ms`)** | **2.93×** |
| Turn 3 (warm, `97.60%` cache) | 72.3 tok/s (`ttft_vis 1 226.8 ms`) | **197.2 tok/s (`ttft_vis 407.2 ms`)** | **2.73× (3× gyorsabb TTFT vis)** |
| Prefill cancel (`7 955` tok) | `0` gen, `19.11 ms` | **`0` gen, `15.63 ms`** | PASS (`terminal=1`) |
| Decode cancel (`12` event) | `0.00 ms` | **`0.00 ms` (`230.0 tok/s`)** | PASS (`terminal=1`) |
| Post-cancel / Post-reset | `[READY]` (`106–109 ms`) | **`[READY]` (`102–104 ms`)** | PASS (`0` szivárgás) |
| VRAM csúcs / szabad minimum | `10 127 MiB` / `6 175 MiB` | **`10 539 MiB` / `5 763 MiB`** | `+412 MiB` (`5.63 GiB` szabad) |

### Fázis 0B Verdict: **PASSED**
- A napi alapértelmezett profil: **Gemma 4 12B NVFP4-F8, `32k`, `--kv fp8`, `--kv-pool full`, `spec=7`** (+412 MiB VRAM-ért ~3×-os sebesség, ~5.63 GiB szabad VRAM marad a kártyán).

---

## Következő lépés: **Fázis 0C**
- [ ] Mind a 6 tool JSON sémájának és C++20 `SchemaValidator`-ának implementálása (`call_id`, ismeretlen/hibás argumentum elutasítása).
- [ ] Basalt C++ `grammar` library bekötése a `BasaltLocalBackend`-be és grammar-constrained tool-call teszt.
