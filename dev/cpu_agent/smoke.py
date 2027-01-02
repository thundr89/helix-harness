"""Run with the pinned models present and dev/mcp dependencies installed."""
import asyncio
import io
import json
from pathlib import Path
import struct
import sys
import tempfile
from unittest.mock import patch

import mcp
from client import Ranker
from worker import frame, receive, validate

ROOT = Path(__file__).resolve().parents[2]


async def main():
    for message in (struct.pack("<I", 300000), struct.pack("<I", 1) + b"!", b"\x01\0\0\0"):
        try:
            receive(io.BytesIO(message))
        except (ValueError, EOFError):
            continue
        raise AssertionError("Invalid input accepted")
    for question, snippets in [("", ["x"]), ("x", ["a"] * 21), ("x", ["a" * 4097])]:
        try:
            validate(question, snippets)
        except ValueError:
            continue
        raise AssertionError("Invalid input accepted")
    try:
        frame({"q": "x" * 300000})
    except ValueError:
        pass
    else:
        raise AssertionError("Oversized input accepted")
    query = "Where is a file downloaded from the web?"
    docs = ["static void set_window_color()", "WebTools::download(url, file_path)"]
    r = Ranker()
    try:
        with patch("client.psutil.virtual_memory") as memory:
            memory.return_value.available = 1024
            assert await r.rank(query, docs) == ([0, 1], "low_memory")
        assert await r.rank(query, docs) == ([1, 0], "ranked")
        proc = r.proc
        for i in range(100):
            order, status = await r.rank(query, docs if i % 2 == 0 else docs[::-1])
            assert status == "ranked" and order[0] == 1 - i % 2 and r.proc == proc
        proc.kill()
        await proc.wait()
        assert await r.rank(query, docs) == ([0, 1], "fallback")
        assert await r.rank(query, docs) == ([1, 0], "ranked")
        with patch.object(r, "_exchange", side_effect=asyncio.TimeoutError):
            assert await r.rank(query, docs) == ([0, 1], "fallback")
        assert await r.rank(query, docs) == ([0, 1], "disabled")
    finally:
        await r.close()
    r = Ranker()
    task = asyncio.create_task(r.rank(query, docs))
    while not r.proc and not task.done():
        await asyncio.sleep(.01)
    assert await r.rank(query, docs) == ([0, 1], "busy")
    task.cancel()
    try:
        await task
    except asyncio.CancelledError:
        pass
    assert not r.proc
    print("PASS validation, 100 requests, memory, crash, restart, timeout, cancellation")
    with tempfile.TemporaryDirectory() as root:
        for enabled in (False, True):
            args = ["-I", str(ROOT / "dev/mcp/server.py"), "--workspace", root, "--model", "lmstudio:unused"]
            if enabled:
                args += ["--cpu-ranker", "multi"]
            params = mcp.StdioServerParameters(command=sys.executable, args=args)
            async with mcp.stdio_client(params) as streams:
                async with mcp.ClientSession(*streams) as client:
                    await client.initialize()
                    names = {t.name for t in (await client.list_tools()).tools}
                    assert names == ({"helix_review", "helix_rank"} if enabled else {"helix_review"})
                    if enabled:
                        result = await client.call_tool("helix_rank", {"question": query, "snippets": docs})
                        assert json.loads(result.content[0].text) == {"status": "ranked", "indices": [1, 0]}
            assert not list(Path(root).iterdir())
    print("PASS MCP default and opt-in, unchanged workspace")


if __name__ == "__main__":
    asyncio.run(main())
