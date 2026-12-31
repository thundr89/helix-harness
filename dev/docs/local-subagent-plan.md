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
