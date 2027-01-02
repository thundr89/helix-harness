"""Measure paired Strata requests with and without concurrent CPU ranking."""
import asyncio
import json
import os
import psutil
import statistics
import sys
import time
from bench import ROOT, cases
from client import Ranker

OUT = ROOT / "build/cpu-ranker"


async def run(path):
    worker = Ranker("multi", 2)
    rows = []
    data = list(cases())
    with (OUT / "strata.log").open("wb") as err:
        proc = await asyncio.create_subprocess_exec(
            str(ROOT / "build/Release/strata_protocol_test.exe"), path, "--cpu-bench",
            stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE, stderr=err)
        try:
            async def message(label, i):
                line = await asyncio.wait_for(proc.stdout.readline(), 200 if i == 0 else 30)
                parts = line.decode().split()
                if parts[:2] != [label, str(i)]:
                    raise RuntimeError(f"Expected {label} {i}, see strata.log")
                return parts[2:]

            async def rank(j):
                _, _, question, snippets, _ = data[j % len(data)]
                start = time.perf_counter()
                _, status = await worker.rank(question, snippets)
                if status != "ranked":
                    raise RuntimeError(status)
                return round((time.perf_counter() - start) * 1000, 1)

            for i, mode in enumerate(["warmup"] + ["solo", "both", "both", "solo"] * 3):
                await message("CPU_READY", i)
                if not i:
                    available = round(psutil.virtual_memory().available / 2**30, 2)
                    print("Available GiB after Strata load:", available, flush=True)
                    if available < 6:
                        proc.stdin.close()
                        await asyncio.wait_for(proc.wait(), 35)
                        raise RuntimeError("low_memory")
                    await rank(0)
                scores = []
                reading = asyncio.create_task(message("CPU_RESULT", i))
                proc.stdin.write(b"go\n")
                await proc.stdin.drain()
                while mode == "both" and not reading.done():
                    scores.append(await rank(3 * i + len(scores)))
                tokens, ttft, tps = await reading
                row = dict(mode=mode, tokens=int(tokens), ttft_ms=float(ttft), tps=float(tps), cpu_ms=scores)
                print(row, flush=True)
                rows.append(row)
            if await asyncio.wait_for(proc.wait(), 40):
                raise RuntimeError("Strata failed")
        finally:
            await worker.close()
            if proc.returncode is None:
                proc.kill()
                await proc.wait()
    summary = {mode: {key: statistics.median(r[key] for r in rows if r["mode"] == mode)
                      for key in ("ttft_ms", "tps")} for mode in ("solo", "both")}
    print(summary)
    (OUT / "coexist.json").write_text(json.dumps(dict(summary=summary, rows=rows, available_GiB=available, tier_MiB=os.getenv("STRATA_Q4S_PCIE_TIER_MIB")), indent=2))


if __name__ == "__main__":
    asyncio.run(run(sys.argv[1]))
