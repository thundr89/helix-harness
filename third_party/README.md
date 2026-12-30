# HELIX külső függőségei

A TOOL gyökérből futtatott `git submodule update --init --recursive` a szülő Git-tárban rögzített verziókat állítja be. A [CMakeLists.txt](CMakeLists.txt) a helyi forrásokat fordítja. A buildhez nem kell külön ImGui-letöltés.

| Könyvtár | Eredet | Feladat |
|---|---|---|
| [basalt](basalt) | [jesdga95/basalt](https://github.com/jesdga95/basalt) almodul | CUDA modellfuttatás, tokenizálás, grammar |
| [libgit2](libgit2) | [libgit2 v1.9.8](https://github.com/libgit2/libgit2) almodul | Helyi Git-műveletek, statikus könyvtár, [licenc](libgit2/COPYING) |
| [imgui](imgui) | [ocornut/imgui](https://github.com/ocornut/imgui) almodul | Dear ImGui, Win32 és Vulkan backend, std::string adapter |
| [ImGuiColorTextEdit](ImGuiColorTextEdit) | [BalazsJako/ImGuiColorTextEdit](https://github.com/BalazsJako/ImGuiColorTextEdit) almodul | Szövegszerkesztő, szintaxiskiemelés |
| [imgui_win32_vulkan](imgui_win32_vulkan) | A [Win32 + Vulkan példa](imgui/examples/example_win32_vulkan/main.cpp) helyi adaptációja | Vulkan-eszköz, swapchain, képkockák és az ImGui backend életciklusa |

Az adaptáció fájljai közvetlenül a TOOL tárolóhoz tartoznak. Az eredeti példa helyett a helyi [imgui_window.cpp](imgui_win32_vulkan/imgui_window.cpp) fordul. Az alkalmazás belépési pontja, ablaka, Agent és IDE nézete és az RTSS profilkezelő a [ui](../ui) könyvtárban marad. A Vulkan SDK és a CUDA Toolkit a gépre telepített fejlesztői csomagok.

Verzióváltáskor ellenőrizd a `git submodule status` kimenetét, az ImGui backend és a helyi adaptáció kompatibilitását, valamint az összesített [THIRD_PARTY.txt](THIRD_PARTY.txt) egyezését az eredeti licencekkel. Az összesített fájlt a build a Helix.exe mellé másolja.
