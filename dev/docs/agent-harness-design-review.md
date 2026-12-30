# HELIX Local-First Agent Harness – architektúra-review

**Értékelés: 7/10.** A C++20-as mag, a kis promptköltség és a CLI-vel induló fejlesztés jó alap. Elsőként a Basalt és a Qwen 3.5 9B NVFP4 együttműködését kell igazolni a célgépen. A fájlírás és a parancsfuttatás bevezetése előtt a jogosultságokról és a visszaállításról is dönteni kell.

Az áttekintés a [helyi tervezési dokumentum](file:///C:/Users/tothd/.gemini/antigravity/brain/f9cf4f4d-a21c-422c-ad72-89346d3745b4/design_plan.md) 1–5. fejezetére vonatkozik. A hivatkozás az eredeti gépen érvényes. A következő mérési célok javaslatok. GPU-s benchmark és próbakonverzió nem történt.

## Kritikus kérdések

### 1. A konkrét modell támogatása még nyitott kérdés

**Érintett részek** — 3.1, 3.5, 0. és 4. fázis

Az ellenőrzött [Basalt-modelllistán](https://github.com/jesdga95/basalt#models) nem szerepelt a Qwen 3.5 9B. A [fejlesztői útmutató](https://github.com/jesdga95/basalt/blob/main/docs/architecture/adding-a-model.md) leírja a Qwen 3.5 családhoz használható közös dense implementációt. Ebből még nem derül ki, hogy a kiválasztott 9B checkpoint konvertálható és helyesen fut-e a tervezett kvantálással.

A **0A fázisban** önálló próbával döntenék az integrációról.

1. Rögzítsük a Basalt commitját, a checkpoint pontos azonosítóját, a konverter verzióját és a build beállításait.
2. Készítsünk natív Windows buildet, majd konvertáljuk és töltsük be a modellt.
3. Rögzített bemeneteken ellenőrizzük a tokenizálást, a válaszok helyességét és a tool-hívások formátumát.
4. Az RTX 5070 Ti-n 8k, 16k és 32k kontextus mellett mérjük a teljes VRAM-csúcsot és ellenőrizzük az offloadot. A súlyok becsült mérete önmagában kevés a memóriaigény meghatározásához.
5. Próbáljuk ki a streamelést, a megszakítást és a következő kérés cache-újrafelhasználását.

Ha a 9B modell nem fut megfelelően, az AgentCore bekötése előtt döntsünk a Basalt-adapter fejlesztése és egy másik lokális backend között.

### 2. A 85%-os cache-célhoz mérési szabály kell

**Érintett részek** — 1, 3.2, 0. fázis

Ha egy 10 000 tokenes bemenetből csak az 1500 tokenes statikus prefix használható újra, a találati arány 15%. A korábbi körök törlése a szerkesztési pont utáni prefix újrafelhasználását is megszakíthatja.

A modellnek küldött előzmény normál esetben új üzenetekkel bővüljön. A sikertelen körök kivágása és a tömörítés legyen külön naplózott esemény. A mérésben a ténylegesen újrafelhasznált bemeneti tokenek összegét osszuk el az összes bemeneti token számával. A hideg indítást, a folyamatos munkát és a tömörítés utáni első kérést külön értékeljük.

| Metrika | Javasolt cél vagy mérés |
|---|---|
| Változatlan statikus prefix, meleg cache | 100% újrafelhasználás |
| Teljes bemenet, folyamatos munkamenet | >85% a rögzített tesztsorozaton |
| Alap promptköltség | <1500 token a tényleges sablonnal és tool-sémákkal |
| Tömörítés utáni újraépítés | Újraszámolt tokenek és eltelt idő |
| Első tokenig eltelt idő | P50 és P95 |

### 3. A végrehajtási jogosultságok hiányoznak

**Érintett részek** — 3.1, 3.3, 1. és 2. fázis

A `PermissionManager` minden műveletet a végrehajtás előtt ellenőrizzen. Az alábbiak javasolt alapértékek.

| Művelet | Alapértelmezés |
|---|---|
| Olvasás és keresés a munkaterületen | Automatikus |
| Forráskód módosítása | Automatikus, előzetes pillanatképpel |
| Build és teszt | A projektprofilban engedélyezett műveletek |
| Tetszőleges shellparancs vagy fájltörlés | Felhasználói jóváhagyás |
| Írás a munkaterületen kívül | Tiltott |
| Felhőbe továbbítás | Előzetes, kifejezett engedély |

Két sikertelen lokális próbálkozás után a rendszer felajánlhatja a felhő használatát. A döntéshez mutassa meg, mely kódrészleteket és naplókat küldené el. A shellből indított folyamatokra is érvényesíteni kell a vállalt korlátozásokat.

## Magas prioritású módosítások

### 4. A backend életciklusa és képességei

A 3.1-ben szereplő `ILlmBackend` egészülhet ki a `load_model` párjaként az `unload_model()` művelettel, továbbá a `count_tokens()`, `cancel(request_id)`, `reset_session()`, `get_capabilities()` és `get_context_capacity()` hívásokkal.

A megszakítás legyen kérhető az első token előtt is. A 0 ms-os ígéret helyett mérjük a kérés és az utolsó kibocsátott token közötti időt, valamint azt, mikor fogadható új kérés. A nem elérhető backendmetrikákat a felület jelölje ismeretlenként.

### 5. A LoopGuard vegye figyelembe az állapotváltozást

A 3.2 szerinti ismétlésvizsgálat egy szabályos olvasás → szerkesztés → visszaolvasás folyamatot is leállíthat. Az ismétlésszámláló a releváns fájlok verzióját és a végrehajtás eredményét is vegye figyelembe.

| Esemény | Javasolt reakció |
|---|---|
| Azonos hívás változatlan állapotban | Ismétlés számlálása |
| Azonos hívás módosult bemenettel | Engedélyezés |
| Visszatérő fordítási hiba | A diagnosztika és az előző javítás összevetése |
| A → B → A fájlállapot | Oszcilláció vizsgálata |
| Tartós tokenismétlés | Generálás megszakítása |
| Többszöri eredménytelen javítás | Újratervezés vagy megállás |

A teljes feladatra is legyen lépés-, idő- és tokenkeret.

### 6. A sorlimit mellé token- és bájtlimit kell

A 3.3 szerinti 200 sor akár egyetlen hosszú JSON-sor esetén is túllépheti a kontextuskeretet. A teljes kimenetet helyi naplóban lehet megőrizni, a modell pedig kérhessen további részleteket.

| Eszköz | Javasolt kezdeti kimeneti limit tokenben |
|---|---:|
| `read_lines` | 2000 |
| `search_code` | 1000 |
| `list_dir` | 500 |
| `run_cmd` | 1500 |
| `helix_action` | 2000 |
| `edit_block` | 500 |

### 7. A visszaállítás őrizze meg a párhuzamos munkát

A 3.3 és 3.4 szerinti visszaállítást módosított és Git által nem követett fájlokon is tesztelni kell. Az `edit_block` csak egyértelmű egyezésnél írjon. A rendszer mentse az eredeti tartalmat és annak hashét, írás előtt ellenőrizze újra a fájlt, majd használjon atomi fájlcserét.

A többfájlos műveletek közös tranzakcióhoz tartozzanak. Ha az agent módosítása óta valaki más is szerkesztett egy fájlt, visszaállításkor a rendszer jelezzen konfliktust, és őrizze meg a közben keletkezett változásokat.

## További javaslatok

### 8. Strukturált eszközhívások

Már a 0. fázisban próbáljuk ki mind a hat eszköz sémáját. Minden híváshoz tartozzon egyedi azonosító és JSON Schema szerinti validálás. A hibás JSON, az ismeretlen argumentum és a félbeszakadt hívás ne indítson műveletet. Ha a backend támogatja, mérjük meg a nyelvtannal korlátozott generálás hatását is.

### 9. Fine-tuning és adatgyűjtés

A 16 GB-os tréning és a merge után végzett konverzió megvalósíthatósága külön próbát igényel. A `TraceLogger` az 1. fázistól rögzítse a modell, a kvantálás, a prompt és a tool-sémák verzióját, a tokenfogyasztást, a fájlváltozásokat, a build és a tesztek eredményét, a felhasználói döntést és a megszakítás okát.

A tanító- és kiértékelési feladatokat különítsük el. DPO-párhoz azonos kiinduló kontextus mellett legyen elutasított és ellenőrzött, elfogadott folytatás.

### 10. Reprodukálható benchmark

Indulásként 20–30 HELIX-feladatot javaslok rögzített kiinduló állapottal és ellenőrizhető eredménnyel. Mérjük a megoldási és fordítási sikerarányt, a feladatonkénti időt és tokenfogyasztást, az ismétlődő köröket, a hibás fájlmódosításokat és a VRAM-csúcsot.

## Javasolt architektúra

```mermaid
flowchart TD
    UI[CLI / Dear ImGui] --> CORE[AgentCore]
    CORE --> SESSION[Session State Machine]
    CORE --> CTX[Context Manager]
    CORE --> LOOP[LoopGuard]
    CORE --> TRACE[Trace Logger]
    CORE --> BUDGET[Execution Budget]
    SESSION --> ROUTER[Tool Dispatcher]
    ROUTER --> VALID[Schema Validator]
    VALID --> PERM[Permission Manager]
    PERM --> TOOLS[6 Tools]
    TOOLS --> SNAP[Snapshot Manager]
    SNAP --> WS[HELIX Workspace]
    CORE --> IF[ILlmBackend]
    IF --> BASALT[Basalt Local]
    IF -.-> LOCAL[Alternative Local Backend]
    IF -.-> CONSENT[Cloud permission check]
    CONSENT --> CLOUD[Optional Cloud Backend]
    TRACE --> EVAL[Benchmark / Evaluation]
    TRACE --> TRAIN[Offline Training]
```

## Válasz a négy nyitott kérdésre

| Kérdés | Javaslat |
|---|---|
| Grafikai backend | Vulkan, ha ez a HELIX hosszú távú grafikai iránya. A döntés a 2. fázisig halasztható. |
| Basalt integráció | API-vizsgálat és önálló próba után in-process integráció. |
| Első projektprofilok | `HELIX-Engine` és `CoD1-GSC`. |
| Windows toolchain | MSVC, CMake és CUDA 13, kezdetben a Basalt Windows presetjével. A Ninját külön ellenőrizném. |

Az áttekintéskor a [Basalt buildkövetelményei](https://github.com/jesdga95/basalt#requirements) Windows alatt MSVC 19.44+, CUDA 13 és a presetekhez CMake 3.30+ verziót írtak elő. A Windows preset Visual Studio generátort használt. A vizsgált HELIX munkaterületen nem találtam a grafikai backend azonosítására alkalmas C++-forrást vagy CMake-projektet.

## Javasolt ütemterv

| Fázis | Feladat | Kilépési feltétel |
|---|---|---|
| 0A | Basalt és modell | A konkrét 9B modell igazoltan fut a célgépen, dokumentált memóriaigénnyel. |
| 0B | Backend és CLI | A streaming, a megszakítás és a cache viselkedése mérhető. |
| 0C | Eszközhívások | Mind a hat séma tesztelt, hibás és félbeszakadt hívás nem fut le. |
| 1A | AgentCore és olvasási műveletek | Önálló kódkeresés és elemzés működik. |
| 1B | Szerkesztés, pillanatképek, jogosultságok | A visszaállítás megőrzi a külső változtatásokat. |
| 1C | Build, ellenőrzés és LoopGuard | Valós fejlesztési feladatok eredményei reprodukálhatók. |
| 2 | Dear ImGui | Az ablak napi munkára használható. |
| 3 | Asset- és modellnézegetők | HELIX-kód és assetek az alkalmazáson belül ellenőrizhetők. |
| 4 | Fine-tuning | Elkülönített tesztkészleten mérhető javulás. |
| 5 | Opcionális Blood port | Külön döntés a stabil specifikáció alapján. |

## Összesített értékelés

| Terület | Pontszám |
|---|---:|
| Alapkoncepció | 9/10 |
| Modularitás | 8/10 |
| Tokenhatékonyság | 8/10 |
| Inference megvalósíthatósága | 6/10 |
| Loopvédelem | 7/10 |
| Jogosultságkezelés | 3/10 |
| Tesztelhetőség | 5/10 |
| Fejlesztési ütemezés | 8/10 |

**Következő döntés** — A 0A mérési eredményei alapján válasszuk ki az első lokális backendet. A felület és a tréning részletei ettől függetlenül később véglegesíthetők.
