"""One warm subprocess per client. Workers cannot supply filenames or tool calls."""
import asyncio
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import sys
import psutil
from worker import LIMIT, frame, validate


class Ranker:
    def __init__(self, model="multi", threads=2):
        self.model, self.threads = model, threads
        self.proc = None
        self.seq = self.failures = 0
        self.busy = False

    async def close(self):
        proc, self.proc = self.proc, None
        if proc is not None:
            proc.stdin.close()
            if proc.returncode is None:
                try:
                    proc.kill()
                except ProcessLookupError:
                    pass
            await proc.wait()
            try:
                await proc.stdin.wait_closed()
            except (BrokenPipeError, ConnectionResetError):
                pass

    async def _exchange(self, request, count):
        if self.proc is None:
            exe = Path(__file__).with_name("worker.py").resolve()
            self.proc = await asyncio.create_subprocess_exec(
                sys.executable, "-I", "-B", str(exe), self.model, str(self.threads),
                stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                cwd=exe.parent, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0) |
                getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0),
                env={k: v for k, v in os.environ.items() if k.upper() in
                     {"SYSTEMROOT", "WINDIR", "TEMP", "TMP", "LANG", "LOCALAPPDATA"}})
        proc = self.proc
        proc.stdin.write(request)
        await proc.stdin.drain()
        size, = struct.unpack("<I", await proc.stdout.readexactly(4))
        if not 0 < size <= LIMIT:
            raise ValueError("Bad response size")
        result = json.loads(await proc.stdout.readexactly(size))
        if not isinstance(result, dict) or result.get("v") != 1 or result.get("id") != self.seq:
            raise ValueError("Unexpected response")
        scores = result.get("scores")
        if not isinstance(scores, list) or len(scores) != count or not all(
                type(x) in (float, int) and math.isfinite(x) for x in scores):
            raise ValueError("Bad scores")
        return scores

    async def rank(self, question, snippets):
        validate(question, snippets)
        default = list(range(len(snippets)))
        if self.busy or self.failures >= 2:
            return default, "busy" if self.busy else "disabled"
        self.busy = True
        try:
            if psutil.virtual_memory().available < (4 if self.proc else 6) * 1024**3:
                await self.close()
                return default, "low_memory"
            self.seq += 1
            request = frame({"v": 1, "id": self.seq, "task": "rank",
                             "question": question, "snippets": snippets})
            try:
                scores = await asyncio.wait_for(self._exchange(request, len(default)), 2 if self.proc else 10)
            except asyncio.CancelledError:
                await self.close()
                raise
            except (OSError, EOFError, ValueError, OverflowError, TimeoutError, asyncio.TimeoutError):
                self.failures += 1
                await self.close()
                return default, "fallback"
            return sorted(default, key=lambda i: -scores[i]), "ranked"
        finally:
            self.busy = False
