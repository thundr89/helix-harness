# HELIX helyi alügynök és futtatókörnyezet

Alapág `feat/runtime-multimodal-sandbox`, ellenőrzött kiinduló commit `d89cc3c`. A fejlesztés a `feat/local-subagent` worktree-ben történik. Minden lépés külön ellenőrzést és állapotbejegyzést kap. A main és a párhuzamos munkák érintetlenek maradnak.

1. **Basalt és Qwen4 35B A3B** — Az alapcsomag modellazonosítója alapján bővíteni a regisztrációt és a promptkezelést. Megtartani a Gemma 4 és Qwen 3.5 támogatást. Valódi 35B csomaggal ellenőrizni a memóriaigényt, betöltést és választ. A 16 GiB-os kártyán a CPU-ra kerülő részeket külön jelezni.
2. **Monitor** — A meglévő telemetriában követni a fogyasztást és hőmérsékletet. Hiányzó adat, több GPU és kikapcsolt monitor kezelése. Összevetés az nvidia-smi adataival.
3. **Letöltés** — Jóváhagyott HTTPS forrás, nyilvános cím, átirányítás tiltása, idő- és méretkorlát, megszakítás. Kizárólag új workspace-fájl, ideiglenes fájl és ütközésbiztos véglegesítés. Ellenőrzés hibás címre és védett útvonalra is.
4. **Hiányzó programok** — Az izolált környezetben kapott biztos hiányjelzés megjegyzése munkamenetenként. Más argumentumokkal se induljon ugyanaz újra, legyen alternatíva és újraellenőrzés új munkamenetben.
5. **PowerShell** — Mentett kapcsoló, indítási próba azonos izolációban, valódi ártalmatlan ps1 szkripttel. Tiltás vagy hiba esetén cmd.exe, rendszerházirend módosítása nélkül. A választott shell látható legyen a modellnek és a jóváhagyásban.
6. **MCP** — Helyi stdio szerver, ahol a külső kliens a szülő és a HELIX a helyi alügynök. Rögzített workspace, szűk olvasási jogosultság, protokolltiszta stdout, hiba- és időkorlát. Telepítési minták Codexhez, Antigravityhez, Cursorhoz és OpenCode-hoz. Klienssel végigpróbálni a kézfogást és a feladatot.
7. **Magyar–angol fordítás** — Kétirányú helyi CPU-próba, opcionális gyorsítás csak mért tartalék esetén. Modellkártyák, tényleges nyelvpár, licencek ellenőrzése. Kód, Markdown, URL, számok és tool JSON védelme. Hibánál maradjon meg az eredeti. Minőség, késleltetés és memória mérése a bekötés előtt.

## Állapot

- Az alapág távoli HEAD-je ellenőrizve. A külső Basalt helyi változásainak patch-azonosítója megegyezik a tárolt patchével. A függőségek binárisai a Gitből kizártak, a két MANIFEST alapján helyben visszaállítandók.

## Ellenőrzött eredmények

1. A Release build a gemma4, qwen35 és qwen4exp architektúrákat tartalmazza. Mindhárom modell alkalmazáson belül fut. A Qwen4 mellé a qwen4exp-40x256.prof adatfájl szükséges. A 35B és a 12B két külön próbában ténylegesen kiolvasta az 5743 értéket. A Qwen4 próba 32 768 tokenes kapacitással, 7-es draft ablakkal, kikapcsolt thinkinggel történt. A rövid munka nem igazol teljes kontextusos terhelést. A 35B útvonal szöveges eszközhívást és JSON-sémát támogat. Képbemenet a vision/mmproj szekcióval rendelkező, megfelelő képjelölőt használó csomagoknál érhető el.
2. Az RTX 5070 Ti-n a közvetlen 35B betöltéskor 9,5 GiB szakértői súly került VRAM-ba, 7,3 GiB RAM-ba. A korábbi, külön folyamatot használó HELIX próba alatt a legkisebb megfigyelt szabad VRAM 1161 MiB volt. Betöltés után a mérés 207,5 W és 54 °C értéket mutatott. A szülő CUDA-lekérdezése tévesen mintegy 14 GiB-ot mutatott szabadnak, ezért a kártyaszintű mérés NVML-t használ. Egyetlen GPU-n ellenőrizve.
3. A download_file HTTPS próbája 15 347 bájtot töltött le. A felülírást tiltó, megszakítási és útvonaltesztek sikeresek. A méretkorlát 64 MiB, minden letöltéshez jóváhagyás szükséges.
4. A shell teszt megkülönbözteti a hiányzó parancsot a hibakóddal kilépő programtól. A gyorsítótár egy munkamenetre szól, összetett parancsláncoknál nincs találgatás.
5. A Guardrails lapon kapcsolható a PowerShell. A próba az első shellképes kör elején fut. A gépen a cmd tartalékág működött. A sikeres ps1 indítás másik házirenddel még ellenőrizendő. Ez shellválasztás, az izolációt továbbra is az AppContainer biztosítja. A 17 shellteszt a CUDA buildet és az exportot is lefedte.
6. Az [MCP szerver](../mcp/README.md) próbaklienssel és a Qwen3.5 9B modellel kiolvasta a 754193 értéket. Az ideiglenes workspace változatlan maradt. Kliensenkénti konfiguráció a build/mcp mappában, kézi telepítés nélkül. A négy konkrét alkalmazás saját felületén nem történt integrációs teszt.
7. A [CPU-fordító](../translation/README.md) mindkét irányát, valamint a C++ folyamatindítást és a kódblokk megtartását teszteltük. Az előnézet használata opcionális. A GUI gombjai manuális ellenőrzésre várnak.

A jogosultsági tesztek 46/46, az artifact tesztek 31/31, a helyi eszköztesztek 58/58 eredménnyel futottak le. A skilltesztekben nem volt hiba. A külső Basalt módosított állapota a tárolt 9B patchnek felel meg, mindkét stabil patch-azonosító f9da7e49dc448c4c54b6388b4e63545b24ce791b.

## Qwen4 natív indítása

A HELIX az adapter saját run függvényét hívja egy dedikált szálon. A statikus linkeléskor a run_session belépési pontot a HELIX biztosítja a konzolos kiszolgáló helyett. A Basalt ezen a szálon tartja életben a modellt a kiszolgálás teljes idejére. A HELIX ugyanitt végzi a generálást és a resetet. A Qwen4 minden egytokenes ablak után is megkapja a decode_kept hívást. Ez a bekötés belső Basalt interfészhez kötődik, ezért frissítéskor ellenőrizni kell a szimbólumot és az életciklust.

Az első betöltési kísérletben 2036 MiB maradt lefoglalva. A teljes CUDA-kontextus törlése felszabadította a memóriát, de érvénytelenítette a Basalt által a folyamat élettartamára tárolt CUDA-erőforrásokat. A következő Qwen4-indítás így hibára futott. A végleges útvonal megtartja a kontextust. A HELIX CMake a weights, sessions, token_path és vision betöltőegységek fordításához hozzáadja a qwen4_allocations.hpp fejlécet. Ez a betöltő névterében követi a nyers foglalásokat. Leállításkor a CUDA-allokáció azonosítója alapján ellenőrzi, hogy még az eredeti foglalás él-e. A submodule forrásfájljai változatlanok a korábbi 9B patchhez képest.

A Qwen4 egyidejűleg egy HELIX-backenddel és az első CUDA-eszközzel működik. Külön folyamat hiányában a motor végzetes hibája az alkalmazást is leállíthatja. A rövid fájlolvasási tesztben a második kérés a prompt 94 százalékát használta újra. A 35B egyik mérése sem igazolja a teljes kontextus melletti terhelhetőséget.

A hardvert igénylő teszt futtatása a worktree gyökeréből, a helyi modellcsomagokkal

~~~powershell
cmake --build build --config Release --target helix_qwen4_test
$m = 'E:/basalt-v0.11.0-windows-x64/bin/models'
./build/Release/helix_qwen4_test.exe "$m/Qwen4-35B-A3B-NVFP4.basalt" "$m/Qwen3.5-9B-NVFP4.basalt" "$m/Qwen4-35B-A3B-NVFP4.basalt" "$m/Qwen4-35B-A3B-NVFP4.basalt"
~~~

### Modellváltási próba

Az RTX 5070 Ti-n ugyanazon folyamatban mind a négy betöltés, a generálás előtti és közbeni megszakítás, a reset utáni válasz és a három Qwen4 JSON-séma próba sikerült. A 35B betöltése alatt egy második backend indítását a HELIX elutasította.

| Betöltés | Draft | KV | Szabad VRAM előtte | Szabad VRAM ürítés után |
|---|---:|---|---:|---:|
| Qwen4 35B | 7 | teljes | 15 037 MiB | 14 555 MiB |
| Qwen3.5 9B | 7 | teljes | 14 555 MiB | 14 549 MiB |
| Qwen4 35B | 0 | teljes | 14 549 MiB | 14 213 MiB |
| Qwen4 35B | 7 | dinamikus | 14 213 MiB | 13 877 MiB |

A mérés a cudaMemGetInfo eredményét mutatja. A teszt hibaküszöbe betöltésenként 1 GiB. Az ismételt 35B-betöltéseknél a szabad memória mindkétszer 336 MiB-tal csökkent. A különbség oka és hosszabb távú alakulása nyitott kérdés. A dinamikus KV-ra váltás a mért különbséget nem szüntette meg. A natív működés igazolt, a gyakori modellváltás memóriakezelése további vizsgálatot igényel.

## Képbemenet

A Monitor hardverlapján a Model input sor jelzi a betöltött csomag képességét. A HELIX a Qwen4 natív indításakor átadja a vision, vision_in_engine és image_pad_id beállításokat. A Gemma promptja a kép helyét külön nyitó és záró token közé teszi. A szöveges modellnél elutasított képet a következő szöveges kéréshez nem küldjük újra.

A 16 384 tokenes, 7-es draftablakos CLI-próbán a Qwen4-35B-A3B-NVFP4 és a Qwen3.5-9B-NVFP4 egyaránt felismerte a Basalt feliratot és a színes hatszögeket. A Qwen4 naplója szerint a képi súlyok 864 MiB rögzített rendszermemóriát igényeltek, az encoder átmenetileg legfeljebb 3,22 GiB-ot használhat az expert-cache-ből.

A Gemma-4-12B-it-NVFP4-F8 csomagban nincs vision/mmproj. A [Basalt Gemma dokumentációja](../../third_party/basalt/docs/models/gemma4.md) szerint a 12B képi beágyazó rétegét a jelenlegi konverter kihagyja. A 26B és 31B képes csomagokhoz tartozó promptot egységteszt ellenőrzi, ilyen súlyokkal nem történt helyi futtatás.

~~~powershell
./build/Release/helix_0b_cli.exe --unit-only
./build/Release/helix_0b_cli.exe --model "$m/Qwen4-35B-A3B-NVFP4.basalt" --image third_party/basalt/assets/basalt-lockup-light.png --spec 7
~~~
