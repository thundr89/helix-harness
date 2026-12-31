# HELIX – visszatérő hibák és megelőzésük

[Fejlesztői útmutató](README.md) · [Git és build](#git) · [Felület és adatok](#ui) · [Modellek és integrációk](#runtime) · [Új bejegyzés](#uj)

A **megtörtént** jelölés helyben azonosított hibát jelent. A **megelőzés** olyan kockázat, amelyet változtatáskor érdemes célzottan ellenőrizni. A `candy` jelölésű próbák az adott worktree forrásait igénylik.

| Tünet | Első ellenőrzés |
|---|---|
| A módosítás nem látszik, vagy egy régi hiba visszatért | [01 – Worktree és futó EXE](#trap-01) |
| Egy UI-javítás után újra fordul a teljes Basalt | [02 – CMake és függőségek](#trap-02) |
| A fejlesztő gépén jó, friss klónban `not our ref` | [03 – Almodulok](#trap-03) |
| A beállításablak bezárul vagy a szöveg a chatbe kerül | [04 – ImGui-fókusz](#trap-04) |
| A GUI nem fordul, pedig a komponens késznek van jelölve | [05 – Fordítás és perzisztencia](#trap-05) |
| UI-elem csak átméretezés után kerül a helyére | [06 – Első képkocka](#trap-06) |
| Tömörítés vagy visszavonás után hiányzik egy módosítás | [07 – Kétféle visszaállítás](#trap-07) |
| A modell fájlt idéz, de nincs olvasási bizonyíték | [08 – Delegált feladat](#trap-08) |
| A tool sikeres, a fájl vagy a távoli feladat hiányzik | [09 – Valódi mellékhatás](#trap-09) |
| A Guardrails mást ígér, mint amit a program enged | [10 – Jogosultsági határok](#trap-10) |
| A modell betöltődik, később elfogy a VRAM | [11 – Kapacitás](#trap-11) |
| Az EXE elkészült, de az FFmpeg vagy a 7-Zip nem működik | [13 – Hiányzó futásidejű fájlok](#trap-13) |
| Megszakításkor duplán fut le egy művelet vagy adat szivárog | [12 – Stream és titkok](#trap-12) |

<a id="git"></a>
## Git és build

<a id="trap-01"></a>
### TRAP-01 · A forrás és a futó program másik worktree-ből származik

**Megelőzés · minden ág.** Két `Helix.exe` neve azonos lehet. A munkakönyvtár, a Git-ág, a CMake forrásgyökere és a futó program útvonala együtt azonosítja a vizsgált példányt.

~~~powershell
git rev-parse --show-toplevel
git status -sb
git worktree list
Get-Content .\build\CMakeCache.txt | Select-String '^CMAKE_HOME_DIRECTORY:'
Get-Process Helix -ErrorAction SilentlyContinue | Select-Object Id, Path
git submodule foreach 'git rev-parse --show-toplevel'
~~~

Áthelyezés után először a másolatot ellenőrizd. A `git worktree repair` a Git-hivatkozásokat kezeli. Az inicializált almodulok `core.worktree` értékét és a CMake-cache útvonalát külön vizsgáld meg. Másik ág függőben lévő változtatásait ne takarítsd el egy buildhiba miatt.

**Akkor jó**, ha minden érintett útvonal a szándékolt munkafára mutat, a megfelelő EXE indult el, és a másik worktree állapota nem változott.

<a id="trap-02"></a>
### TRAP-02 · Apró módosításból teljes CUDA-fordítás lesz

**Megtörtént · Basalt.** Gyakori ok a rossz buildkönyvtár, az összes cél fordítása, egy megváltozott generátor vagy az újrakonfiguráláskor felülírt generált fájl.

1. Nézd meg a módosított fájlokat és a buildnapló első ténylegesen forduló célját. Válaszd ki a legkisebb érintett célt.
2. Elsőként normál inkrementális buildet futtass. Ne töröld a cache-t rutinszerűen.
3. Ha a Visual Studio buildben az összes hivatkozott könyvtár már elkészült, változatlan és binárisan kompatibilis, ideiglenesen kihagyhatod a projektfüggőségek felépítését.

~~~powershell
cmake --build build --config Release --target Helix
# Csak ellenőrzött, változatlan függőségekkel, Visual Studio generátorhoz
cmake --build build --config Release --target Helix -- /p:BuildProjectReferences=false
~~~

**Kivétel.** Közös fejléc, ABI, SDK, modellkészlet, CMake-linkelés vagy almodul változásánál építsd újra az érintett függőségeket is. A kihagyott függőségekkel sikeres linkelés nem bizonyít tiszta buildet. A generált forrást csak tartalomváltozáskor frissítsd.

<a id="trap-03"></a>
### TRAP-03 · A szülő Git-tár csak helyi almodul-commitra mutat

**Megtörtént · `candy`.** Az ImGuiColorTextEdit Shift+kattintás javítása az `a733105` commitban létezett. A beállított upstream ebből a commitból nem tudott friss klónt kiszolgálni. A szülő tárban csak a hivatkozás szerepelt.

**Javítás.** A publikus `ca2f9f1` alapra a `candy` a `third_party/patches/editor-shift.patch` módosítást egy generált buildmásolaton alkalmazza. Másik elfogadható megoldás egy ténylegesen elérhető, rögzített fork. Mindkét esetben maradjon meg a licenc és a forrás eredete.

**Próba.** Üres teszttárból kérd le a rögzített commitot a `.gitmodules` szerinti tárolóból. Ellenőrizd a generált forrást, majd fordítsd a `helix_editor` célt. A `git submodule status` elején a `-` inicializálatlan állapotot, a `+` eltérő commitot, az `U` konfliktust jelez. A helyi, nem commitolt almodulfájlokat külön a `git status` mutatja.

<a id="ui"></a>
## Felület és adatok

<a id="trap-04"></a>
### TRAP-04 · A chatmező ellopja a beállítások fókuszát

**Megtörtént · `candy`.** A `GetInputTextState(promptId)` nullát adott, amikor egy másik mező birtokolta az ImGui közös szövegbeviteli állapotát. A chat ezt fókuszkérésnek értelmezte, ezért a következő képkockán elvette a kurzort. A beállításablak bezárulhatott, a begépelt szöveg a piszkozatba kerülhetett.

**Szabály.** A mező csak konkrét eseményre kérjen fókuszt. Nyitott vagy éppen megnyíló modális ablak mögött ne aktiváld a chatmezőt. A jobb kattintás állapotát az érintett mezőn kezeld. A lokalizált címke helyett stabil ImGui-azonosítót használj.

~~~powershell
cmake --build build --config Release --target helix_settings_focus_test
.\build\ui\Release\helix_settings_focus_test.exe
~~~

**Elvárt eredmény.** A `candy` rejtett Vulkan-ablakos tesztje a javítás előtt 12 hibát jelzett, utána 0-t. Agent és IDE oldalsó chat mellett válts két MCP-beviteli mező között, gépelj több képkockán át, majd nézd meg a Skills keresőt. A piszkozat maradjon változatlan. Az Esc szándékosan zárja be az ablakot.

<a id="trap-05"></a>
### TRAP-05 · A részegység fordul, a főalkalmazás mégsem

**Megtörtént · `candy`.** Ismétlődő angol MCP-kulcsok kétszer generálták ugyanazt az enumértéket. A kliensválasztó ideiglenes objektumra hivatkozott, az új mezők mentése hiányzott. A cloud- és Blender-kód nem létező fejléceket is hivatkozott.

**Próba.** UI-módosítás után fordítsd a `Helix` célt is. A `candy` ágban futtasd a `helix_prefs_test` és `helix_guardrails_test` programokat. Régi beállításfájl betöltése után módosíts mezőt, ments, indítsd újra, majd ismételd meg a próbát Mégse gombbal. Ellenőrizd a magyar és angol kulcskészletet, a formázási paramétereket és a kliensazonosítók stabilitását.

<a id="trap-06"></a>
### TRAP-06 · A logó vagy a beállításablak csak resize után igazodik

**Megtörtént · UI.** A monitor megnyitása, a maximalizálás és az oldalsáv váltása ugyanúgy megváltoztatja a rendelkezésre álló helyet, mint az ablak kézi átméretezése.

**Próba.** Hasonlítsd össze a nyitás előtti, az első nyitott és az egy pixellel átméretezett képkockát. A méretet és eltolást az aktuális területből számold, még a gyermekpanelek rajzolása előtt. A nyitva maradt Settings ablak is kövesse a méretet. Ellenőrizd 4K felbontáson, nagyított Windows-skálázással és kis ablakban.

<a id="trap-07"></a>
### TRAP-07 · A beszélgetés visszaállítása és a fájlok visszavonása összekeveredik

**Megelőzés · `candy`.** A `ui/history.hpp` egy beszélgetés kontextusát őrzi. A `SnapshotManager` a workspace fájlmódosításaiért felel. A kettő egymástól független.

**Próba.** Tömörítés előtt ments egyedi azonosítójú, visszaolvasható másolatot. Szimulálj mentési hibát, és ellenőrizd, hogy az élő kontextus kezdete nem lépett tovább. Állíts vissza egy korábbi beszélgetést, majd külön teszteld az időközben kézzel átírt forrásfájl visszavonását. A kézi módosítás maradjon meg. Kapcsolódó próbák a `helix_history_test` és a CLI `--unit-only` módja.

<a id="runtime"></a>
## Modellek és integrációk

<a id="trap-08"></a>
### TRAP-08 · A modell olvasás nélkül talál ki egy fájlértéket

**Megtörtént · PEER és MCP.** A Llama 3.2 1B Instruct egy hihető, de hibás azonosítót adott vissza. Egy másik futásban a modell a fájl vázlatát kérte, majd az üres vázlatból üres fájlra következtetett.

**Védelem.** A delegált munkás csak a szükséges olvasóeszközöket lássa. A `candy` CLI sikeres olvasási művelet nélkül elutasítja a review-t. Ez önmagában még nem igazolja, hogy a modell a megfelelő fájlból helyes következtetést vont le.

**Próba.** Írj véletlen értéket egy elkülönített tesztfájlba. Ne add meg az értéket a promptban. Hasonlítsd össze a választ a tényleges fájllal, és ellenőrizd, hogy a projekt nem változott. A `candy` `dev/peer/live_loopback.py` próbája ezt végzi. A `dev/mcp/smoke.py` a szerver indulását, a listázást és egy valódi review-t ellenőriz. Két helyi TCP-végpont még nem két fizikai gép.

<a id="trap-09"></a>
### TRAP-09 · A művelet sikert jelez, mégsem történt meg

**Megtörtént · API, Blender, ComfyUI és NET.** Üres `Finished` esemény, állandó `1` feladatazonosító és feltétel nélküli sikeres kilépés is előfordult. Egy sandbox-tiltási próba nem igazolja az SSH vagy az FTP működését.

| Funkció | Mit tekints bizonyítéknak? |
|---|---|
| Blender | Valódi verzió, ismert objektumlista, olvasható PNG és változatlan eredeti `.blend` hash. |
| ComfyUI | A szerver által adott azonosító, ugyanahhoz az azonosítóhoz tartozó befejezett előzmény és várt kimenet. Külön teszteld a letöltést. |
| FTP, SFTP | A visszaolvasott bájtok egyeznek, ütközéskor a meglévő fájl érintetlen marad. A sima FTP-próba nem bizonyít FTPS-t. |
| MCP | A generált JSON vagy TOML beolvasható. A valódi kliensben külön ellenőrizd az inicializálást és az eszközhívást. |
| Cloud | Valódi streamdarabok, helyesen összefűzött eszközargumentumok, lezárás és hibás streamnél nulla végrehajtott mellékhatás. |

A teszt akkor informatív, ha elromlott végponttal vagy hibás adattal a várt módon megbukik. A munkanaplóban különítsd el az implementációt, a szimulált próbát és az élő tesztet.

<a id="trap-10"></a>
### TRAP-10 · A jogosultsági szöveg túl sokat vagy túl keveset ígér

**Megtörtént · Guardrails.** A hálózat nélküli shell mellett létezhet jóváhagyott hálózati eszköz. Az egész alkalmazásra vonatkozó „nincs hálózat” felirat így félrevezető.

**Próba.** Ugyanabban a workspace-ben hasonlítsd össze a felületet, a modellnek küldött eszközlistát és a végrehajtó döntését. Próbálj tiltott rendszermappát, útvonalkilépést, fájlrendszeri átirányítást, hard linket, hiányzó profilt és elutasított jóváhagyást. Biztonságos tesztadattal ellenőrizd, hogy nincs mellékhatás. A shellben létrehozott próbaállomány ne jelenjen meg az eredeti projektben.

<a id="trap-11"></a>
### TRAP-11 · A súlyok elférnek, a teljes kérés már nem

**Megelőzés · helyi inferencia.** A modellfájl méretéből nem számolható ki a használható kontextus. A KV-cache, az átmeneti munkaterület, a spekulatív dekódolás, a képfeldolgozás és a többi GPU-folyamat is fogyaszt memóriát.

**Próba.** Rögzítsd a GPU-t, modellt, kvantálást, KV-formátumot, kontextust és a többi betöltött modellt. Mérj betöltés előtt és után, hosszú prompt feldolgozásakor, generálás közben és felszabadítás után. Azonos körülmények között ismételd meg. A szöveges modellbetöltés, az eszközhívás és a vision három külön próba. [Helyi VRAM-vizsgálat](../docs/agent-harness-0a-vram-review.md)

<a id="trap-12"></a>
### TRAP-12 · Félbeszakadt stream, ismételt művelet vagy kiszivárgó fejléc

**Megtörtént · a korábbi maszkolás hibás volt.** A szóközre és idézőjelre épülő keresés az `Authorization` értékét érintetlenül hagyhatta. Tényleges kulcskiszivárgást a review nem igazolt.

**Megelőzés.** Alapesetben ne naplózz fejléceket vagy teljes hibatörzset. Tesztelj álértékekkel tömör, tagolt és hibás JSON-t. Az eszközhívás darabjait csak érvényes befejezés után add át a végrehajtónak. Részleges válasz vagy hálózati hiba után ne ismételj meg automatikusan írást. A Stop már az első token előtt is működjön.

**Próba a `candy` gyökeréből.** Fordítsd a `net_test` célt, majd futtasd a `python tests/cloud_mock.py` parancsot. A helyi HTTP-próba ellenőrzi a darabolt választ, hibás és megszakadt streamet, megszakítást, 401-et és 429-et. Éles kulcs nem szükséges.

<a id="trap-13"></a>
### TRAP-13 · Csak a jegyzék kerül az EXE mellé

**Megtörtént · `candy`.** A forrásmappa létezett, ezért a másolás sikerült, de az FFmpeg esetében csak a `MANIFEST.txt` került a csomagba. A 7-Zip könyvtárból is hiányoztak a binárisok. A fejlesztő gépén telepített programok és az EXE mellé kézzel bemásolt DLL-ek elfedhetik a hibát.

**Javítás.** A `candy` ágon a `third_party/runtime/stage.cmake` egyetlen forráskönyvtárból származó teljes készletet ellenőriz csomagonként. Újralinkelés nélkül futtatható a `cmake --build build --config Release --target helix_runtime` parancs. Kiadási buildhez a `-DHELIX_REQUIRE_RUNTIME=ON` kapcsolóval kérj hibát hiányzó készlet esetén.

**Próba.** Üres tesztmappában ellenőrizd a hat FFmpeg DLL-t és a 7-Zip három fájlját a jegyzékek alapján. A `helix_tools_test` mellé ne másolj kézzel FFmpeg DLL-t. A teszt ellenőrizze a betöltött ABI-t, hibás videó elutasítását és a ZIP, 7z, TAR műveleteket. Hiányos csomagforrásnál a szigorú másolási próba hibakóddal álljon le.

<a id="uj"></a>
## Új bejegyzés

Ha ugyanaz a hiba más tünettel jelentkezik, a meglévő bejegyzést egészítsd ki. Az azonosítókat tartsd meg, hogy a rájuk mutató hivatkozások érvényesek maradjanak.

~~~markdown
### TRAP-NN · A felhasználó által látható tünet

**Állapot és hatókör** – megtörtént vagy megelőzés, ág, platform, komponens.
**Reprodukció** – legkisebb bemenet és pontos lépések.
**Ok** – bizonyított kiváltó ok, vagy a még ellenőrizendő feltételezés.
**Javítás** – érintett fájl, felelős réteg és megőrzendő működés.
**Próba** – futtatható teszt vagy kézi lépések, elvárt eredmény és mellékhatás.
**Eredmény** – PASS, FAIL, MOCK vagy UNTESTED, szükség esetén commit.
~~~
