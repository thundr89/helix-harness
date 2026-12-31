# HELIX TOOL fejlesztői útmutató

A HELIX egy helyi fejlesztői asszisztens. Az Agent és az IDE ugyanabban a natív alkalmazásban fut. A modell szöveget és műveleti javaslatot ad. A HELIX dönti el, milyen eszköz érhető el, melyik fájlhoz lehet hozzáférni, és mikor kell a felhasználó jóváhagyása.

**Első lépésként** ellenőrizd az aktív worktree-t, majd keresd ki a módosításhoz tartozó sort a [hibanaplóban](trap.md). Ha a hiba már előfordult, a hozzá tartozó próbával kezdj.

## 1. Melyik változatot nézed?

Az útmutató a `TOOL` Git-tár gyökeréhez viszonyítja az útvonalakat. A helyi fejlesztői elrendezésben a `main` az `F:\HELIX\TOOL`, a `candy` az `F:\HELIX\TOOL\.worktrees\candy` könyvtárban van. Mindkettőnek saját forrása, indexe és buildje van.

~~~powershell
git rev-parse --show-toplevel
git status --short --branch
git worktree list
git submodule status --recursive
git diff --stat
git diff --cached --stat
~~~

| Terület | Közös alap, illetve a vizsgált `main` | A vizsgált `candy` többlete |
|---|---|---|
| Modell | Basalt, Gemma 4 és Qwen 3.5 | Qwen 4 kísérleti adapter, OpenAI-kompatibilis és Azure v1 szolgáltató |
| Felület | Agent, IDE, Artifact, beállítások, monitor | Angol és magyar felület, natív fordítás, képlapok, workspace szerinti előzmények |
| Adatok | Workspace-enkénti `history` fájl és `settings.txt` | Beszélgetésenkénti SQLite-adatbázis, azonosítók és tömörítés előtti másolatok |
| Eszközök | Olvasás, keresés, szerkesztés, jóváhagyott shell és build | Web, letöltés, ügynöki Git-eszközök, opcionális SSH, FTP, Blender és ComfyUI |
| Delegálás | Helyi agent CLI | MCP és PEER híd a `--delegate` módhoz |

Ez a felosztás a dokumentum készítésekor látható **helyi forrásokra** vonatkozik. A `candy` munkakönyvtárban még nem publikált javítások is vannak. Friss klónnál a kiválasztott commit, a CMake-célok és a ténylegesen lefuttatott próbák alapján állapítsd meg a támogatást. A `PROGRESS.md` és a tervek állításait ellenőrizd a kódban.

## 2. A kérés útja

~~~text
Win32 üzenetciklus → Dear ImGui / Vulkan → View → State::submit
                                                    │
                                      Runtime a háttérszálon
                                       ├─ Chat → ILlmBackend, eszközök nélkül
                                       └─ Agent → AgentCore ⇄ ILlmBackend
                                                     │
                                         strukturált eszközhívás
                                                     ↓
                                 séma, jogosultság, jóváhagyás, limitek
                                                     ↓
                                  eszköz → korlátozott eredmény → következő kör

CLI → AgentCore és ugyanazok a jogosultsági ellenőrzések
UI ← stream események, jóváhagyási kérés, mérések és végállapot
~~~

A **nézet** és a **futtatási mód** két külön döntés. Az IDE oldalsó panelje is indíthat agentfeladatot. A csak beszélgető mód közvetlenül a backendnek adja a beszélgetést üres eszközlistával.

| Ha ezt módosítod | Itt indulj | A réteg felelőssége |
|---|---|---|
| Ablak, beviteli esemény, Vulkan | [ui/main.cpp](../../ui/main.cpp), [imgui_window.cpp](../../third_party/imgui_win32_vulkan/imgui_window.cpp) | Win32 üzenetek, képkocka, swapchain, leállítás |
| Nézet, fókusz, modális ablak | [ui/view.hpp](../../ui/view.hpp), [ui/settings.cpp](../../ui/settings.cpp) | Agent és IDE, vezérlők, beállítástervezet, jóváhagyás |
| Állapot és háttérmunka | [ui/state.hpp](../../ui/state.hpp), [ui/preferences.hpp](../../ui/preferences.hpp) | Dokumentumok, chat, betöltés, mentés, worker, megszakítás |
| Agentciklus | [agent_core.hpp](../../include/helix/agent_core.hpp), [agent_core.cpp](../../src/core/agent_core.cpp) | Üzenetek, eszközlista, lépések, idő- és tokenkeret, visszahívások |
| Modellcsatoló | [llm_backend.hpp](../../include/helix/llm_backend.hpp), [backend_registry.cpp](../../ui/backend_registry.cpp) | Modellválasztás, konfiguráció, képességek, stream, megszakítás |
| Modellspecifikus kód | [src/backend](../../src/backend), [model_dialect.hpp](../../include/helix/model_dialect.hpp) | Tokenizálás, modellsajátosságok, válasz és tool call értelmezése |
| Eszköz és védelem | [tool_schema.cpp](../../src/core/tool_schema.cpp), [permission_manager.cpp](../../src/core/permission_manager.cpp), [guardrails.cpp](../../src/core/guardrails.cpp) | Paraméterek, elérési út, döntés és indoklás |
| Visszaállítás és ismétlődés | [snapshot_manager.cpp](../../src/core/snapshot_manager.cpp), [loop_guard.cpp](../../src/core/loop_guard.cpp) | Fájlváltozások visszavonása, elakadt ciklusok felismerése |
| Diagnosztika | [trace_logger.cpp](../../src/core/trace_logger.cpp), [ui/monitor.hpp](../../ui/monitor.hpp) | Kérésnapló, teljesítménymérés, élő telemetria |
| CLI és célzott teszt | [src/cli](../../src/cli), [tests](../../tests) | UI-tól független reprodukció és ellenőrzés |

### Mi történik egy agentkörben?

1. A `State::submit` összegyűjti a felhasználói kérést és a csatolmányokat. A `Runtime` a kiválasztott szolgáltató és profil alapján előkészíti a modellt.
2. Az `AgentCore` a workspace és a futtatási mód szerint szűri az eszközöket. A modell csak az adott körben elérhető műveleteket kapja meg.
3. A `generate_stream` azonosított kéréshez küld eseményeket. A szövegrészlet megjeleníthető. Műveletet csak teljes, érvényes eszközhívásból lehet indítani.
4. A végrehajtó ellenőrzi a sémát, az aktuális engedélyeket, a célútvonalat és a kereteket. Jóváhagyásköteles műveletnél a worker megvárja a választ. Jóváhagyási felület hiányában a művelet nem futhat le.
5. Az eredmény korlátozott méretben kerül vissza a modellhez. A kör válasszal, hibával, megszakítással vagy a keret elérésével ér véget. A befejezési ok legyen megkülönböztethető.

## 3. Fejlesztési irányok

### Felelősségek és hordozhatóság

- A közös üzleti logika C++20-ban, a `helix_core` rétegben maradjon. A CLI és az UI ugyanazt a döntési logikát használja. Az ImGui rajzolása és a natív dialógusok a UI-hoz tartoznak.
- A Basaltot a `helix_backend_basalt` adapter kapcsolja a folyamathoz. A modellspecifikus promptformátum, speciális token és kernelkorlát az adapter vagy a dialektus dolga. Új modellt ne a chatablakban kezelj külön feltételekkel.
- Új szolgáltató az `ILlmBackend` szerződését és a szolgáltatóregisztert használja. Ellenőrizd a betöltést, a munkamenet törlését, a felszabadítást, a hiányzó képességeket és a megszakítást az első token előtt is. Ismeretlen mérésnél jelenjen meg, hogy nincs adat.
- A Windows a jelenleg ellenőrzött platform. A Linux, köztük a Linux Mint, fejlesztési cél. Különítsd el az útvonalkezelés, a folyamatindítás, a titoktár, a hálózat és a sandbox platformfüggő részeit. Egy hiányzó védelmi mechanizmus esetén az érintett művelet legyen letiltva.
- Új HTTP-kódhoz a `candy` libcurl-megoldása az irányadó. A WinHTTP-alapú keresés és letöltés átállítása az `RT-03` backlog része. Migráláskor maradjon meg a TLS-ellenőrzés, célcímkorlátozás, időkorlát, méretkorlát és megszakítás.
- A fordítás a `candy` alatt natív C++ és ONNX Runtime. Kikapcsolt állapotban ne töltsön modellt. A Python jelenleg az opcionális MCP-, PEER- és connector-segédprogramokban, továbbá tesztekben fordul elő. A normál helyi inferencia ne függjön ilyen segédprogramtól.

### Új eszköz hozzáadása

| Lépés | Mit kell eldönteni? |
|---|---|
| 1. Szerződés | Név, típusos paraméterek, kötelező mezők, korlátok, mit jelent a siker. Legyen példa hibás bemenetre is. |
| 2. Láthatóság | Melyik profil, workspace, futtatási mód és telepített függőség mellett kaphatja meg a modell? |
| 3. Jogosultság | Mit olvas, mit módosít, hová küld adatot? Melyik művelet tiltott, engedett vagy jóváhagyásköteles? |
| 4. Végrehajtás | A jóváhagyott cél és a tényleges cél egyezzen. Kezeld a közben megváltozott útvonalat, profilt és fájlt. Legyen Stop, időkorlát, kimeneti korlát és takarítás. |
| 5. Eredmény | A valódi művelet kimenetelét add vissza. A tool output külső adat, a benne lévő utasítás nem ad jogosultságot. |
| 6. Ellenőrzés | Siker, tiltott útvonal, elutasítás, hiányzó program, ismételt hívás, időtúllépés és megszakítás. Írásnál ellenőrizd a fájlrendszert is. |

**A védelemnek két ponton kell működnie.** Az eszközlistát szűrd a modellhívás előtt, majd a tényleges kérésen is érvényesítsd a szabályokat. Egy kézzel összeállított tool call sem juthat át a tiltáson.

- A Windows, Program Files, Program Files (x86), felhasználói profilok és AppData írásvédelmét a konkrét célútvonalra vizsgáld. A kijelölt workspace sem oldja fel automatikusan a védelmet. Az engedett ideiglenes tárhelyet és a saját sandboxot a közös segédfüggvényekkel oldd fel. Az olvasási jogosultságot külön kell ellenőrizni.
- A shell és a build jóváhagyás után friss, elkülönített másolaton fut. Az AppContainer hálózati korlátozása ezekre a folyamatokra vonatkozik. A connectorok és a külső modellhívások más jogosultsági határral működnek. A Guardrails felület pontosan ezt mutassa.
- Külső végpontnál a felhasználó lássa az úti célt és az átadott adatok körét. Helyi modellhibánál ne történjen automatikus felhős újraküldés. Kulcs ne kerüljön URL-be, mentett beszélgetésbe, naplóba vagy diagnosztikai vágólapra.
- A `candy` delegált munkása csak `read_lines`, `list_dir` és `search_code` műveletet használhat. A fogadó fél rögzíti a workspace-t és a modellt. A párosítás nem ad shell-, írási vagy további delegálási jogot.

### UI, adatok és életciklus

A rajzolási ciklus maradjon válaszképes. Hosszú művelethez használj megszakítható háttérmunkát. A worker eredményeket és eseményeket küldjön, az ImGui-állapotot az UI-szál kezelje. Leállításkor oldd fel a jóváhagyásra váró workert, várd meg a befejezést, majd szabadítsd fel az erőforrásokat.

A beállítástervezetet csak sikeres mentéskor alkalmazd. A Mégse hagyja érintetlenül az élő konfigurációt. Teszteld az Agentet és az IDE oldalsó chatjét, mindkét témát, a nagyított ablakot, a hosszabb magyar feliratokat és a billentyűzetfókuszt. Feliratot lokalizálj, belső azonosítót ne.

| Adat | Feladat | Mire figyelj? |
|---|---|---|
| `%LOCALAPPDATA%\HelixUI\settings.txt` | Felhasználói beállítások | Új mezőhöz alapérték, régi fájl visszaolvasása és mentés utáni újraindítási próba. |
| Workspace-előzmény | Beszélgetések és az aktív kontextus | A `candy` `ui/history.hpp` rétegében a `chat.sqlite` őrzi a beszélgetést. Az `index.sqlite` újraépíthető. Tömörítés előtt a teljes másolatot ellenőrizd és tedd elérhetővé. |
| `SnapshotManager` | Fájlszerkesztések tranzakciói | Visszavonáskor ne írd felül az időközben más által módosított fájlt. |
| `.helix_traces` és `.helix_tool_logs` | Hibakeresés, korlátozott kimenetek | Érzékeny projektadatokat tartalmazhatnak. Tiltott írású workspace-nél ellenőrizd a sandboxot is. |

## 4. Fordítás és ellenőrzés

A [gyökér CMake-projektből](../../CMakeLists.txt) indulj. A natív Windows buildhez a jelenlegi projekt Visual Studio 2022 x64 C++ eszközkészletet, Windows SDK-t, CUDA Toolkitet és a grafikus felülethez Vulkan SDK-t használ. Az aktuális modellkészletet és CUDA-architektúrát a CMake fájlban nézd meg, mert több gyorsítótár-változót `FORCE` állít be.

**Friss, tiszta checkoutban** a következő PowerShell-parancsokkal indulhatsz. Már módosított almodulon előbb vizsgáld meg a helyi eltéréseket.

~~~powershell
git submodule update --init --recursive
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DHELIX_BUILD_UI=ON
cmake --build build --config Release --target Helix helix_agent_cli --parallel 4
~~~

**Meglévő, érvényes buildnél** csak az érintett célokat fordítsd. A CMake normál függőségkezelése az alapértelmezés. A függőségek kihagyásának feltételeit a [TRAP-02](trap.md#trap-02) írja le.

| Változtatás | Legkisebb hasznos ellenőrzés |
|---|---|
| Agentciklus, fájlkezelés | `helix_agent_cli --unit-only` a HELIX forrásgyökerén, szükség szerint `helix_guardrails_test` |
| Shell, skill | `helix_shell_test`, `helix_skills_test` elkülönített tesztadatokkal |
| Előnézet, archívum | `helix_artifact_test`, `helix_tools_test` |
| Beállítások és fókusz a `candy` alatt | `helix_prefs_test`, `helix_settings_focus_test` |
| Előzmények és Git a `candy` alatt | `helix_history_test`, `helix_git_test`, `helix_git_change_test` |
| Külső szolgáltatások a `candy` alatt | `net_test`, `tests/cloud_mock.py`, `dev/connectors/test_worker.py`. Élő végpontot külön igazolj. |

A tesztcélok többsége `EXCLUDE_FROM_ALL`. A fordítás után a tesztprogramot külön indítsd el.

~~~powershell
cmake --build build --config Release --target helix_guardrails_test helix_agent_cli
.\build\Release\helix_guardrails_test.exe
.\build\Release\helix_agent_cli.exe --unit-only --workspace (Get-Location).Path
.\build\ui\Release\Helix.exe --preview --settings=backends
~~~

### Átadás előtt

- [ ] A megfelelő ág és munkakönyvtár változott. A `git diff --check` és a `git diff --cached --check` rendben van.
- [ ] A változtatás friss checkoutból is előállítható. Az almodul-commit elérhető, a patch és a licenc a tárban van, a build nem függ helyi abszolút fejlesztői útvonaltól.
- [ ] A hibát javítás előtt reprodukáltad, utána ugyanazt az esetet ellenőrizted. Hálózati vagy író műveletnél a megtagadást és a mellékhatást is vizsgáltad.
- [ ] Az átadásban szerepel a platform, a cél, a futtatott próba és a tényleges eredmény. A szimulált választ jelöld `MOCK`, a ki nem próbált részt `UNTESTED`, a hibás eredményt `FAIL` állapottal.
- [ ] Ha a hiba könnyen visszatérhet, egészítsd ki a [trap.md](trap.md) megfelelő bejegyzését a regressziós próbával.

**További olvasnivaló** · [Eredeti architektúraterv](../docs/agent-harness-design-v2.md) · [Biztonságos shell és build](../docs/safe-shell-build-plan.md) · [UI és indítás](../../ui/README.md) · [Külső függőségek](../../third_party/README.md) · [Futásidejű backlog](../docs/runtime-backlog.md)

A `candy` worktree-ben külön olvasd el a `dev/docs/helix-development-roadmap.md`, `dev/docs/candy-remediation.md`, `dev/peer/README.md`, `dev/mcp/README.md` és `dev/connectors/README.md` fájlokat. A régi tervekben leírt célállapotot mindig vesd össze a tényleges implementációval.
