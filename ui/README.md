# HELIX UI

A natív Windows x64 felület C++20, Dear ImGui, Win32 és Vulkan használatával készült. A két fő nézet egy ablakban használható. A felső kapcsolóval válthatsz közöttük. Az IDE-ben külön, átméretezhető Agent panel is van.

## Indítás

A TOOL könyvtárban futtasd a következő parancsot.

~~~powershell
.\build\ui\Release\Helix.exe
~~~

A --ide kapcsoló a szerkesztőt nyitja meg, a --dark a sötét témát választja. A felület angol nyelvű. Az előnézetek a futó Vulkan alkalmazásból készültek.

## Artifact panel

Az Agent nézetben a **Ctrl+Shift+A** nyitja meg a jobb oldali előnézetet. A [mintadokumentum](ARTIFACT.md) bemutatja a támogatott Markdown-elemeket és a képnézet használatát. A [próbaindító](preview-artifact.cmd) a Release buildet nyitja meg a mintával, a mentett beszélgetések és beállítások betöltése és mentése nélkül.

A Vulkan-próba a tényleges megjelenítővel ellenőrzi a Markdownba ágyazott és az önálló textúrát, a forrásnézetet, a képnagyítást, a munkaterületen kívüli hivatkozások elutasítását és az ismételt megnyitást. A worktree gyökeréből futtatható.

~~~powershell
cmake --build build --config Release --target Helix helix_artifact_test --parallel 6
.\build\ui\Release\helix_artifact_test.exe
~~~

## Archívumok az Explorerben

A HELIX a Program Files alatt telepített 7-Zip konzolos programját használja. Az IDE fájlfájában kattints egy archívumra, vagy nyisd meg a **Ctrl+O** párbeszédablak **Archives** szűrőjével. A ZIP, 7z és TAR formátumot automatikus teszt ellenőrzi. Az Explorer felismeri többek között a RAR, CAB, ISO, JAR, APK, GZ, XZ és BZ2 kiterjesztést is. A konkrét tartalom olvashatósága a telepített 7-Zip verziójától függ.

A fájlfa virtuális, a kibontás közvetlenül memóriába történik. Az UTF-8 szöveg csak olvasható szerkesztőfülön, a Markdown és a kép az Agent Artifact paneljén jelenik meg. Az archívum bezárása és újbóli kinyitása frissíti a listát. A rendszer egy archívumszintet kezel. Titkosított bejegyzéseket és hivatkozásokat kihagy. Nincs visszaírás vagy tömeges kicsomagolás. A határok 10 000 bejegyzés, 24 szint, 1 MiB szöveg, 32 MiB kép és műveletenként 20 másodperc.

## Git

Nyisd meg a repó gyökerét, majd használd az **Explorer → Git** gombot vagy a **Ctrl+Shift+G** billentyűkombinációt. A **Settings → IDE → Git engine** választása a következő panelnyitásnál lép életbe.

- Az **Internal** a beépített libgit2 könyvtárat használja. Ez az alapértelmezés. A commit helyi és aláíratlan, Git-hookokat nem futtat.
- Az **External** a Program Files alatti Git for Windows git.exe programját indítja. Csak megbízható repóban használd, ahol a Git beállításait, szűrőit és hookjait is ismered.

A **Refresh** a lemezre mentett állapotot olvassa be. Kattints egy fájlra a diff megtekintéséhez, a **+** vagy **−** gombra a teljes fájl stage vagy unstage műveletéhez. A **Commit staged** jóváhagyás után az index összes előkészített módosítását rögzíti. A panel a legutóbbi 30 commitot mutatja. Kapcsolt worktree és védett Git-metaadatok esetén csak olvasás érhető el. A műveleteket a felhasználó indítja a panelből; a modell a `git_change` eszközzel Ugyanazakat kérheti, de csak pontos előnézet és felhasználói jóváhagyás után ír, hálózati művelet nélkül. Távoli szinkronizálás nincs.

## Basalt és FFmpeg

A **Settings → Backends → Basalt media runtime** a Basalt saját betöltőjének eredményét mutatja. Az állóképekhez a Basalt stb_image-et, az Artifact a Windows képdekóderét használja. Videóhoz az avformat, avcodec, avutil és swscale egymással kompatibilis DLL-jei szükségesek. Az ffmpeg.exe önmagában nem elég. A HELIX chat továbbra is szöveges.

Windows alatt a build az EXE melletti `ffmpeg` és `7zip` mappákba másolja a jegyzék szerinti fájlokat. A `third_party/runtime/stage.cmake` csomagonként teljes, SHA-256 alapján ellenőrzött készletet keres. Elsőként a megadott `HELIX_FFMPEG_DIR` vagy `HELIX_7ZIP_DIR` mappát vizsgálja, majd a megfelelő `third_party/runtime` almappát. Ha nincs explicit forrás, a Program Files alatti Blender és 7-Zip telepítéseket is ellenőrzi. Az érvényes célmappát megőrzi.

Kiadási konfigurálásnál a `-DHELIX_REQUIRE_RUNTIME=ON` kötelezővé teszi mindkét készletet. Enélkül hiány esetén figyelmeztetést kapsz. Már lefordított alkalmazás mellett a `cmake --build build --config Release --target helix_runtime` külön is futtatható, mindig szigorú ellenőrzéssel. A DLL-ek nem kerülnek a Git-tárba.

~~~powershell
git submodule update --init third_party/libgit2
cmake -S . -B build "-DHELIX_FFMPEG_DIR=C:/Program Files/Blender Foundation/Blender 5.2/blender.shared"
cmake --build build --config Release --target Helix helix_tools_test helix_artifact_test --parallel 6
.\build\ui\Release\helix_tools_test.exe
.\build\ui\Release\helix_artifact_test.exe
~~~

## Munkaterületek

Az Agent oldalsávjában a **New workspace** gombbal új mappát hozhatsz létre. Írd be a nevét, a **Browse...** gombbal válaszd ki a szülőmappát, majd kattints a **Create workspace** gombra. Az **Open workspace** egy meglévő könyvtárat nyit meg.

Váltáskor az IDE és az Agent is az új könyvtárat használja. A HELIX rákérdez a mentetlen szerkesztésekre és az elküldetlen piszkozatokra. Az előzményeket munkaterületenként külön tárolja, és induláskor az utolsó elérhető munkaterületet nyitja meg. Váltás előtt várd meg vagy állítsd le az aktív kérést.

## Nézetek és gyorsbillentyűk

| Nézet | Világos | Sötét |
|---|---|---|
| Agent | [Kép](agent.png) | [Kép](agent-dark.png) |
| IDE | [Kép](ide.png) | [Kép](ide-dark.png) |

| Billentyű | Funkció |
|---|---|
| Ctrl+1 / Ctrl+2 | Agent / IDE |
| Ctrl+, | Beállítások az aktív nézethez |
| Ctrl+B | Oldalsáv |
| Ctrl+N | Új beszélgetés |
| Ctrl+Enter | Küldés |
| Esc | Kereső bezárása vagy generálás megszakítása |
| Ctrl+O / Ctrl+S | Fájl megnyitása / mentése |
| Ctrl+F | Keresés az aktív fájlban |

## Beállítások

A fogaskerék az aktív nézet beállításait nyitja meg. Az üzenetmező alatti modellnév közvetlenül a **Backends** oldalra visz.

| Oldal | Beállítások |
|---|---|
| Agent Window | Eszközhasználat, projektprofil, gondolkodás, lépések, időkeret, tokenlimitek, hőmérséklet |
| IDE | Betűméret, tabulátorszélesség, szintaxiskiemelés, szóközjelölés és az Agent panel |
| Backends | Motor, modell, kontextusméret és a kiválasztott motor saját paraméterei |
| Skills | Helyi skillek keresése és kiválasztása az aktuális üzenethez |
| Guardrails | A munkaterület írási állapota, védett helyek, ideiglenes mappa és sandbox |
| General | Sötét téma, oldalsáv, teljesítménymutatók és a RivaTuner kijelzése |

A **Save changes** menti a változtatásokat, a **Cancel** elveti őket. Az RTSS-kapcsolók és az **Unload model now** azonnal hatnak. A modellbetöltést érintő változás után a következő kérés tölti be újra a modellt. A megjelenítés módosítása nem üríti a VRAM-ot. Az alapértelmezett Basalt-konfiguráció 32k kontextust, FP8 KV-t, teljes KV-foglalást, 7-es spekulatív ablakot és 1024 MiB tartalékot használ.

Jelenleg csak a Basalt van regisztrálva. Új motorhoz az ILlmBackend implementációját a [backendlistában](backend_registry.cpp) kell összekötni a saját modellbeállításaival és a CMake-ben a megfelelő könyvtárral. A [panel](settings.cpp) a regisztrált választási lehetőségekből építi fel az egyedi mezőket. A [beállításfájl](preferences.hpp) motoronként külön őrzi a modellválasztást és a paramétereket. Hozzáférési kulcsokat ne tárolj ebben a fájlban.

A fogaskerék menüben az Agent mode (Tools) bekapcsolásával az AgentCore a kiválasztott projektprofil eszközeit és jóváhagyási szabályait használja. Kikapcsolt állapotban a Chat only mód a beszélgetéssel és a kézzel csatolt szöveggel dolgozik. Az IDE Attach editor gombja a kijelölést vagy annak hiányában az aktív fájl teljes aktuális szövegét csatolja. A csatolási limit 48 000 bájt, az IDE UTF-8 szövegfájlokat nyit meg 1 MiB-ig. Ha a fájl időközben változott a lemezen, a mentés leáll. Másold ki a módosításaidat, majd nyisd újra a fájlt az összevetéshez.

A helyi beállítások és a beszélgetések a csatolt szöveggel együtt a %LOCALAPPDATA%\HelixUI mappába kerülnek, titkosítás nélkül. Az előzményeket a bal oldalsávban törölheted. Egyszerre egy példány használata javasolt.

## Guardrails és az IDE fájlkezelése

Az Explorer fejlécén az **Új fájl** és **Új mappa** ikon a kijelölt könyvtárban hoz létre egy elemet. A munkaterület nevére kattintva a gyökér választható ki. A **Browse...** másik projektmappát választ. A létrehozás nem ír felül meglévő fájlt. Az új fájl szerkesztőfülön nyílik meg.

A Windows, a két Program Files könyvtár, a Users és az AppData csak olvasható, akkor is, ha valamelyik alkönyvtáruk a megnyitott projekt. Az IDE a munkaterületen kívüli fájlokat az engedélyezett ideiglenes tárhely kivételével csak olvasásra nyitja meg. A HELIX saját beállításait és előzményeit továbbra is az alkalmazás kezeli a saját LocalAppData könyvtárában.

Az agent a modellhívás előtt szűrt eszközlistát kap. A fájlművelet előtt a HELIX ellenőrzi a konkrét útvonalat is. Az agent a munkaterület és az abszolút útvonallal megadott ideiglenes tárhely fájljaihoz fér hozzá. Csak olvasható workspace esetén szerkesztőeszközt sem kap. Ilyenkor a naplók a `%TEMP%\HelixSandbox` alatt különülnek el. Windows alatt írható projektben a run_cmd egyetlen cmd.exe parancssort, a helix_action CMake Release konfigurálást és fordítást indít (build vagy check), a test utána CTestet is futtat. Mindegyik külön jóváhagyást igényel. A Stop a teljes folyamatfát leállítja. A buildhez telepített CMake, Visual Studio x64 MSVC, NMake és Windows SDK szükséges.

Az AppContainer minden hívásnál friss, ideiglenes másolatot kap. A Git-adatok, a build mappa, a fájlrendszeri átirányítások és egyes ismert titokfájlok kimaradnak. A másolat további érzékeny adatokat tartalmazhat. A forráskorlát 40 000 bejegyzés és 512 MiB. A futtató 32 folyamatot, 4 GiB memóriát és 1 MiB összesített kimenetet enged. A build eredménye és a fájlmódosítások nem kerülnek vissza a projektbe. A teljes CUDA build külön ellenőrzést igényel. A szabályok a HELIX műveleteire vonatkoznak, a Windows jogosultságait nem módosítják.

## Skillek

Az Agent Window és az IDE üzenetmezőjénél a **Skills** gomb vagy a **Ctrl+K** nyitja meg a keresőt. Jelölj ki egy vagy több skillt, majd kattints az **Apply** gombra. A nevüket közvetlenül az üzenet elejére is írhatod, például `$review Nézd át a módosításokat.` vagy `$review $review-security Ellenőrizd a jogosultságkezelést.` A CLI-ben a `/skills` listáz, modell betöltése nélkül pedig a `helix_agent_cli --list-skills --workspace <mappa>` használható.

Saját skillhez hozz létre egy UTF-8 kódolású `.helix/skills/nev/SKILL.md` fájlt a projektben vagy a felhasználói mappádban, majd kattints a **Refresh** gombra. A Markdown szöveg elé opcionálisan `---` sorok közé tett `name` és `description` mezők kerülhetnek. A név alapértelmezésben a könyvtár neve.

Azonos névnél az első találat érvényes. A teljes elérési út a sor fölé húzott egérrel ellenőrizhető. Idegen projektben kiválasztás előtt nézd meg a forrást.

1. A munkaterületen a keresés sorrendje `.helix/skills`, `.agents/skills`, `.codex/skills`, `.opencode/skills`, `.claude/skills`, `skills`.
2. A felhasználói mappában a sorrend `.helix/skills`, `.agents/skills`, `.codex/skills`, `.config/opencode/skills`, `.gemini/antigravity/skills`, `.claude/skills`.

A HELIX csak az adott kéréshez és annak eszközlépéseihez illeszti be a kiválasztott útmutatókat. Az előzményekben a hivatkozás marad. A fájlonkénti és az összesített korlát 64 KiB. Ha a motor támogatja a tokenszámlálást, a bemenetnek a beállított válaszkerettel együtt bele kell férnie a kontextusba. A skill betöltése nem futtat szkripteket, nem tölti be automatikusan a hivatkozott fájlokat, és nem ad új eszközjogokat.

## Fordítás

A közös CMake-projektet a TOOL könyvtárból konfiguráld. A Visual Studio 2022 x64 C++ eszközei mellett CUDA Toolkit 13 és Vulkan SDK szükséges. A HELIX az ImGui és az ImGuiColorTextEdit forrásait a [third_party](../third_party/README.md) almodulokból fordítja.

~~~powershell
git submodule update --init --recursive
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DHELIX_BUILD_UI=ON
cmake --build build --config Release --target Helix --parallel 6
~~~

A build a Helix.exe mellé teszi a HelixOverlay.exe segédprogramot és a [THIRD_PARTY.txt](../third_party/THIRD_PARTY.txt) fájlt. A régi ui/build könyvtár a különálló projekt korábbi kimeneteit tartalmazhatja. Az összevont projekt a build/ui/Release könyvtárat használja.

A parancssori változathoz elég a Basalt almodul. A -DHELIX_BUILD_UI=OFF kapcsolóval a CMake kihagyja az ImGui, a szerkesztő és a Vulkan beállítását.

## RivaTuner Statistics Server

A **General → RivaTuner overlay** alatt külön állítható a Hide in Helix és a Hide in OpenCode Desktop. A pipa elrejti a számlálót. Az RTSS saját profilja tárolja az EnableOSD beállítást a Helix.exe és az opencode-desktop.exe fájlnévhez. Az azonos nevű más programokra is vonatkozhat. Az alkalmazásfelismerés és a globális kijelzés változatlan marad.

A HelixOverlay.exe segédprogram a Helix.exe mellett legyen. A profilmentéshez Windows-jóváhagyásra lehet szükség. Ha a változás nem azonnali, indítsd újra az érintett alkalmazást. Az opencode-cli.exe és a terminálablakok külön folyamatok.

## Chat és webes keresés

Az Agent Window és az IDE a válaszokat Markdownként jeleníti meg. A Copy az eredeti szöveget másolja. A read_lines legfeljebb 200 sort ad vissza, a search_code literális keresés. Másik worktree kereséséhez add meg a path mezőben annak könyvtárát. Az agent lépésenként legfeljebb nyolc olvasást kezel. Az utolsó lépés után a megmaradt idő- és tokenkeretből még készülhet egy összegzés.

A web_search a modell által összeállított keresőkifejezést külön jóváhagyás nélkül küldi külső szolgáltatónak. Csak nyilvános keresőkifejezést használj. A kérés legfeljebb 512 bájt, a válasz legfeljebb 2 MiB. A Stop megszakítja a keresést. A teljes időkorlát 30 másodperc vagy az agent rövidebb hátralévő ideje.

- Alapesetben a DuckDuckGo Lite kapja meg a keresést. Ha nem ad találatot vagy blokkolja a kérést, az angol Wikipédia keresője is megkapja ugyanazt a kifejezést. Ez csak lexikoncikkeket keres. Blokkoláskor a folyamat öt percig kihagyja a DuckDuckGót.
- Ha a HELIX indításakor létezik a HELIX_BRAVE_SEARCH_KEY környezeti változó, a kereső kizárólag a Brave Search API-t használja. A kulcsot ne tedd a repóba vagy a chatbe.
- A .helix_traces/session.jsonl tool_events mezőjében megjelenik az eszköz neve, eredménye és webes keresésnél a szolgáltató. A teljes napló tartalmazza a felhasználói kérést és a végső választ, ezért kezeld privát adatként.

A helix_web_test hálózat nélkül is futtatható. A --live kapcsoló valódi találatot vár el, a CAPTCHA önmagában sikertelen próba.

[MediaWiki kereső API](https://www.mediawiki.org/wiki/API:Search) · [Brave Search API](https://api-dashboard.search.brave.com/api-reference/web/search/get)
