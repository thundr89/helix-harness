# Helyi fordítás

A HELIX a piszkozat mellett 570 képpontnál szélesebb szerkesztőben megjelenő EN gombbal fordít magyarból angolra. A Use English draft gombbal átvehető az eredmény, a küldés külön művelet. A beszélgetésben a saját üzenet mellett a To EN, a válasz mellett a To HU gomb ad másolható előnézetet. Az előnézet nem kerül a modell kontextusába.

A kísérlet rövid, legfeljebb 8192 UTF-8 bájtos üzenetekhez készült. A JSON-objektumokat tartalmazó üzenetek, kódblokkok és sok technikai sor változatlan marad. A számjegycsoportok változásakor a forrássor marad meg. Ezek heurisztikák, mindig ellenőrizd a jelentést. A szöveg szabványos bemeneten érkezik a helyi Python-folyamatba. Fordításkor nincs hálózat, a futtató csak CPU-t használ.

## Telepítés

A worktree gyökeréből, a használt Python 3.11 környezetben, Windows x64 Release buildhez. A fetch.py a két rögzített revízióból tölti le a fájlokat a build/translation mappába és ellenőrzi a fájlok azonosítóját. A build mappa törlése után ismét le kell futtatni. A modellek nincsenek a Gitben.

~~~powershell
python -m pip install -r dev/translation/requirements.txt
python -I dev/translation/fetch.py
python -I -X utf8 dev/translation/smoke.py hu-en
python -I -X utf8 dev/translation/smoke.py en-hu
cmake -S . -B build -DPython3_EXECUTABLE=C:/Python311/python.exe
cmake --build build --config Release --target Helix helix_tools_test
./build/ui/Release/helix_tools_test.exe --translate
~~~

Az eredeti [magyar–angol](https://huggingface.co/Helsinki-NLP/opus-mt-hu-en) és [angol–magyar](https://huggingface.co/Helsinki-NLP/opus-mt-en-hu) OPUS-MT modellek adatlapján Apache-2.0 szerepel. A használt INT8 ONNX változatok [hu-en](https://huggingface.co/Xenova/opus-mt-hu-en) és [en-hu](https://huggingface.co/Xenova/opus-mt-en-hu) külön kiadások. A súlyok újraterjesztéséhez a konverziók feltételeit is ellenőrizni kell.

## Mérés

Az i7-14700KF gépen három rövid mondattal irányonként körülbelül 0,9 másodperc volt a betöltés és az első fordítás együtt, 528 MiB csúcs munkakészlettel. Minden kattintás új folyamatot indít. A nyers angol–magyar modell az „All tests passed.” mondatnál elvesztette a siker tényét. Erre az egy mondatra explicit fordítás került be. A rövid próba nem általános minőségi mérés.
