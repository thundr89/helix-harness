"""Run a real MCP initialize/list/call round trip against a temporary project."""
import asyncio
import sys
import tempfile
from pathlib import Path
import mcp

async def main():
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        source = root / "test.cpp"
        source.write_text("constexpr int helix_fixture = 754193;\n")
        params = mcp.StdioServerParameters(command=sys.executable, args=[
            "-I", str(Path(__file__).with_name("server.py").resolve()),
            "--workspace", str(root), "--model", sys.argv[1] if sys.argv[1].startswith("lmstudio:") else str(Path(sys.argv[1]).resolve())])
        async with mcp.stdio_client(params) as streams:
            async with mcp.ClientSession(*streams) as client:
                await client.initialize()
                listing = await client.list_tools()
                assert [t.name for t in listing.tools] == ["helix_review"]
                print("PASS initialize, tools/list", flush=True)
                reply = await client.call_tool("helix_review", {"task":
                    "Read test.cpp with read_lines and give the integer assigned to helix_fixture."})
                print(reply.content)
                assert "754193" in str(reply.content)
                assert list(root.iterdir()) == [source] and source.read_text().endswith("754193;\n")
                print("PASS local delegate and unchanged workspace")

asyncio.run(main())
