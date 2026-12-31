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

1. A Release build a gemma4, qwen35 és qwen4exp architektúrákat tartalmazza. A Qwen4 a szomszédos basalt.exe és qwen4exp-40x256.prof fájlokat használja, helyi csöveken kommunikál. A Gemma és a Qwen3.5 alkalmazáson belül fut. A 35B és a 12B két külön próbában ténylegesen kiolvasta az 5743 értéket. A Qwen4 próba 32 768 tokenes kapacitással, 7-es draft ablakkal, kikapcsolt thinkinggel történt. A rövid munka nem igazol teljes kontextusos terhelést. A 35B útvonal jelenleg szöveges eszközhívást ad, kép és kényszerített grammar nélkül.
2. Az RTX 5070 Ti-n a közvetlen 35B betöltéskor 9,5 GiB szakértői súly került VRAM-ba, 7,3 GiB RAM-ba. A HELIX próba alatt a legkisebb megfigyelt szabad VRAM 1161 MiB volt. Betöltés után a mérés 207,5 W és 54 °C értéket mutatott. A szülő CUDA-lekérdezése tévesen mintegy 14 GiB-ot mutatott szabadnak, ezért a kártyaszintű mérés NVML-t használ. Egyetlen GPU-n ellenőrizve.
3. A download_file HTTPS próbája 15 347 bájtot töltött le. A felülírást tiltó, megszakítási és útvonaltesztek sikeresek. A méretkorlát 64 MiB, minden letöltéshez jóváhagyás szükséges.
4. A shell teszt megkülönbözteti a hiányzó parancsot a hibakóddal kilépő programtól. A gyorsítótár egy munkamenetre szól, összetett parancsláncoknál nincs találgatás.
5. A Guardrails lapon kapcsolható a PowerShell. A próba az első shellképes kör elején fut. A gépen a cmd tartalékág működött. A sikeres ps1 indítás másik házirenddel még ellenőrizendő. Ez shellválasztás, az izolációt továbbra is az AppContainer biztosítja. A 17 shellteszt a CUDA buildet és az exportot is lefedte.
6. Az [MCP szerver](../mcp/README.md) próbaklienssel és a Qwen3.5 9B modellel kiolvasta a 754193 értéket. Az ideiglenes workspace változatlan maradt. Kliensenkénti konfiguráció a build/mcp mappában, kézi telepítés nélkül. A négy konkrét alkalmazás saját felületén nem történt integrációs teszt.
7. A [CPU-fordító](../translation/README.md) mindkét irányát, valamint a C++ folyamatindítást és a kódblokk megtartását teszteltük. Az előnézet használata opcionális. A GUI gombjai manuális ellenőrzésre várnak.

A jogosultsági tesztek 46/46, az artifact tesztek 31/31, a helyi eszköztesztek 58/58 eredménnyel futottak le. A skilltesztekben nem volt hiba. A külső Basalt módosított állapota a tárolt 9B patchnek felel meg, mindkét stabil patch-azonosító f9da7e49dc448c4c54b6388b4e63545b24ce791b.
