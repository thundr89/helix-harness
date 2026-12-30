# Helyben terjesztett függőségek

- [ ] **FFmpeg** – a HELIX csomaghoz tartozó, verziórögzített futtatókörnyezet. Külön DLL-ek is megfelelnek. Ellenőrizni kell a Basalt ABI-kompatibilitását, az összes szükséges függőséget, a terjesztési feltételeket, a videó tényleges dekódolását és a hibajelzést. Tiszta Windows gépen Blender és külső PATH nélkül működjön.
- [ ] **7-Zip** – a HELIX-szel terjesztett saját 7-Zip könyvtár, külön DLL is megfelel. A meglévő Explorer és Artifact számára maradjon a korlátos, csak olvasó archívumböngészés. A ZIP, 7z és TAR próbák, a hibás útvonalak és a túlméretes kimenet ellenőrzése telepített 7z.exe nélkül is fusson. A frissítés és a licencmellékletek kerüljenek a csomagolási folyamatba.
