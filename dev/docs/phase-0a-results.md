# Fázis 0A — Mérési jegyzőkönyv (Gemma 4 12B NVFP4-F8)

- **Dátum:** 2026-12-30
- **Basalt commit:** `0ef033aee23e0db36a6c0f85b23f7b13fe97d952` (`v0.12.0-225-g0ef033aee`)
- **Build:** Windows x64, Visual Studio 17 2022, MSVC `19.44.35214.0`, CUDA `13.0.88` (`sm_120`), CMake `4.1.1`, `BASALT_MODELS=gemma4;qwen35`
- **Hardver:** NVIDIA GeForce RTX 5070 Ti (`16 303 MiB` VRAM, Driver `610.88`, cuBLAS `13.1.0`, Power Limit `250 W`), 31 GiB RAM
- **Modell pack:** `E:\basalt-v0.11.0-windows-x64\bin\models\Gemma-4-12B-it-NVFP4-F8.basalt` (`geoffsym/google_gemma-4-12B-it-basalt`, ~9.94 GiB, FP8 attention + NVFP4 MLP + beépített assistant drafter)

---

## 1. `--gpu-plan` VRAM-mérések (`--kv fp8 --kv-pool full --max-running 1`)

| Kontextus | Mód | Verdict | Free (MiB) | Weights (MiB) | Reserve (MiB) | Workspace (MiB) | KV bytes / full (MiB) | Used (MiB) | Host experts | Host pinned (MiB) |
|---:|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 8 192 | `spec 0` | `fits` | 14 127 | 7 989 | 1 024 | 878 | 530 / 544 | 9 397 | 0 | 1 920 |
| 8 192 | `spec 7` | `fits` | 14 125 | 8 394 | 1 024 | 878 | 530 / 544 | 9 802 | 0 | 1 920 |
| 16 384 | `spec 0` | `fits` | 14 125 | 7 989 | 1 024 | 878 | 562 / 576 | 9 429 | 0 | 1 920 |
| 16 384 | `spec 7` | `fits` | 14 133 | 8 394 | 1 024 | 878 | 562 / 576 | 9 834 | 0 | 1 920 |
| 32 768 | `spec 0` | `fits` | 14 137 | 7 989 | 1 024 | 878 | 626 / 640 | 9 493 | 0 | 1 920 |
| 32 768 | `spec 7` | `fits` | 14 158 | 8 394 | 1 024 | 878 | 626 / 640 | 9 899 | 0 | 1 920 |

- **Megjegyzés:** `largest_context` mind FP16, mind FP8, mind NVFP4 KV-val `262 144` (`fits`).
- **Tervezhető VRAM-maradék (32k FP8 KV, `spec 7`):** `14 158 - 9 899 = 4 259 MiB` a tartalékkal együtt; az `1 024 MiB` Basalt-tartalékon túl **`3 235 MiB` (`3.16 GiB`)** tervezhető (tényleges csúcsot 0B-ben prefill+decode és HELIX-terhelés alatt is mérjük).
- **Offload:** 0 expert a hoston; a `1 920 MiB` pinned host RAM a BF16 token-embedding.

---

## 2. `basalt-bench` teljesítménymérés (`32k`, `--kv fp8 --kv-pool full`, `spec 7`)

- **Súlybetöltés:** `9.9 GiB` — **5 s** (`engine ready`: **7 s**)

| Teszt | Sebesség (tok/s) | Drafter accept % | Draft len | Megjegyzés |
|---|---:|---:|---:|---|
| `pp16384` | **7 090** (wall: 6 988) | — | — | 16 342 token (~2.3 s) |
| `pp32768` | **5 311** (wall: 5 287) | — | — | 32 667 token (~6.1 s) |
| `tg conv` | **171** (170.9) | 43.4% | 4.88 | 904 token |
| `tg struct` | **330** (329.9) | 97.8% | 5.96 | 8 192 token |
| `tg grammar` | **145** (145.4) | 46.6% | 3.32 | 706 token (JSON Schema + `--grammar`) |

---

## 3. Prefix-cache és `cancel` mérés (`basalt serve`, Gemma 4 12B NVFP4-F8, 32k FP8 KV)

- **Szerver indulás (`/health` `loaded: true`):** **9.81 s**
- **Teszt forgatókönyv:** ~1.7k token statikus HELIX system prompt + 3 append-only kör, majd stream megszakítás 15 chunk után és azonnali recovery kérés.

| Kör | Típus | TTFT (ms) | Teljes idő (ms) | Prompt token | Cached token | Cache hit % |
|---:|---|---:|---:|---:|---:|---:|
| 1 | Hideg | 279.0 | 585.5 | 1 754 | 0 | 0.00% |
| 2 | Meleg (append) | **130.6** | 420.5 | 1 814 | 1 751 | **96.53%** |
| 3 | Meleg (append) | **132.1** | 474.2 | 1 870 | 1 811 | **96.84%** |
| 4 | Cancel (15 chunk után) | 108.3 | 378.4 | — | — | `close_ms: 0.06` |
| 5 | Post-cancel recovery | **186.2** | 241.5 | 1 940 | 1 867 | **96.24%** |

### Fázis 0A Verdict: **PASSED (Gemma 4 12B NVFP4-F8)**
- A **Gemma 4 12B NVFP4-F8** (`0ef033aee`) minden 0A kilépési feltételt bőven teljesít az RTX 5070 Ti-on (9.67 GiB VRAM 32k FP8 KV + drafter mellett, 0% expert offload, 145–330 tok/s, >96% prefix-cache hit, tiszta cancel + recovery).
- **Megfigyelés 0B-hez:** A Gemma 4 alapból `reasoning_content`-et is bocsát ki, ezért az `ILlmBackend` `SamplingParams`-ban külön kezelni kell a reasoning/thinking vezérlést és a `<think>` token-sapkát.
- **Qwen 3.5 9B:** Külön, opcionális kompatibilitási feladat marad (a 3 érintett Basalt kódhely + paritás-teszt), nem blokkolja a 0B indulását.
