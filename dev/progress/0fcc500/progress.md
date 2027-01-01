# Gamescript · progress · 0fcc500

## GS-0FCC500-01 · Kész

A mentett beszélgetés és a képernyőkép ugyanazt az ImGui-hibát rögzítette. A közös chatnézetben a sikeres `BeginPopupContextWindow("chatctx")` után hiányzott az `EndPopup()`, így az `EndChild()` még nyitott popup mellett futott. A javítás bekerült a Release buildbe és a gamescript Testbuildbe. A felhasználó visszaigazolta, hogy a jobb kattintás működik.

## GS-0FCC500-02 · Kész, automatizált ImGui-próbával

A közös Agent és IDE chatnézetben az egérhúzás UTF-8 karakterhatárokhoz igazodik. A kijelölés tört sorokon és üzenetek között is folytatható. A Ctrl+C és a helyi menü Másolás művelete a kijelölt megjelenített szöveget másolja. A teljes üzenet és a teljes beszélgetés külön másolási lehetősége megmaradt. Az automatizált ImGui-próba ékezetes karakterre, üzenethatáron áthúzásra, sortörésen átívelő kijelölésre és a Mind kijelölése műveletre sikeres. A Release build elkészült és frissítette a gamescript Testbuild/Helix.exe fájlt. A csomagolt alkalmazásban kézi próbát nem futtattam.

## GS-0FCC500-03 · Git-visszajelzés javítva, UI-próba függőben

A vizsgált mentett Git-lekérdezés az F:/HELIX/TOOL workspace-ben, a main ágon futott. A gamescript HEAD és a helyi origin/gamescript követőág között 0/0 az eltérés. A gamescript worktree-ben a `git push --dry-run --no-verify origin HEAD` eredménye `Everything up-to-date`. A korábbi UI push pontos kimenete nem maradt fenn. A Git panel eddig eldobta a push sikeres kimenetét és elnyelte a stderr-t. Most mindkettőt megjeleníti, és sikertelen push után újra lehet próbálni. A próba távoli refet és kiadási hookot nem érintett.

## GS-0FCC500-04 · A naplózott eset diagnózisa kész, a workspace-panasz nyitott

A két elutasított read_lines előtt ugyanabban a beszélgetésben sikeres belső olvasások vannak. Mindkét elutasítás nyolc korábbi eszközlépés után érkezett. Az AgentCore az összegző lépés előtt lezárja az eszközlistát, és a korábbi hibaüzenet ezt workspace-tiltásként jelenítette meg. A válasz most külön jelzi a kör eszközeinek lezárását. A naplóban ehhez nem tartozik gamescript worktree-ben futó sikertelen szerkesztési hívás. A worktree gyökeréből futtatott helix_guardrails_test eredménye 46 sikeres, 0 sikertelen ellenőrzés.

## GS-0FCC500-05 · Kész, automatizált ImGui-méretpróbával

A worktree-váltó és a helyi menük közös stílust kaptak. A menü betűmérete, belső margója és sorköze az aktuális monitor magasságához igazodik. Az ImGui-próba 1080p-n 20 px-es betűt, 14 px-es bal margót és 28 px-es sortávolságot mért. 2160p-n ezek rendre 32, 22 és 44 px. A próba a menüstílus visszaállítását is ellenőrizte. A Release build frissítette a gamescript Testbuildet. Fizikai monitoron nem történt vizuális próba.

## GS-0FCC500-06 · Kész

A menü méretei az előző változat nagyjából kétharmadára csökkentek. Az ImGui-próba 1080p-n 13 px-es betűt, 9 px-es bal margót és 18 px-es sortávolságot mért. 2160p-n ezek rendre 22, 15 és 30 px. A Release build frissítette a gamescript Testbuildet.

### GS-0FCC500-04 · A mentett körök ellenőrzése

A HELIX-Engine profil a két érintett körben (a2580e és 62f04f) nyolc sikeresen visszatérő eszközhívást futtatott. A kilencedik kérés mindkét esetben read_lines volt, az eszköz nélküli összegző lépésben. A régi futás loop_guard állapotot mentett, mert ekkor már üres volt az eszközlista. Az ellenőrzött workspace-előzményekben nem volt edit_block, run_cmd, helix_action vagy git_change kísérlet. A gamescript gyökérből ismét futtatott guardrail-teszt eredménye 46/46.

## GS-0FCC500-07 · Kész, külön tesztcsomagban

A fájlonkénti olvasási sorozat öt kérést enged. Másik fájl, más eszköz vagy módosult fájltartalom új sorozatot indít. A hatodik kérés célzott keresést és sortartományt ajánl, és a modell egyszer továbbléphet egy új, explicit, legfeljebb 200 soros tartománnyal. A célzott teszt igazolta a határt, a helyreállító olvasást és a sorozat megszakítását. A Release build elkészült. A Testbuild gyökere Windows-fájlzár miatt nem volt cserélhető, ezért a friss csomag a Testbuild/_read-limit könyvtárba került. Az egyéni limit a közös backlogban AGENT-BACKLOG-02.

## GS-0FCC500-08 · Elkészült, Release builddel ellenőrizve

Az Agent és IDE chat közös modellgombja kattintáskor a beállított modellmappát ellenőrzi a Backend oldal szűrőjével. Ha másik modellfájl is elérhető, a gomb legördülő listát nyit. Alternatíva hiányában a Backend beállítások nyílnak meg. A gyorsváltás menti a kiválasztott modellt, és a következő kérés tölti be. Futó kérés alatt a listából nem lehet váltani. A gamescript Testbuild frissült. Kézi UI-próba és tényleges modellbetöltés nem történt.

## GS-0FCC500-09 · Elkészült, célzott állapotpróbával

A chat EN gombja a Küldés gomb formáját és színét használja. A fordítás a szerkeszthető piszkozatba kerül, az eredeti küldésig visszaállítható. A Ctrl+Shift+Enter érvényes, megváltozott fordítás után küld. Az időközben átírt piszkozat és a másik beszélgetés érintetlen marad. A célzott állapotpróba ellenőrizte a fordítás alkalmazását és a küldési jelzést, az átírt piszkozatot, a másik beszélgetést, a hibát, a változatlan kimenetet és a megszakítást. A Release build frissítette a gamescript Testbuildet. Élő fordítómodelles, kézi UI-próba nem történt.

## GS-0FCC500-10 · Elkészült, Git-tesztekkel ellenőrizve

Az editor helyi menüjéből, a Git-panel Eltérés megnyitása fülön gombjával, illetve a chatbe írt /diff paranccsal nyílik külön, bezárható diff fül. A /diff fájlparaméter nélkül az aktív fájlt használja. A Git-panelből a kiválasztott stage-elt vagy munkapéldánybeli diff jelenik meg. A normál megnyitás, a fájlváltozás és a Git-panel előnézete nem nyit diff fület. A helix_tools_test 74/74 ellenőrzése sikerült, köztük a tiszta és még nem követett fájl mindkét Git-motorral. A Release build frissítette a gamescript Testbuildet. Kézi UI-próba nem történt.

## GS-0FCC500-11 · Elkészült, ImGui-interakciópróbával

Az IDE Explorer fájlsorain a jobb kattintás helyi menüt nyit. A menü műveletei a megnyitás, a diff külön fülön, illetve a relatív és a teljes útvonal másolása. A jobb kattintás önmagában nem vált fület. Az ImGui-próba a bal kattintásos kiválasztást és a jobb kattintással megcélzott sor saját menüjét igazolta. A Release build frissítette a gamescript Testbuildet. Kézi UI-próba nem történt.

## GS-0FCC500-12 · Elkészült

Az IDE fájlmenü Fájl mappájának megnyitása művelete a kattintott fájl szülőmappáját nyitja meg a Windows Intézőben. A Release build elkészült és frissítette a gamescript Testbuildet. Kézi UI-próba nem történt.
