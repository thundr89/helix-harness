# Jóváhagyott shell és build Windows alatt

## Cél és határok

Az Agent Windowból és a CLI-ből lehessen diagnosztikai parancsot futtatni, CMake-projektet fordítani és tesztelni. A parancs, a forrásfa, a projekt által hívott program és a kimenet is lehet megbízhatatlan. Egy build konfigurálása, tesztje vagy egyéni lépése tetszőleges kódot futtathat. A modell soha nem kap korlátlan gazdagép-shellt.

## Sorrend

1. A terv és a két terjesztési feladat mentése. Az Artifact ág beolvasztása a mainbe a helyi monitorváltozások megőrzésével. Release build és regressziós ellenőrzés.
2. Az eddigi közvetlen cmd.exe indítás lecserélése közös, zárt Windows-futtatóra. Más platformon vagy sikertelen izoláció esetén a funkció maradjon tiltva.
3. Az eszközök visszakötése az AgentCore, a CLI és a GUI jóváhagyási útjába. A házirend és a tényleges hatókör megjelenítése a Guardrails oldalon.
4. Izolált tesztprojekt, negatív próbák, leállítás és ismételt indítás ellenőrzése. A bizonyított képességek és korlátok dokumentálása.

## Végrehajtási szerződés

- Csak írható, ellenőrzött projektben, eszközös módban jelenjenek meg a sémák. A kérés ellenőrzése a modellhívás és külön a végrehajtás előtt is történjen meg. Olvasási módban, a rendszerkönyvtárakban, a védett profilokban vagy jóváhagyó nélkül nincs futtatás.
- A run_cmd egyszeri, nem interaktív Windows-parancs. A helix_action strukturált build, check vagy test művelet. A cél neve szűk karakterkészletű, az útvonalakat, a generátort és a programokat a harness választja. Nincs gazdagépes clean vagy tetszőleges plusz argumentum.
- A jóváhagyás a konkrét műveletre szól. A felület mutassa a parancsot vagy műveletet, a projektet és az izolációt. Nincs profilból, skillből vagy korábbi kattintásból örökölt engedély. Megszakításkor a függő kérés is elutasítandó.
- Minden futáshoz egyedi sandbox és külön AppContainer-azonosító tartozzon, hozzáadott hálózati képesség nélkül. Csak az új munkakönyvtárra adunk írási jogot. A valódi projekt ACL-je nem változik. A bemenet egy méret- és darabszámkorlátos forrásmásolat, a Git-metaadatok, ismert titokfájlok, korábbi buildkimenetek és fájlrendszeri átirányítások nélkül. Ez nem teljes titokfelismerés. A parancs a másolt forrásokat olvashatja.
- A munkakönyvtár, a TEMP, a gyorsítótár és a felhasználói környezet a sandboxra mutasson. A gyermek csak kijelölt környezeti változókat és szabványos I/O-handle-öket örököljön. A szülő ne használjon projektből feloldott parancsértelmezőt vagy buildprogramot.
- A folyamat induljon felfüggesztve. AppContainer-token ellenőrzése és Job Objecthez rendelés után indulhat felhasználói kód. A Job Object korlátozza az összes folyamatot és a memóriát, időtúllépés, Stop vagy a harness kilépése zárja le a teljes folyamatfát. Indítási hiba esetén nincs gyengébb tartalék út.
- A CMake tiszta konfigurációval, külön buildkönyvtárban fusson, lehetőleg Ninja és MSVC használatával. A test indítsa a buildet, majd a CTestet ugyanott. Ne importáljuk a gazdagép CMakeCache.txt fájlját. A build igazolása az első cél, bináris automatikus visszamásolása vagy indítása a gazdagépen tilos.
- Korlátos kimenet, kilépési kód, időtúllépés és hibaüzenet kerüljön a felületre. A kimenet adat, nem utasítás. A folyamatfa leállása után a saját ideiglenes mappa takarítása ne kövessen junctiont.

## Elfogadás

- Valódi shell olvassa a másolatot, ott ideiglenes fájlt készít, a gazdagép forrása változatlan. Külön teszt a külső fájl írására, a környezeti titokra, átirányításra és az elégtelen engedélyre.
- Működő C++ mintaprojekt konfigurálása, fordítása és CTest futtatása. Hibás cél, fordítási hiba és rosszindulatú buildlépés esetén kontrollált hibajelzés, a gazdagép tesztfájlja változatlan.
- Elutasítás, hiányzó jóváhagyó, időtúllépés, Stop, nagy kimenet, hibás parancs és utána új sikeres futás. A többi üzemmód, az Artifact, a Git és a Guardrails tesztjei továbbra is fussanak.
- A Windows ACL-ek más programok által már megadott jogait az AppContainer nem vonja vissza. A sandbox nem virtuális gép. A teljes CUDA-projekt fordíthatóságát a kis mintán túl külön kell igazolni.

## Megvalósítási döntés

A Ninja a tesztgépen nem tudott névvel ellátott csatornát nyitni az AppContainerben. A megvalósítás az MSVC mellé telepített NMake-et használja. A CMake próbafordításai is Release módban futnak, így a Debug PDB-kiszolgáló nem szükséges. A build és a check egyaránt konfigurál és fordít, a test ezt követően az összes regisztrált tesztet futtatja. A target csak a fordításra vonatkozik.

## Windows referenciák

- [AppContainer isolation](https://learn.microsoft.com/en-us/windows/win32/secauthz/appcontainer-isolation)
- [Folyamatattribútumok](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-updateprocthreadattribute)
- [Job Objects](https://learn.microsoft.com/en-us/windows/win32/procthread/job-objects)
