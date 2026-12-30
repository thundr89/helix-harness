# HELIX UI

A natív Windows x64 felület C++20, Dear ImGui, Win32 és Vulkan használatával készült. A két fő nézet egy ablakban használható. A felső kapcsolóval válthatsz közöttük. Az IDE-ben külön, átméretezhető Agent panel is van.

## Indítás

A TOOL könyvtárban futtasd a következő parancsot.

~~~powershell
.\build\ui\Release\Helix.exe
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

A jobb felső fogaskerék menüjében a RivaTuner overlay alatt külön állítható a Hide in Helix és a Hide in OpenCode Desktop. A pipa elrejti a számlálót. Az RTSS saját profilja tárolja az EnableOSD beállítást a Helix.exe és az opencode-desktop.exe fájlnévhez. Az azonos nevű más programokra is vonatkozhat. Az alkalmazásfelismerés és a globális kijelzés változatlan marad.

A HelixOverlay.exe segédprogram a Helix.exe mellett legyen. A profilmentéshez Windows-jóváhagyásra lehet szükség. Ha a változás nem azonnali, indítsd újra az érintett alkalmazást. Az opencode-cli.exe és a terminálablakok külön folyamatok.
