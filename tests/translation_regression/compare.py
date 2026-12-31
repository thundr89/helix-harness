"""Development-only differential test. The native process has no Python dependency."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "dev" / "translation"))
import translate

SAMPLES = {
    "hu-en": ("A tesztek sikeresen lefutottak.", "Kérlek, javítsd ki a hibát.", "A fájl 42 sort tartalmaz."),
    "en-hu": ("Please fix the error.", "All tests passed.", "The file contains 42 lines."),
}


def fixtures(first, second, numbered):
    yield first, False
    yield first, False  # identical warm request
    yield second, False
    yield numbered, False
    yield f"  {first}  \r\n\r\n~~~cpp\r\n{second}\r\n~~~\r\n{first}\r\n", False
    yield first + "\n" + " " * (8191 - len(first.encode())), False
    yield first + "\n" + " " * (8192 - len(first.encode())), True
    for literal in (
        "", "   \r\n\t", "```python\n" + first + "\n```\n", "    " + first,
        "\t" + second, "Use `git status`", r"C:\Users\Árvíz\main.cpp",
        "https://example.org/a?q=42", '{"file":"árvíz","count":42}',
        first + '\n{"id":123}', "version_42", "camelCase", "3.14", "- " + second,
    ):
        yield literal, True


def main():
    exe = Path(sys.argv[1]).resolve(strict=True)
    models = (translate.ROOT / "translation").resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="helix-lang-") as tmp:
        folder = Path(tmp)
        cases = {}
        for pair, samples in SAMPLES.items():
            for i, (text, literal) in enumerate(fixtures(*samples)):
                name = f"{pair}-{i}"
                cases[name] = pair, text, literal
                (folder / f"{name}.in").write_bytes(text.encode())
        subprocess.run([exe], cwd=folder, check=True, timeout=90,
                       env=dict(os.environ, HELIX_TRANSLATION_DIR=str(models)))
        failures = []
        for pair, samples in SAMPLES.items():
            ref = translate.Translator(pair)
            for name, (direction, text, literal) in cases.items():
                if direction != pair:
                    continue
                actual = (folder / f"{name}.out").read_bytes()
                expected = ref.preview(text).encode()
                if actual != expected or (literal and actual != text.encode()):
                    failures.append(f"{name} expected {expected[:120]!r}, got {actual[:120]!r}")
                if text.startswith(samples[0]) and not literal and actual == text.encode():
                    failures.append(f"{name} missed translation")
                if text == samples[2] and b"42" not in actual:
                    failures.append(f"{name} lost number")
            del ref
        if failures:
            raise SystemExit("\n".join(failures))
        print(f"PASS {len(cases)} fixtures, cancellation, release, missing models and reload")


if __name__ == "__main__":
    main()
