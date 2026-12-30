# HELIX 0A – Gemma 4 12B és Qwen 3.5 9B a 16 GB-os RTX 5070 Ti-n

**Javaslat:** az első build tartalmazza mindkét adaptert. A változatlan Basalt első kontrollmérése Gemma 4 12B legyen, kezdetben drafter nélkül, FP8 KV-val. A [v2 terv](agent-harness-design-v2.md) Qwen 9B-re vonatkozó kilépési feltétele ettől még nyitott marad.

Vizsgált forrás: [Basalt 0ef033aee](https://github.com/jesdga95/basalt/tree/0ef033aee23e0db36a6c0f85b23f7b13fe97d952), a helyi Git szerint `v0.12.0-225-g0ef033aee`. A mérés azonosítója a commit legyen. Az alábbi számok forráskód alapján számolt becslések, kivéve az egyszeri GPU-lekérdezést. Build, konverzió és modellfuttatás nem történt.

## Mi fér el?

Az [adapter dokumentációja](../../third_party/basalt/docs/models/gemma4.md) 13,4 GiB-os szöveges csomagot és a drafterrel együtt kb. 11,5 GiB kártyán tárolt súlyt közöl. A BF16 tokenembedding RAM-ban marad. A tervben külön mérjük a GPU-n futó rétegeket, a GPU-n tárolt KV-t és a hoston tartott súlyokat. A szó szerinti „minden súly VRAM-ban” feltételt ez a betöltési mód nem teljesíti.

### Egy beszélgetés nyers KV-igénye

A [Google konfigurációja](https://huggingface.co/google/gemma-4-12B-it/blob/main/config.json), a [réteggeometria](../../third_party/basalt/src/models/gemma4/pack.hpp), a [2048 soros promptblokk](../../third_party/basalt/src/models/gemma4/model.hpp), a [cellaméret](../../third_party/basalt/include/basalt/models/gemma4/kernels.hpp) és a [Basalt memóriafüggvényei](../../third_party/basalt/src/models/gemma4/model.cpp) alapján:

- 40 csúszóablakos réteg FP8 gyűrűje összesen `40 × (1024 + 2048) × 8 × 256 × 2 = 480 MiB`.
- A 8 teljes figyelmű rétegben K és V közös tárolót használ. FP8 esetén `8 × 1 × 512 = 4096 bájt/token` a növekmény.
- Az FP16 kétszeres, az NVFP4 a skálákkal együtt 9/16-szoros tárhelyet igényel az FP8-hoz képest.

| Teljes kontextus | FP16 | FP8 | NVFP4 |
|---:|---:|---:|---:|
| 8192 | 1024 MiB | 512 MiB | 288 MiB |
| 16 384 | 1088 MiB | 544 MiB | 306 MiB |
| 32 768 | 1216 MiB | 608 MiB | 342 MiB |

A táblázat nem foglalja magában a pool lapkerekítését, a logits puffert, a munkaterületet és a futásidejű tartalékot. A [promptkód](../../third_party/basalt/src/models/gemma4/prompt.cpp) NVFP4 KV mellett 32k-nál két további, összesen 64 MiB-os FP16 puffert kér. Így a nyers 266 MiB megtakarításból ezen a két tételen együtt kb. 202 MiB marad.

### 32k FP8, drafterrel

Az egyszeri `nvidia-smi` lekérdezés 16 303 MiB összes és 14 447 MiB szabad memóriát mutatott. A szabad érték terhelésfüggő, a CUDA-kontextus létrehozása is módosíthatja.

| Tétel | MiB |
|---|---:|
| Szabad VRAM a lekérdezéskor | 14 447 |
| Dokumentált GPU-súlyok, kerekített érték | −11 776 |
| [Alapértelmezett Basalt-tartalék](../../third_party/basalt/include/basalt/models/vram_reserve.hpp) | −1024 |
| Nyers FP8 KV | −608 |
| Egy session és logits a tervezőben | −32 |
| A megosztott munkaterület fix része | −256 |
| Prompt FP32 pufferek, aktivációk nélkül | −520 |
| **Még elszámolható keret a többi tételre** | **≈231** |

A prompt FP32 puffereihez 2048 sorral, 3840-es rejtett mérettel, 8192-es maximális Q-, 2048-as KV- és 15 360-as MLP-szélességgel számoltam. A fennmaradó keretből még aktivációk, dekódolási pufferek és egyéb munkaterületek jönnek le. A 231 MiB nem mért szabad memória. Az FP8 súlyos, drafteres beállítás ezen az asztalon kockázatos. A 32k → 8k csökkentés csak 96 MiB nyers FP8 KV-t szabadít fel.

A [konverter](../../third_party/basalt/tools/convert/checkpoint_gemma4.py) szerint az MLP három mátrixának FP8 → NVFP4 átalakítása elméletileg `48 × 3 × 3840 × 15360 × (1 − 36/64)` bájt, azaz kb. **3,46 GiB** megtakarítás. Ez külön konverzió. Az így kapott modell pontosságát és sebességét külön kell mérni.

## Javasolt mérési sorrend

1. PowerShellben a CMake argumentuma egyben maradjon: `"-DBASALT_MODELS=gemma4;qwen35"`. A [modellválasztás](../../third_party/basalt/cmake/models.cmake) és a [grammar könyvtár](../../third_party/basalt/cmake/programs.cmake) léte igazolt. Az in-process linkelést, a megszakítást és az újraindítást külön integrációs teszt igazolja.
2. A helyi pack tényleges útvonalával futtassuk az alábbi [GPU-tervezést](../../third_party/basalt/docs/configuration/gpus.md) 8192, 16 384 és 32 768 tokenre. A teljes KV előfoglalása kizárja, hogy az üres pool sikeres indulását tekintsük eredménynek.

   ```powershell
   .\bin\basalt.exe --model .\gemma4-12b.basalt --serve --max-running 1 --max-context 32768 --kv fp8 --kv-pool full --spec 0 --gpu-plan
   ```

3. Rögzítsük a verdict, free, weights, reserve, workspace, kv.bytes és kv.full értékeket. Assistantot tartalmazó packnál ismételjük meg a próbát a `--spec 0` elhagyásával. A spekulatív ablak kettőre rövidítése továbbra is betölti az assistantot.
4. A megfelelő konfigurációkat valódi, közel teljes kontextusú prefill és decode alatt, majd megszakítás és új kérés után is mérjük meg. Hagyjunk helyet a válasznak. Futtassuk le a próbát a szokásos HELIX-terhelés mellett is.
5. Ha kevés a tartalék, az MLP-NVFP4 változatot próbáljuk FP8 KV-val. A cache-találati arányt külön mérjük ismételt, azonos prefixű kérésekkel. A KV kapacitása önmagában nem igazolja a prefix újrafelhasználását.

## Qwen 9B – külön kompatibilitási feladat

A [Qwen-konfiguráció](https://huggingface.co/Qwen/Qwen3.5-9B/blob/main/config.json) 4096-os szélességet és 32 value headet ad meg. A [prefill](../../third_party/basalt/src/kernels/cuda/gdn_prompt.cu) tartalmaz 16/32-es ágat. Legalább három kódhely érintett.

- A [decode ellenőrzése](../../third_party/basalt/src/kernels/cuda/gdn_window.cu) nem fogadja el a 4096-ot.
- A [kernelválasztó](../../third_party/basalt/src/kernels/cuda/gdn_window_launch.cuh) külön 4096-os ág nélkül NJ=8-ra esik vissza. A szükséges érték 4096/256 = 16. Az ellenőrzés önálló feloldása hibás kernelt választhat.
- A [konverter](../../third_party/basalt/tools/convert/checkpoint_qwen35.py) a [48-as alapértéket](../../third_party/basalt/tools/convert/model_sections.py) használja. A fejszámot a támogatott geometriák ellenőrzésével, checkpointonként kell kezelni, a 48-as út megtartásával.

Az elfogadáshoz szükséges a 32 és 48 fejes súlyátrendezés tesztje, valamint rövid és többblokkos prefill utáni dekódolás összevetése egy ismert helyes referenciával. A sikeres fordítás ehhez kevés.
