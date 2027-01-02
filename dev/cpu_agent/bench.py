"""Repeatable function-location benchmark. Does not read arbitrary workspace files."""
import asyncio
import json
import math
from pathlib import Path
import random
import re
import statistics
import time
import psutil
from client import Ranker

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
DATA = (HERE / "cases.tsv").read_text(encoding="utf-8").splitlines()


def words(s):
    return set(re.findall(r"\w+", re.sub(r"(?<=[a-z])(?=[A-Z])", " ", s).lower().replace("_", " "))) - {
        "a", "to", "of", "on", "in", "the", "is", "and", "from", "az", "és", "egy"}


def cases():
    corpus = []
    for case in DATA:
        file, symbol, en, hu = case.split("\t")
        path = ROOT / "src/core" / (file + ".cpp")
        lines = path.read_text(encoding="utf-8").splitlines()
        index = next(i for i, line in enumerate(lines) if symbol in line and not line.startswith((" ", "//")))
        end = next((i + 1 for i in range(index, len(lines)) if lines[i] == "}"), len(lines))
        text = f"src/core/{file}.cpp:{index+1}\n" + "\n".join(lines[index:min(index+10, end)])
        corpus.append((text, en, hu))
    for target, (_, en, hu) in enumerate(corpus):
        rng = random.Random(971 + target)
        ids = rng.sample([i for i in range(len(corpus)) if i != target], 19)
        ids.insert(rng.randrange(20), target)
        docs = [corpus[i][0] for i in ids]
        for lang, query in (("en", en), ("hu", hu)):
            yield "dev" if target < 10 else "test", lang, query, docs, ids.index(target)


async def measure(model, threads):
    worker = Ranker(model, threads) if model in ("en", "multi") else None
    outcome = {}
    timings = []
    peak = 0
    try:
        for split, lang, query, docs, gold in cases():
            t = time.perf_counter()
            order = list(range(len(docs)))
            if worker:
                order, status = await worker.rank(query, docs)
                if status != "ranked":
                    raise RuntimeError(status)
            elif model == "lexical":
                terms = words(query)
                order.sort(key=lambda i: -len(words(docs[i]) & terms))
            timings.append((time.perf_counter() - t) * 1000)
            if worker:
                m = psutil.Process(worker.proc.pid).memory_info()
                peak = max(peak, getattr(m, "peak_wset", m.rss))
            totals = outcome.setdefault(split + "_" + lang, [0, 0, 0])
            totals[0] += int(order[0] == gold)
            totals[1] += int(gold in order[:5])
            totals[2] += 1
    finally:
        if worker:
            await worker.close()
    return dict(model=model, threads=threads, hits=outcome, cold_ms=round(timings[0], 1),
                median_ms=round(statistics.median(timings[1:]), 1),
                p95_ms=round(sorted(timings[1:])[math.ceil(.95 * (len(timings) - 1)) - 1], 1), peak_MiB=round(peak/2**20, 1))


async def main():
    rows = []
    for model, threads in [("input", 0), ("lexical", 0), ("en", 2), ("en", 4), ("multi", 2), ("multi", 4)]:
        row = await measure(model, threads)
        print(row, flush=True)
        rows.append(row)
    (ROOT / "build/cpu-ranker/bench.json").write_text(json.dumps(rows, indent=2), encoding="utf-8")


if __name__ == "__main__":
    asyncio.run(main())
