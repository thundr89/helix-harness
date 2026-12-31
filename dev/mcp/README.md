# HELIX helyi MCP-alügynök

A külső kliens stdio-n indítja a Python MCP-szervert. Az egyetlen eszköz a `helix_review(task)`. Minden kérés külön modellfolyamatot indít, majd felszabadítja a VRAM-ot. Az egyszerre futó második feladatot a szerver elutasítja. A kliens nem választhat új modellt, programot vagy workspace-t. A 125 másodperces folyamatkorlátba a modell betöltése is beleszámít.

A külső agent a megadott mappa olvasható tartalmát lekérheti és a választ felhőbe továbbíthatja. Csak megosztható projektet adj meg. A szerver nem szűri megbízhatóan a forrásba írt titkokat. A modell kizárólag listázást, keresést és fájlolvasást kap, külső hálózatot, shellt, letöltést, szerkesztést, skillbetöltést és perzisztens beszélgetésnaplót nem. A visszatérő szöveg ellenőrizendő javaslat.

Az LM Studio helyben betöltött modellje is választható a modellfájl helyett. Például a `lmstudio:qwen/qwen3.5-9b` érték a 127.0.0.1:1234 végpontra irányítja a kérést. Ekkor nincs új Basalt-betöltés. A HELIX Settings → MCP lapon a Test a megadott Python és a függőségek elérhetőségét ellenőrzi. Az Export új fájlt készít a HelixUI mappában, meglévőt nem ír felül.

## Telepítés

A worktree gyökeréből, a Release helix_agent_cli cél fordítása után, Python 3.11 használatával. A modell elérési útja a saját helyi csomagra mutasson.

~~~powershell
python -m pip install -r dev/mcp/requirements.txt
$model = 'E:/basalt-v0.11.0-windows-x64/bin/models/Qwen3.5-9B-NVFP4.basalt'
python -I dev/mcp/smoke.py $model
python -I dev/mcp/server.py --workspace $PWD --model $model --config codex
~~~

A --config csak kiírja a helyi útvonalakat tartalmazó részletet. A meglévő beállításokhoz add hozzá a helix bejegyzést, a többi szervert hagyd meg.

| Érték | Beállítás |
|---|---|
| codex | config.toml, mcp_servers.helix. Az alternatív parancsot a codex mcp add --help mutatja. |
| cursor | [mcp.json](https://cursor.com/docs/context/mcp), mcpServers.helix |
| antigravity | [mcp_config.json](https://antigravity.google/docs/mcp/), mcpServers.helix |
| opencode | [opencode.json](https://opencode.ai/docs/mcp-servers), mcp.servers.helix. Régebbi kiadásokban közvetlenül mcp.helix. |

A teszt ideiglenes projektből kiolvastat egy számot, és ellenőrzi, hogy a mappába nem került másik fájl. A grafikus HELIX és az MCP-folyamat külön modellt tölt be. Kevés szabad memória esetén előbb ürítsd a grafikus backend modelljét.
