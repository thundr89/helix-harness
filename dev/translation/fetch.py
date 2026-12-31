"""Install the two pinned INT8 model conversions for local inference."""
import hashlib
import json
from pathlib import Path
import urllib.request

ROOT = Path(__file__).resolve().parents[2] / "build" / "translation"
for pair, rev in {"hu-en": "c9e8a7617fb4cb4fca3785c5bb22cfe457cde00b",
                  "en-hu": "1b7df958c1bd8f094eff1ce76d536468923ed7e3"}.items():
    repo = "Xenova/opus-mt-" + pair
    with urllib.request.urlopen(f"https://huggingface.co/api/models/{repo}/revision/{rev}?blobs=true",timeout=30) as f:
        info = json.load(f)
    if info["sha"] != rev:
        raise ValueError("Unexpected revision")
    for item in info["siblings"]:
        name = item["rfilename"]
        if name not in ("source.spm","target.spm","config.json","vocab.json",
                        "onnx/encoder_model_quantized.onnx","onnx/decoder_model_merged_quantized.onnx"):
            continue
        path = ROOT / pair / Path(name).name
        path.parent.mkdir(parents=True,exist_ok=True)
        def verify(p):
            if not p.is_file() or p.stat().st_size != item["size"]:
                return False
            if "lfs" in item:
                return hashlib.sha256(p.read_bytes()).hexdigest() == item["lfs"]["sha256"]
            return hashlib.sha1(f"blob {item['size']}\0".encode()+p.read_bytes()).hexdigest()==item["blobId"]
        if verify(path):
            continue
        tmp=path.with_suffix(".part")
        print(pair,name,flush=True)
        with urllib.request.urlopen(f"https://huggingface.co/{repo}/resolve/{rev}/{name}",timeout=90) as f:
            with tmp.open("wb") as target:
                while chunk:=f.read(262144):
                    target.write(chunk)
        if not verify(tmp):
            raise ValueError("Model file verification failed")
        tmp.replace(path)
