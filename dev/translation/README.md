# Helyi fordítás

A HELIX a piszkozat mellett 570 képpontnál szélesebb szerkesztőben megjelenő EN gombbal fordít magyarból angolra. A Use English draft gombbal átvehető az eredmény, a küldés külön művelet. A beszélgetésben a saját üzenet mellett a To EN, a válasz mellett a To HU gomb ad másolható előnézetet. Az előnézet nem kerül a modell kontextusába.

A kísérlet rövid, legfeljebb 8192 UTF-8 bájtos üzenetekhez készült. A JSON-objektumokat tartalmazó üzenetek, kódblokkok és sok technikai sor változatlan marad. A számjegycsoportok változásakor a forrássor marad meg. Ezek heurisztikák, mindig ellenőrizd a jelentést. A fordító helyben, CPU-n, a Helix folyamatában fut. A beállításokban kikapcsolható. Az első kérés tölti be az adott irányt. Kikapcsoláskor a futó kérés megszakad, és a fordító elengedi mindkét modellt. A kódoló modell betöltve marad.

## Natív függőségek

Windows x64 Release, Visual Studio 2022 és CMake 3.30 vagy újabb szükséges. Az SDK-k a `third_party/runtime` könyvtárban vannak. A fejlécek és a binárisok nem részei a Git-tárolónak.

- Az `onnxruntime/MANIFEST.txt` szerinti kiadásból másold az include könyvtárat, valamint a lib/onnxruntime.dll és lib/onnxruntime.lib fájlokat az onnxruntime alá.
- A `sentencepiece/MANIFEST.txt` szerinti vcpkg x64-windows-static telepítésből másold az include könyvtárat és a szükséges Release .lib fájlokat a sentencepiece alá.
- A natív adapter az `opus_mt` alatt van. A build az ONNX Runtime DLL-t és a licenceket az alkalmazás mellé másolja. A fordító nem igényel Pythont.

## Modellek telepítése

A tároló gyökeréből futtasd. Csak az első parancs használ hálózatot, és az is csak hiányzó vagy sérült fájloknál. A telepítő a rögzített revíziókból származó 12 fájlt SHA-256 alapján ellenőrzi.

~~~powershell
cmake -P dev/translation/install.cmake
cmake -DVERIFY_ONLY=ON -P dev/translation/install.cmake
~~~

Az alapértelmezett cél a `build/translation`. Offline másoláshoz add meg a két nyelvi mappát tartalmazó forrást és a célt. A csomagolt Helix a futtatható fájl melletti translation mappát is megtalálja. Egyedi elérési út a HELIX_TRANSLATION_DIR környezeti változóval adható meg.

~~~powershell
cmake -DSOURCE=D:/models/translation -DDEST=D:/Helix/translation -P dev/translation/install.cmake
~~~

Az eredeti [magyar–angol](https://huggingface.co/Helsinki-NLP/opus-mt-hu-en) és [angol–magyar](https://huggingface.co/Helsinki-NLP/opus-mt-en-hu) OPUS-MT modellek adatlapján Apache-2.0 szerepel. A használt INT8 ONNX változatok [hu-en](https://huggingface.co/Xenova/opus-mt-hu-en) és [en-hu](https://huggingface.co/Xenova/opus-mt-en-hu) külön kiadások. A súlyok újraterjesztéséhez a konverziók feltételeit is ellenőrizni kell.

## Önálló teszt Basalt és CUDA nélkül

~~~powershell
cmake -S tests/translation_regression -B out/translation -G "Visual Studio 17 2022" -A x64
cmake --build out/translation --config Release --target helix_translator_test
cmake "-DEXE=$PWD/out/translation/Release/helix_translator_test.exe" "-DMODELS=$PWD/build/translation" -P tests/translation_regression/native.cmake
~~~

A Python-kód kizárólag opcionális összehasonlításra szolgál. Lásd a [regressziós próbákat](../../tests/translation_regression/README.md).
