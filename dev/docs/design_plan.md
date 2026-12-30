# HELIX Local-First Agent Harness — Tervezési Dokumentum (v2)

> [!NOTE]
> Ez a tervezési dokumentum v2 verziója, amelybe beépültek az [agent-harness-design-review.md](file:///f:/HELIX/TOOL/dev/docs/agent-harness-design-review.md) összes kritikus és magas prioritású észrevételei. Kódot csak a **0A fázis** sikeres igazolása után írunk az `AgentCore`-hoz.

---

## 1. Cél és alapelvek

A cél egy **saját, natív C++20 agent harness és munkakörnyezet** a HELIX fejlesztéséhez, amely **consumer GPU-ra (RTX 5070 Ti, 16 GB VRAM)** és gyors lokális modellekre van optimalizálva — VSCode-, OpenCode- vagy Hermes-fork nélkül.

### Tervezési korlátok és mérési szabályok
| Terület | Cél / Szabály |
| :--- | :--- |
| **Alap promptköltség** | `< 1500` token a tényleges chat-sablonnal és a 6 tool sémájával együtt |
| **Statikus prefix (meleg cache)** | `100%` újrafelhasználás változatlan system prompt + tool-lista mellett |
| **Folyamatos munkamenet cache-hit** | `> 85%` rögzített tesztsorozaton: `(újrafelhasznált bemeneti tokenek / összes bemeneti token)` — külön mérve hideg indításra, folyamatos (append-only) munkára és tömörítés utáni első körre |
| **VRAM és offload** | 100% VRAM „Fast” alapmodell (pl. Qwen 3.5 9B NVFP4), 8k / 16k / 32k kontextuson mért valós VRAM-csúcs és 0% CPU/RAM offload |
| **Megszakítási látencia** | Első token előtt is kérhető `cancel(request_id)`; mért idő a megszakítási kérés és az utolsó kibocsátott token / új kérés fogadhatósága között |
| **Első tokenig eltelt idő (TTFT)** | P50 és P95 mérés külön hideg, meleg és tömörítés utáni körökre |
| **Biztonság & visszaállítás** | Minden művelet `PermissionManager` kapun megy át; minden szerkesztés tranzakciós, konfliktus-tudatos `SnapshotManager`-rel védett |

---

## 2. Rendszerarchitektúra

```mermaid
flowchart TD
    UI["CLI / TUI (Fázis 0–1)\nDear ImGui + Vulkan (Fázis 2–3)"] --> CORE["AgentCore (tiszta C++20)"]
    CORE --> SESSION["Session State Machine\nLocate -> Plan -> Edit -> Verify"]
    CORE --> CTX["ContextManager\nAppend-only + naplózott compaction"]
    CORE --> LOOP["LoopGuard\nÁllapot-tudatos + token-stream detektor"]
    CORE --> BUDGET["ExecutionBudget\nLépés-, idő- és tokenkeret"]
    CORE --> TRACE["TraceLogger\nVerziózott JSONL"]

    SESSION --> ROUTER["Tool Dispatcher"]
    ROUTER --> VALID["SchemaValidator\nJSON Schema + call_id"]
    VALID --> PERM["PermissionManager\nJogosultsági mátrix"]
    PERM --> TOOLS["6 Tool (sor + token + bájtlimit)"]
    TOOLS --> SNAP["SnapshotManager\nHash + atomi csere + tranzakciók"]
    SNAP --> WS["HELIX Workspace"]

    CORE --> IF["ILlmBackend"]
    IF --> BASALT["BasaltLocalBackend (in-process C++/CUDA 13)"]
    IF -.-> ALT["Alternatív lokális backend (ha 0A bukik)"]
    IF -.-> CONSENT["Cloud engedélykérés (diff/log előnézet)"]
    CONSENT --> CLOUD["CloudHttpBackend (opcionális)"]

    TRACE --> EVAL["Benchmark (20–30 HELIX feladat)"]
    TRACE --> TRAIN["Offline Training (Unsloth -> .basalt)"]
    TRAIN -.-> BASALT
```

---

## 3. Fő komponensek

### 3.1 `ILlmBackend` életciklus és interfész
Tiszta C++20 absztrakció, amellyel a Core független a konkrét inference motortól:
- **Életciklus:** `load_model(ModelConfig)`, `unload_model()`, `reset_session()`
- **Képességek és kapacitás:** `get_capabilities()` (pl. grammar/structured output, prefix cache, vision), `get_context_capacity()`, `count_tokens(Prompt)`
- **Futtatás és megszakítás:** `generate_stream(RequestId, Prompt, SamplingParams, TokenCallback)`, `cancel(RequestId)` (prefill / első token előtt is működik)
- **Telemetria:** `get_metrics()` — `tokens_per_sec`, `ttft_ms`, `reused_prompt_tokens`, `total_prompt_tokens`, `vram_used_mb`, `vram_peak_mb`. A backend által nem támogatott metrikákat a rendszer explicit `unknown` állapotként jelzi (soha nem hamis `0`).

### 3.2 `ContextManager` és Prefix-Cache fegyelem
- **Append-only alapműködés:** Normál esetben a kontextus csak új üzenetekkel bővül, hogy a prefix-cache végig meleg maradjon.
- **Külön naplózott tömörítés / kivágás:** A sikertelen körök kivágása vagy a kontextus tömörítése nem „csendben” történik, hanem explicit eseményként (mérve az újraépítési költséget tokenben és milliszekundumban).
- **Profilok:** Kezdetben 2 fókuszált projektprofil: `HELIX-Engine` és `CoD1-GSC`. Skillek csak on-demand töltődnek be.

### 3.3 `LoopGuard` (állapot-tudatos) + `ExecutionBudget`
Az ismétlésvizsgálat mindig figyelembe veszi az érintett fájlok verzióját (hash) és a végrehajtás eredményét, így a szabályos *olvasás -> szerkesztés -> visszaolvasás* lánc nem akad fenn:

| Esemény | Reakció |
| :--- | :--- |
| Azonos tool-hívás **változatlan állapotban** | Ismétlés számlálása (2x -> megállítás) |
| Azonos tool-hívás **módosult fájllal / bemenettel** | Engedélyezés |
| Visszatérő fordítási / teszthiba | Diagnosztika és előző javítás összevetése; azonos hiba 2x -> újratervezés / stop |
| `A -> B -> A` fájl-hash állapot | Oszcilláció-detektálás -> stop + visszatekerés |
| Tartós token-ismétlés vagy `<think>` túllépés | Azonnali `cancel(request_id)` |
| Többszöri eredménytelen javítás | Újratervezés vagy felhasználói beavatkozás (opcionálisan felhő felajánlása előnézettel) |

- **`ExecutionBudget`:** Minden feladathoz tartozik kemény **lépés-, idő- és tokenkeret**.

### 3.4 `PermissionManager` (jogosultsági mátrix)
Minden tool-hívás a `SchemaValidator` után kötelezően a `PermissionManager` kapun megy át:

| Művelet | Alapértelmezés |
| :--- | :--- |
| Olvasás és keresés a munkaterületen belül | Automatikus |
| Forráskód módosítása a munkaterületen belül | Automatikus, előzetes tranzakciós pillanatképpel |
| Build és teszt (`helix_action`) | A projektprofilban engedélyezett parancsok |
| Tetszőleges shellparancs (`run_cmd`) vagy fájltörlés | Felhasználói jóváhagyás |
| Írás a munkaterületen kívül | Tiltott |
| Felhőbe továbbítás (`CloudHttpBackend`) | Előzetes, kifejezett engedély — pontosan megmutatva a küldendő kódrészleteket és naplókat |

### 3.5 `ToolKit`, `SchemaValidator` és kimeneti limitek
Minden tool-híváshoz egyedi `call_id` és szigorú **JSON Schema validálás** tartozik. Hibás JSON, ismeretlen argumentum vagy félbeszakadt hívás **nem indít műveletet**.

A sorlimit mellé **token- és bájtlimit** is jár (a teljes kimenet helyi naplóban megmarad, ahonnan a modell további szeletet kérhet):

| Eszköz | Kezdeti kimeneti limit (token) | Megjegyzés |
| :--- | ---: | :--- |
| `read_lines` | `2000` | Sor- + token- + bájtlimit, `outline` mód támogatás |
| `search_code` | `1000` | Találatszám- és sorhossz-korlát |
| `list_dir` | `500` | Szűrt fastruktúra (`.git`, build mappák kizárva) |
| `run_cmd` | `1500` | Determinisztikus hiba-kivonat + shell korlátozások |
| `helix_action` | `2000` | Profilban engedélyezett build/teszt/ellenőrző parancsok |
| `edit_block` | `500` | Csak egyértelmű egyezésnél ír; rövid diff-visszajelzés |

### 3.6 `SnapshotManager` (konfliktus-tudatos visszaállítás)
- Működik Git-követett, módosított és **untracked** fájlokon is.
- Szerkesztés előtt elmenti az eredeti tartalmat és annak hashét; írás előtt újraellenőrzi a fájlt; **atomi fájlcserét** használ.
- A többfájlos műveletek közös tranzakcióhoz tartoznak.
- Ha a fájl az agent szerkesztése óta kívülről is megváltozott (párhuzamos felhasználói munka), visszaállításkor **konfliktust jelez**, és soha nem írja felül a külső változtatásokat.

### 3.7 `TraceLogger`, Benchmark és Offline Fine-Tuning
- **Verziózott naplózás (Fázis 1-től):** modell, kvantálás, prompt- és tool-séma verzió, tokenfogyasztás, fájlváltozások, build/teszt eredmény, felhasználói döntés, megszakítás oka.
- **Reprodukálható benchmark:** 20–30 rögzített kiinduló állapotú HELIX-feladat (mérve: megoldási és fordítási sikerarány, idő, token, loopok száma, hibás edit, VRAM-csúcs).
- **Offline tréning (Fázis 4):** Elkülönített train/eval készlet. DPO-párok azonos kiinduló kontextussal (elutasított/loopoló vs. ellenőrzött, elfogadott folytatás). `Unsloth` / `LLaMA-Factory` QLoRA (16 GB VRAM próba) -> merge HF `safetensors` -> `basalt convert.py` -> `.basalt` NVFP4.

### 3.8 UI és Build Toolchain
- **UI (Fázis 2–3):** **Dear ImGui** (Vulkan backend, ha a HELIX hosszú távú iránya a Vulkan — a döntés Fázis 2-ig halasztható). Fázis 2: Agent Window (chat, diff, élő metrikák, revert, loop-break). Fázis 3: fájlfa, kódnézegető, képmegjelenítő, 3D glTF/OBJ nézegető.
- **Windows toolchain:** MSVC 19.44+, CMake 3.30+, CUDA 13 — kezdetben a Basalt saját Windows presetjével (Visual Studio generátor), a Ninja külön ellenőrzendő.

---

## 4. Ütemterv és kilépési feltételek

| Fázis | Fókusz | Kilépési feltétel (Gate) |
| :--- | :--- | :--- |
| **0A** | **Basalt + Qwen 3.5 9B NVFP4 próba** | Rögzített Basalt commit és checkpoint; natív Windows build; sikeres konverzió; 8k/16k/32k VRAM-csúcs és 0% offload igazolva RTX 5070 Ti-n; tokenizálás és tool-call formátum rendben. *(Ha bukik: döntés Basalt-adapter vs. alternatív lokális backend között az AgentCore előtt.)* |
| **0B** | **`ILlmBackend` + minimal CLI** | Streaming, `cancel(request_id)` (első token előtt is) és meleg prefix-cache újrafelhasználás mérhetően működik. |
| **0C** | **Strukturált eszközhívások** | Mind a 6 tool sémája tesztelve `SchemaValidator`-ral; hibás/félbeszakadt JSON nem fut le; grammar-constrained mód hatása mérve (ha támogatott). |
| **1A** | **`AgentCore` + read-only toolok** | Önálló kódkeresés, elemzés (`HELIX-Engine`, `CoD1-GSC` profilok), `<1500` alap token-költség. |
| **1B** | **Szerkesztés, `SnapshotManager`, `PermissionManager`** | Tranzakciós szerkesztés és visszaállítás külső változtatások megőrzésével; jogosultsági mátrix élesben. |
| **1C** | **Build/verify, `LoopGuard`, `TraceLogger`, Benchmark** | Valós HELIX-feladatok futnak a 20–30 feladatból álló benchmarkon; **1–2 hét napi használat** a workflow beállításához. |
| **2** | **Dear ImGui Agent Window + `CloudHttpBackend`** | Natív ablak napi munkára használható (élő cache/VRAM/token/s, diff, revert, felhő consent előnézettel). |
| **3** | **IDE panelek + Kép- és 3D modellmegjelenítő** | HELIX kód, képek/renderek és 3D assetek közvetlenül az appból ellenőrizhetők. |
| **4** | **Offline Fine-Tuning Loop (`Unsloth` -> `.basalt`)** | Elkülönített tesztkészleten mérhető javulás a benchmarkon. |
| **5** | *(Opcionális)* **Blood port** | Külön döntés a stabil, bizonyított specifikáció alapján. |
