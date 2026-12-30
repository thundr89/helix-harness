# Qwen 3.5 9B Basalt Port — Mérési és Validációs Jegyzőkönyv

- **Dátum:** 2026-12-30
- **Worktree / Branch:** `.worktrees/qwen35-9b` (`feat/qwen35-9b`, `main` érintetlen)
- **Basalt bázis commit:** `0ef033aee23e0db36a6c0f85b23f7b13fe97d952` (`v0.12.0-225-g0ef033aee`)
- **Build:** Windows x64, Visual Studio 17 2022, MSVC `19.44`, CUDA `13.0.88` (`sm_120`), CMake `4.1.1`, `-DBASALT_MODELS=qwen35`
- **Hardver:** NVIDIA GeForce RTX 5070 Ti (`16 303 MiB` VRAM, Driver `610.88`, cuBLAS `13.1.0`, Power Limit `250 W`)
- **Forrás checkpoint:** `AxionML/Qwen3.5-9B-NVFP4` (`E:\basalt-v0.11.0-windows-x64\bin\models\src-Qwen3.5-9B-NVFP4`)
- **Konvertált pack:** `E:\basalt-v0.11.0-windows-x64\bin\models\Qwen3.5-9B-NVFP4.basalt` (`7.619 GiB`: `6.721 GiB` GGUF + `0.858 GiB` vision/mmproj, konverzió: `24.8 s`)

---

## 1. Alkalmazott Basalt patchek (`third_party/basalt`, branch `feat/qwen35-9b`)

1. `src/kernels/cuda/gdn_window.cu` (`dec_gdn_rec_supported`): `n_embd == 4096` engedélyezése.
2. `src/kernels/cuda/gdn_window_launch.cuh`: `else if (n_embd == 4096) launch(std::integral_constant<int, 16>{});` (`NJ = 4096 / 256 = 16`).
3. `tools/convert/checkpoint_qwen35.py`: dense ágon `linear_num_value_heads in (32, 48, 64)` elfogadása, példányonkénti `self.V_HEADS = vh` (48-as default változatlan).
4. `tools/convert/checkpoint_file.py`: egyfájlos `model.safetensors` fallback, ha nincs `model-NNNNN-of-NNNNN.safetensors` shard.
5. `tools/convert/test_checkpoint_qwen35_formats.py`: unit teszt frissítése + 32/48 value-head reorder teszt (**33/33 PASS**).

---

## 2. `--gpu-plan` VRAM-mérések (`--kv int8 --kv-pool full --max-running 1`, `spec 16`)

| Kontextus | Verdict | Free (MiB) | Weights (MiB) | Workspace (MiB) | KV (MiB) | Used (MiB) | Host experts | Host pinned (MiB) |
|---:|---|---:|---:|---:|---:|---:|---:|---:|
| 8 192 | `fits` | 14 224 | 4 942 | 1 308 | 296 | 6 546 | 0 | 1 940 |
| 16 384 | `fits` | 14 224 | 4 942 | 1 308 | 460 | 6 710 | 0 | 1 940 |
| 32 768 | `fits` | 14 224 | 4 942 | 1 308 | 788 | 7 038 | 0 | 1 940 |

- **`largest_context` (`int8` / `nvfp4`):** `262 144` (`fits`).
- **Valós VRAM-csúcs aktív multi-chunk (3 880 token) inferencia közben (`nvidia-smi`):** `8 304 MiB` foglalt, **`7 692 MiB` (~7.51 GiB) szabad VRAM**.

---

## 3. `basalt-bench` teljesítménymérés vs. Gemma 4 12B NVFP4-F8

| Teszt | Qwen 3.5 9B NVFP4 (`int8` KV, `spec 16`) | Gemma 4 12B NVFP4-F8 (`fp8` KV, `spec 7`) | Különbség |
|---|---:|---:|---:|
| Súlybetöltés / Engine ready | **3–4 s / 4–5 s** (6.7 GiB) | 5 s / 7 s (9.9 GiB) | Gyorsabb indulás |
| `pp16384` | **20 441 tok/s** (wall: 19 838) | 7 090 tok/s (wall: 6 988) | **~2.88× gyorsabb** |
| `pp32768` (`--max-context 36864`, 33 323 tok) | **18 327 tok/s** (wall: 17 800) | 5 311 tok/s (wall: 5 287) | **~3.45× gyorsabb** |
| `tg conv` | **225.1 tok/s** (1 052 tok) | 170.9 tok/s (904 tok) | **~1.32× gyorsabb** |
| `tg struct` | **529.9 tok/s** (7 230 tok) | 329.9 tok/s (8 192 tok) | **~1.61× gyorsabb** |
| `tg grammar` | **287.6 tok/s** (803 tok) | 145.4 tok/s (706 tok) | **~1.98× gyorsabb** |
| 32k használt VRAM (`--gpu-plan`) | **7 038 MiB** | 9 899 MiB | **-2.86 GiB VRAM** |

---

## 4. Koherencia, multi-chunk prefill, prefix-cache és tool-call validáció (`basalt serve`)

Beállítás: `--max-context 32768 --kv int8 --kv-pool full --max-running 1` (`verify-window=16`).

| Teszt | Útvonal | Prompt / Cached | Sebesség & Drafter | Eredmény |
|---|---|---:|---|---|
| 1. Rövid prompt (`clamp01` C++20) | Short-read decode GDN (`pp=64`) | `64 / 0` | `307.6 tok/s`, `acc=73%`, `dl=4.1` | Tiszta, valid C++20 `std::clamp` kód (megjegyzés: a `max_tokens=200` automatikus 82 tokenes thinking-sapka miatt a szorzást félbeszakította; nagyobb `max_tokens` vagy thinking kikapcsolás ajánlott rövid válaszoknál) |
| 2a. Multi-chunk prefill (hideg) | Batched multi-chunk GDN (`pp=3880 > 2048`) | `3 880 / 0` | `pp: 21 628 tok/s`, `tg: 291.8 tok/s`, `acc=80%`, `dl=4.1` | **100% pontos** needle visszakeresés: `KRYPTON-4729-VULKAN` (`409.5 ms` teljes kör) |
| 2b. Multi-chunk follow-up (meleg) | Prefix-cache + short-read GDN (`+42` új tok) | `3 917 / 3 875` (**98.93% hit**) | `tg: 268.4 tok/s`, `acc=74%`, `dl=3.6`, `ttft=0.0 s` | **100% pontos** struct név: `RenderPassNode` (`234.0 ms` teljes kör) |
| 3. Tool-call generálás (`read_lines`) | Batched prefill (`pp=359`) + Qwen3.5 XML parser | `359 / 0` | `388.5 tok/s`, `acc=69%`, `dl=5.8` | **100% pontos** tool-call: `read_lines({"path": "CMakeLists.txt", "start_line": 1, "end_line": 30})` |

---

## 5. `Qwen35Dialect` paritás, GDN prefix-checkpoint és `helix_agent_cli` integráció

- **Token-ID & string paritás (`verify_qwen35_parity.py` vs. `serve/models/qwen.py` + `chat_template.jinja`):** **100% egyezés** (`<|im_start|>=248045`, `<|im_end|>=248046`, `<think>=248068`, 20/20 token azonos).
- **`helix_0b_cli --spec 7 --self-test` (Qwen 3.5 9B NVFP4):** **PASS** (exit 0)
  - `Gemma4Dialect` + `Qwen35Dialect` chunk-boundary & tool-call parser: **PASS**
  - Warm prefix-cache (GDN `running_copy_out` / `running_copy_in` checkpoint): **96.71% / 96.80% / 96.88% cache hit**, `307–476 tok/s`, `ttft ~50 ms`, `8 607 MiB` szabad VRAM
  - Prefill cancel (`7 483` tok): `7.83 ms`, decode cancel: `0.04 ms`, post-cancel + post-reset recovery: `[READY]`
- **`helix_agent_cli --spec 7 --self-test` (Qwen 3.5 9B NVFP4):** **PASS** (exit 0)
  - 21/21 unit teszt PASS, `base_tokens = 889` (`< 1500`)
  - 1A live (`search_code` → `read_lines` → válasz): `301–352 tok/s`, `85.5%` cache hit
  - 1B live (`read_lines` → `edit_block` → `/undo` rollback): `edited_ok=1 undo_ok=1 restored_ok=1`, `348–398 tok/s`, `83.7%` cache hit
  - 1C live (jóváhagyott `run_cmd` + `TraceLogger`): `318–352 tok/s`, `88.2%` cache hit, `8 585 MiB` min szabad VRAM
- **Gemma 4 12B NVFP4-F8 regressziós teszt (`helix_agent_cli --spec 7 --self-test`):** **PASS** (exit 0, 21/21 unit + 1A/1B/1C live zöld).

## 6. Verdict: **PASSED & MERGED**

- A Qwen 3.5 9B NVFP4 port és a `Qwen35Dialect` + GDN prefix-checkpoint támogatás minden kaput teljesített, és a Gemma 4 12B regressziós teszt is zöld.
- A Basalt patchek reprodukálhatóan elmentve: `third_party/patches/basalt-qwen35-9b.patch`.
