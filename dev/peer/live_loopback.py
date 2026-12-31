"""Opt-in loopback probe. Pass already loaded LM Studio model identifiers."""
import asyncio
from contextlib import redirect_stdout
import io
import json
from pathlib import Path
import secrets
import sys
import tempfile
from types import SimpleNamespace
from unittest.mock import patch, AsyncMock

import peer
from test_peer import channels


async def probe(root, model):
    marker = secrets.token_hex(6)
    (root / "probe.txt").write_text("Verification token: " + marker)
    args = SimpleNamespace(cli=Path("build/Release/helix_agent_cli.exe").resolve(),
                           model="lmstudio:" + model, id=None,
                           task="Use read_lines on probe.txt, start 1, end 1. Reply with the verification token only.")
    invitation = peer.Invitation()
    records = {}
    output = io.StringIO()
    with redirect_stdout(output), patch.object(peer, "confirm", AsyncMock()) as confirm, \
         patch.object(peer, "prompt", AsyncMock(return_value=invitation.pin)), \
         patch.object(peer, "save", lambda r: records.update({r["role"]:r})):
        async with channels() as (h, c):
            await asyncio.gather(peer.host(h,root,invitation),peer.join(c))
        assert confirm.await_count == 2 and len({a.args[0] for a in confirm.await_args_list}) == 1
    # One Windows user cannot have two credentials with the same target.
    # Run each endpoint in its own task with its own in-memory trust record.
    host, client = records["host"], records["client"]
    async def serve(ch):
        await peer.serve(ch, host, args)
    async with channels(timeout=145) as (h, c):
        with redirect_stdout(output), patch.object(peer,"load",lambda pair:
                host if asyncio.current_task() is server else client):
            server = asyncio.create_task(serve(h))
            await asyncio.gather(server, peer.delegate(c,client,args))
    msg = json.loads(output.getvalue().splitlines()[-1])
    assert (root / "probe.txt").read_text() == "Verification token: " + marker
    return marker in msg["result"]


async def main():
    ok = bool(sys.argv[1:])
    for name in sys.argv[1:]:
        with tempfile.TemporaryDirectory() as folder:
            try:
                passed = await probe(Path(folder).resolve(),name)
            except Exception as exc:
                print(name,type(exc).__name__,str(exc))
                passed = False
            print(name, "PASS" if passed else "FAIL",flush=True)
            ok &= passed
    return int(not ok)


if __name__ == "__main__":
    sys.exit(asyncio.run(main()))
