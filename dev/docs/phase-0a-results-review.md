# HELIX – A 0A eredményei és a 0B indítása

**Javaslat:** indulhat a 0B integrációs próba a Gemma 4 12B NVFP4-F8 modellel. A Qwen 3.5 9B port külön feladat maradhat. A [mérési jegyzőkönyv](phase-0a-results.md) a Gemma alkalmasságát alátámasztja, a [v2 terv](agent-harness-design-v2.md) Qwen-specifikus követelményeit nem igazolja. A modellváltást külön tervezési döntésként érdemes rögzíteni.

Az ellenőrzés a jegyzőkönyv és a helyi Basalt 0ef033aee forrásának összevetése. A benchmarkot nem futtattam újra.

## A mérésből levonható következtetések

| Terület | Értékelés |
|---|---|
| 32k FP8 KV, spec 7 | A [GPU-terv](../../third_party/basalt/docs/configuration/gpus.md) szerint 14 158 − 9899 = 4259 MiB marad a tartalékkal együtt. Az 1024 MiB tartalékon túl 3235 MiB, azaz 3,16 GiB tervezhető. A 9899 MiB tervezett foglalás. A tényleges csúcsot prefill és decode alatt kell mérni. |
| KV kapacitás | A 626 MiB előfoglalás és a 640 MiB teljes becslés összhangban van a 608 MiB nyers KV-val. A 32k-s célhoz a KV mérete megfelelő. |
| Drafter | 405 MiB többlet. A teljesítményelőny megítéléséhez ugyanazt a conv és grammar tesztet spec 0 mellett is mérni kell. |
| Sebesség | A 171 tok/s beszélgetés és a 145 tok/s grammar használható kiindulópont. A 330 tok/s strukturált teszten 97,8% volt a drafter elfogadási aránya. Ezt külön eredményként kezeljük. |
| Prefix | A két meleg append kör súlyozott találati aránya 3562/3684 = 96,69%. A hosszú tool-kimenet, szerkesztett előzmény és párhuzamos munkamenet még nincs lefedve. A hideg kérés teljes 1754 tokenjéből önmagában nem következik az alap prompt mérete. |
| Cancel | A 0,06 ms kliensoldali lezárás. A recovery sikerült, de a motor leállási ideje, az első token előtti megszakítás és a korábbi kérésből visszamaradt események kezelése még mérendő. |

## A 0B első műszaki döntése

A [run_session](../../third_party/basalt/src/program/serve/session_engine.hpp) stdin/QUIT vezérelt kiszolgáló ciklus. Az [Engine](../../third_party/basalt/include/basalt/program/engine_session.hpp) külön gyermekfolyamattal kommunikál. Közvetlen C++ integrációhoz a [ModelAdapter és ModelSession](../../third_party/basalt/include/basalt/model/adapter.hpp) rétegen érdemes egyetlen munkamenetes próbát készíteni. A hívások a prefillt blokkokban, a dekódolást ablakokban kezelik. A CLI az elfogadott tokenek kiadását és a motor tényleges felszabadulását külön mérje.

A [Gemma szerveroldali formázója](../../third_party/basalt/serve/models/gemma4.py) kezeli a chat sablont, a gondolkodási csatornát és az eszközhívásokat. Az in-process útvonalon ellenőrizni kell a bemeneti tokenazonosítók és a feldolgozott események egyezését. A generikus `<think>` keresése nem kezeli a Gemma `<|channel>thought` jelölését.

## Javasolt minimális elfogadási próba

1. Azonos bemenet mellett hasonlítsuk össze a szerver és a C++ útvonal tokenazonosítóit. Legyen külön eset a több darabban érkező csatornajelölőre és a tool-hívásra.
2. Ismételjük meg a hideg és két meleg kérést. Mérjük külön az első generált és az első látható választoken idejét.
3. Szakítsunk meg egy hosszú prefillt az első token előtt, majd egy választ dekódolás közben. Rögzítsük a cancel kérését, az utolsó tokent, a lezárási eseményt és a következő kérés indulását. Minden kérés pontosan egyszer záruljon le.
4. Indítsunk azonnal új kérést eltérő azonosítóval. A régi kérésből ne érkezzen át token vagy félbehagyott eszközhívás. Ismételjük meg reset és újratöltés után is.
5. Naplózzuk a teljes GPU szabad memóriájának minimumát a szokásos HELIX-terhelés mellett, azonos 32k bemeneti és kimeneti kerettel, spec 0 és 7 beállítással. A napi profilt a tényleges VRAM és az azonos feladatokon mért idő alapján válasszuk ki.
