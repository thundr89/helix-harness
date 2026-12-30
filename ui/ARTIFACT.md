# Artifact előnézet

Az **Agent Window** jobb oldalán a válasz és az előnézet egymás mellett olvasható. A panel szélessége a középső elválasztóval állítható.

![Az IDE sötét témával](ide-dark.png)

## Használat

- A felső **Artifact** gomb a legutóbbi kész választ nyitja meg.
- Egy korábbi válasz mellett is választható az **Artifact**.
- A mappa ikonnal helyi Markdown-dokumentumot vagy képet nyithatsz meg.

| Művelet | Vezérlő |
| --- | --- |
| Panel nyitása és bezárása | Ctrl+Shift+A |
| Markdown forrása | Kód ikon |
| Fájl újraolvasása | Környíl |
| Kép méretezése | Fit, −, 1:1, + |

## Helyi képek

A képhivatkozás külön sorban álljon. A relatív útvonal fájlnál a dokumentum könyvtárából, válasznál a workspace gyökeréből indul.

~~~markdown
![IDE](ide-dark.png)
~~~

> Az előnézet nem küldi el a megnyitott fájlt a modellnek. HTML-t és szkripteket nem futtat, távoli képeket nem tölt le.

A támogatott részhalmaz címsorokat, félkövér szöveget, soron belüli kódot, felsorolást, idézetet, elválasztót, kódblokkot, egyszerű táblázatot és önálló képsorokat tartalmaz. Az összetett beágyazásokhoz használd a forrásnézetet.

A Markdown korlátja 1 MiB. PNG, JPEG, BMP és GIF első képkockája nyitható meg, legfeljebb 32 MiB és 64 millió képpont fájlonként. A hosszabb oldal előnézete legfeljebb 4096 pixel. Egy dokumentumhoz legfeljebb nyolc kép és 64 MiB összesített RGBA képadat tartozhat.
