# HELIX UI

A natív Windows x64 felület C++20, Dear ImGui, Win32 és Vulkan használatával készült. A két fő nézet egy ablakban használható. A felső kapcsolóval válthatsz közöttük. Az IDE-ben külön, átméretezhető Agent panel is van.

## Indítás

A TOOL\ui könyvtárban futtasd a következő parancsot.

~~~powershell
.\build\Release\Helix.exe
~~~

A --ide kapcsoló a szerkesztőt nyitja meg, a --dark a sötét témát választja. A felület angol nyelvű. Az előnézetek a futó Vulkan alkalmazásból készültek.

| Nézet | Világos | Sötét |
|---|---|---|
| Agent | [Kép](agent.png) | [Kép](agent-dark.png) |
| IDE | [Kép](ide.png) | [Kép](ide-dark.png) |

| Billentyű | Funkció |
|---|---|
| Ctrl+1 / Ctrl+2 | Agent / IDE |
| Ctrl+B | Oldalsáv |
| Ctrl+N | Új beszélgetés |
| Ctrl+Enter | Küldés |
| Esc | Kereső bezárása vagy generálás megszakítása |
| Ctrl+O / Ctrl+S | Fájl megnyitása / mentése |
| Ctrl+F | Keresés az aktív fájlban |

A jobb felső nap vagy hold ikon váltja a témát. A fogaskerékkel választhatsz Gemma 4 csomagot és felszabadíthatod a modell memóriáját. A modell az első kéréskor töltődik be, 32k kontextussal, FP8 KV-val és 7-es spekulatív ablakkal.

A chat közvetlenül a helix_backend_basalt könyvtárat használja. Az AgentCore autonóm műveletei nincsenek bekötve. A modell a kézzel csatolt szöveget és a beszélgetést látja. Az IDE Attach editor gombja a kijelölést vagy annak hiányában az aktív fájl teljes aktuális szövegét csatolja. A csatolási limit 48 000 bájt, az IDE UTF-8 szövegfájlokat nyit meg 1 MiB-ig. Ha a fájl időközben változott a lemezen, a mentés leáll. Másold ki a módosításaidat, majd nyisd újra a fájlt az összevetéshez.

A helyi beállítások és a beszélgetések a csatolt szöveggel együtt a %LOCALAPPDATA%\HelixUI mappába kerülnek, titkosítás nélkül. Az előzményeket a bal oldalsávban törölheted. Egyszerre egy példány használata javasolt.

## Fordítás

A különálló projekt a meglévő TOOL\build Visual Studio 2022 x64 Release build helix_0b_cli.vcxproj függőséglistáját és a kész statikus könyvtárakat használja. A backend fejléceinek és a könyvtáraknak egyezniük kell. A CUDA_PATH és a VULKAN_SDK legyen beállítva. Friss konfigurációnál a CMake Git segítségével tölti le a rögzített ImGui és ImGuiColorTextEdit verziókat.

~~~powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target Helix --parallel 6
~~~

A frontend nem módosítja a közös CMake projektet. Ha a későbbiekben a szülőprojekt felveszi az ui könyvtárat, a már létező helix_backend_basalt targethez közvetlenül tud kapcsolódni.

Az ImGui és a szerkesztő licencei a [THIRD_PARTY.txt](THIRD_PARTY.txt) fájlban találhatók.
## RivaTuner Statistics Server

A jobb felső fogaskerék menüjében a RivaTuner overlay alatt külön állítható a Hide in Helix és a Hide in OpenCode Desktop. A pipa elrejti a számlálót. Az RTSS saját profilja tárolja az EnableOSD beállítást a Helix.exe és az opencode-desktop.exe fájlnévhez. Az azonos nevű más programokra is vonatkozhat. Az alkalmazásfelismerés és a globális kijelzés változatlan marad.

A HelixOverlay.exe segédprogram a Helix.exe mellett legyen. A profilmentéshez Windows-jóváhagyásra lehet szükség. Ha a változás nem azonnali, indítsd újra az érintett alkalmazást. Az opencode-cli.exe és a terminálablakok külön folyamatok.
