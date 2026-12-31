"""Use python -I dev/translation/smoke.py hu-en or en-hu."""
import importlib.util
from pathlib import Path
from statistics import median
import sys
import time
import psutil

start = time.perf_counter()
spec = importlib.util.spec_from_file_location("translation", Path(__file__).with_name("translate.py"))
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)
pair = sys.argv[1]
translator = module.Translator(pair)
samples = {
    "hu-en": ["Kérlek, ellenőrizd a fájlt és magyarázd el a hibát.",
              "A tesztek sikeresen lefutottak.", "A program nem találja a fájlt."],
    "en-hu": ["Please check the file and explain the error.",
              "All tests passed.", "The program cannot find the file."],
}
times = []
for sentence in samples[pair]:
    t = time.perf_counter()
    result = translator.preview(sentence)
    if not times:
        cold = time.perf_counter() - start
    times.append(time.perf_counter() - t)
    print(result, flush=True)
    assert result and result != sentence
    if sentence == "All tests passed.":
        assert "sikeresen" in result
for literal in ['```cpp\nreturn 42;\n```', '`main.cpp`', '{"id":77}', 'https://example.com',
                '## Header', 'Version 3.14', 'a' * 8193]:
    assert translator.preview(literal) == literal
print(pair, "cold ms", round(cold*1000), "median ms", round(median(times)*1000),
      "peak MiB", round(psutil.Process().memory_info().peak_wset / 2**20))
