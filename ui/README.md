# HELIX UI

A natív Windows x64 felület C++20, Dear ImGui, Win32 és Vulkan használatával készült. A két fő nézet egy ablakban használható. A felső kapcsolóval válthatsz közöttük. Az IDE-ben külön, átméretezhető Agent panel is van.

## Indítás

A TOOL könyvtárban futtasd a következő parancsot.

~~~powershell
.\build\ui\Release\Helix.exe
~~~

A --ide kapcsoló a szerkesztőt nyitja meg, a --dark a sötét témát választja. A felület angol nyelvű. Az előnézetek a futó Vulkan alkalmazásból készültek.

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
| General | Sötét téma, oldalsáv, teljesítménymutatók és a RivaTuner kijelzése |

A **Save changes** menti a változtatásokat, a **Cancel** elveti őket. Az RTSS-kapcsolók és az **Unload model now** azonnal hatnak. A modellbetöltést érintő változás után a következő kérés tölti be újra a modellt. A megjelenítés módosítása nem üríti a VRAM-ot. Az alapértelmezett Basalt-konfiguráció 32k kontextust, FP8 KV-t, teljes KV-foglalást, 7-es spekulatív ablakot és 1024 MiB tartalékot használ.

Jelenleg csak a Basalt van regisztrálva. Új motorhoz az ILlmBackend implementációját a [backendlistában](backend_registry.cpp) kell összekötni a saját modellbeállításaival és a CMake-ben a megfelelő könyvtárral. A [panel](settings.cpp) a regisztrált választási lehetőségekből építi fel az egyedi mezőket. A [beállításfájl](preferences.hpp) motoronként külön őrzi a modellválasztást és a paramétereket. Hozzáférési kulcsokat ne tárolj ebben a fájlban.

A fogaskerék menüben az Agent mode (Tools) bekapcsolásával az AgentCore a kiválasztott projektprofil eszközeit és jóváhagyási szabályait használja. Kikapcsolt állapotban a Chat only mód a beszélgetéssel és a kézzel csatolt szöveggel dolgozik. Az IDE Attach editor gombja a kijelölést vagy annak hiányában az aktív fájl teljes aktuális szövegét csatolja. A csatolási limit 48 000 bájt, az IDE UTF-8 szövegfájlokat nyit meg 1 MiB-ig. Ha a fájl időközben változott a lemezen, a mentés leáll. Másold ki a módosításaidat, majd nyisd újra a fájlt az összevetéshez.

A helyi beállítások és a beszélgetések a csatolt szöveggel együtt a %LOCALAPPDATA%\HelixUI mappába kerülnek, titkosítás nélkül. Az előzményeket a bal oldalsávban törölheted. Egyszerre egy példány használata javasolt.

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
