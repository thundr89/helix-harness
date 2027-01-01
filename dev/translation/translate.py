"""Offline preview for short plain-text messages. Keep technical lines verbatim."""
import json
import os
from pathlib import Path
import re
import sys
import time

import numpy as np
import onnxruntime as rt
import sentencepiece as sp

ROOT = Path(__file__).resolve().parents[2]
if ROOT.name != "build":
    ROOT /= "build"
if os.getenv("LOCALAPPDATA"):
    shared = Path(os.environ["LOCALAPPDATA"]) / "HELIX" / "models"
    if all((shared / "translation" / pair).is_dir() for pair in ("hu-en", "en-hu")):
        ROOT = shared


class Translator:
    def __init__(self, pair):
        if pair not in ("hu-en", "en-hu"):
            raise ValueError(pair)
        folder = ROOT / "translation" / pair
        self.vocab = json.loads((folder / "vocab.json").read_text("utf8"))
        self.rev = {v: k for k, v in self.vocab.items()}
        self.source = sp.SentencePieceProcessor(model_file=str(folder / "source.spm"))
        self.target = sp.SentencePieceProcessor(model_file=str(folder / "target.spm"))
        self.cfg = json.loads((folder / "config.json").read_text("utf8"))
        opts = rt.SessionOptions()
        opts.intra_op_num_threads = 4
        opts.inter_op_num_threads = 1

        def session(name):
            return rt.InferenceSession(str(folder / (name + "_quantized.onnx")), opts,
                                       providers=["CPUExecutionProvider"])
        self.enc = session("encoder_model")
        self.dec = session("decoder_model_merged")

    def sentence(self, text):
        # Small NMT models sometimes lose the distinction between passed and finished.
        if self.cfg["_name_or_path"].endswith("en-hu") and text.casefold().rstrip(".") == "all tests passed":
            return "Minden teszt sikeresen lefutott."
        pieces = self.source.encode(text, out_type=str)
        if not pieces or len(pieces) > 160 or any(p not in self.vocab for p in pieces):
            return text
        eos = self.cfg["eos_token_id"]
        ids = np.array([[self.vocab[p] for p in pieces] + [eos]], np.int64)
        mask = np.ones_like(ids)
        states = self.enc.run(None, {"input_ids": ids, "attention_mask": mask})[0]
        feeds = {i.name: np.zeros((1, 8, 0, 64), np.float32)
                 for i in self.dec.get_inputs() if i.name.startswith("past_key_values.")}
        feeds.update(encoder_hidden_states=states, encoder_attention_mask=mask)
        token = self.cfg["decoder_start_token_id"]
        output = []
        for step in range(3 * len(pieces) + 12):
            feeds.update(input_ids=np.array([[token]], np.int64), use_cache_branch=np.array([step > 0]))
            scores, *cache = self.dec.run(None, feeds)
            scores[0, -1, self.cfg["pad_token_id"]] = -np.inf
            token = int(scores[0, -1].argmax())
            if token == eos:
                result = self.target.decode(output).strip()
                if not result or re.findall(r"\d+", text) != re.findall(r"\d+", result):
                    return text
                return result
            if token == self.vocab["<unk>"]:
                return text
            output.append(self.rev[token])
            for key, value in zip(self.dec.get_outputs()[1:], cache):
                if not step or ".decoder." in key.name:
                    feeds[key.name.replace("present.", "past_key_values.")] = value
        return text

    def preview(self, text):
        if len(text.encode()) > 8192 or any(c in text for c in "{}"):
            return text
        start = time.monotonic()
        result = []
        fence = None
        for line in text.splitlines(keepends=True):
            clean = line.strip()
            if fence:
                if clean.startswith(fence) and not clean.strip(fence[0]):
                    fence = None
            elif clean.startswith(("```", "~~~")):
                fence = clean[:3]
            elif (clean and not line.startswith(("    ", "\t")) and
                  re.fullmatch(r"[\w .,?!'–—-]+", clean) and
                  not re.search(r"_|\w\.\w|^-|[a-z][A-Z]", clean) and time.monotonic()-start < 8):
                line = line.replace(clean, self.sentence(clean), 1)
            result.append(line)
        return "".join(result)


if __name__ == "__main__":
    raw = sys.stdin.buffer.read(8193)
    if len(raw) > 8192:
        sys.exit(2)
    sys.stdout.buffer.write(Translator(sys.argv[1]).preview(raw.decode()).encode())
