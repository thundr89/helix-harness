"""Pinned public model data. Downloads only on explicit invocation."""
from hashlib import sha256
from pathlib import Path
import tempfile
from urllib.request import urlopen

ROOT = Path(__file__).resolve().parents[2] / "build" / "cpu-ranker"
MODELS = {
    "en": ("ms-marco-MiniLM-L6-v2", "233902d25c440f23af6f7d6e94d2946bac0bee0a",
           "d241a60d5e8f04cc1b2b3e9ef7a4921b27bf526d9f6050ab90f9267a1f9e5c66",
           "c80a8b34256ea453093d612e3ac48d3d965a0c0a48c7906709af8b8e28461bf9"),
    "multi": ("mmarco-mMiniLMv2-L12-H384-v1", "1427fd652930e4ba29e8149678df786c240d8825",
              "62c24cdc13d4c9952d63718d6c9fa4c287974249e16b7ade6d5a85e7bbb75626",
              "6c2513767fb63d008a4377bef7a7a3555433d9436342bb53e35a3a72ffc52d4b"),
}


def files(key, fetch=False):
    repo, revision, tokenizer, weights = MODELS[key]
    folder = ROOT / key
    result = []
    entries = [("tokenizer.json", tokenizer), ("onnx/model_quint8_avx2.onnx", weights)]
    if key == "multi" and fetch:
        entries.append(("sentencepiece.bpe.model", "cfc8146abe2a0488e9e2a0c56de7952f7c11ab059eca145a0a727afce0db2865"))
    for name, digest in entries:
        path = folder / Path(name).name
        if not path.exists() and fetch:
            folder.mkdir(parents=True, exist_ok=True)
            url = f"https://huggingface.co/cross-encoder/{repo}/resolve/{revision}/{name}"
            with tempfile.TemporaryDirectory(dir=folder) as temp:
                tmp = Path(temp) / path.name
                with urlopen(url, timeout=60) as response, tmp.open("wb") as out:
                    while block := response.read(1024 * 1024):
                        out.write(block)
                        if out.tell() > 128 * 1024 * 1024:
                            raise ValueError("oversized model")
                if sha256(tmp.read_bytes()).hexdigest() != digest:
                    raise ValueError(f"download checksum mismatch: {path.name}")
                tmp.replace(path)
        with path.open("rb") as stream:
            checksum = sha256()
            while block := stream.read(1024 * 1024):
                checksum.update(block)
        if checksum.hexdigest() != digest:
            raise ValueError(f"checksum mismatch: {path.name}")
        result.append(path)
    return result


if __name__ == "__main__":
    for key in MODELS:
        print(key, files(key, fetch=True), flush=True)
