"""CPU-only, file-blind ranking worker. Wire format: uint32 LE + UTF-8 JSON."""
import json
import math
import os
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from models import files

LIMIT = 256 * 1024


def validate(question, snippets):
    if not isinstance(question, str) or not question.strip() or len(question) > 1024:
        raise ValueError("Expected 1-1024 characters of question")
    if not isinstance(snippets, list) or not 1 <= len(snippets) <= 20 or not all(
        isinstance(s, str) and 0 < len(s) <= 4096 and "\0" not in s for s in snippets
    ):
        raise ValueError("Expected 1-20 snippets up to 4096 characters each")


def frame(obj):
    data = json.dumps(obj, ensure_ascii=False, allow_nan=False).encode("utf-8")
    if len(data) > LIMIT:
        raise ValueError("Frame too large")
    return struct.pack("<I", len(data)) + data


def receive(stream):
    header = stream.read(4)
    if not header:
        return None
    size, = struct.unpack("<I", header)
    if not 0 < size <= LIMIT:
        raise ValueError("Invalid frame")
    data = stream.read(size)
    if len(data) != size:
        raise EOFError
    return json.loads(data.decode("utf-8"))


class Model:
    def __init__(self, key, threads):
        if threads not in (2, 4):
            raise ValueError("Invalid CPU thread count")
        os.environ["TOKENIZERS_PARALLELISM"] = "false"
        os.environ["OMP_NUM_THREADS"] = "1"
        import onnxruntime as ort
        from tokenizers import Tokenizer
        tokenizer, weights = files(key)
        self.tokenizer = Tokenizer.from_file(str(tokenizer))
        pad = "[PAD]" if key == "en" else "<pad>"
        self.tokenizer.enable_padding(pad_id=self.tokenizer.token_to_id(pad), pad_token=pad)
        self.tokenizer.enable_truncation(max_length=256)
        opts = ort.SessionOptions()
        opts.intra_op_num_threads = threads
        opts.inter_op_num_threads = 1
        opts.add_session_config_entry("session.intra_op.allow_spinning", "0")
        self.session = ort.InferenceSession(str(weights), opts, providers=["CPUExecutionProvider"])
        self.fields = [item.name for item in self.session.get_inputs()]

    def score(self, question, snippets):
        import numpy as np
        validate(question, snippets)
        values = []
        for start in range(0, len(snippets), 4):
            batch = self.tokenizer.encode_batch([(question, text) for text in snippets[start:start+4]])
            inputs = {field: np.array([getattr(e, {"input_ids": "ids", "token_type_ids": "type_ids",
                      "attention_mask": "attention_mask"}[field]) for e in batch], dtype=np.int64)
                      for field in self.fields}
            values.extend(self.session.run(None, inputs)[0].reshape(-1).tolist())
        if len(values) != len(snippets) or not all(map(math.isfinite, values)):
            raise ValueError("Unexpected logits")
        return values


def main():
    key, threads = sys.argv[1:]
    model = Model(key, int(threads))
    while (req := receive(sys.stdin.buffer)) is not None:
        if req.get("v") != 1 or req.get("task") != "rank" or type(req.get("id")) is not int:
            raise ValueError("Unknown request")
        scores = model.score(req["question"], req["snippets"])
        sys.stdout.buffer.write(frame({"v": 1, "id": req["id"], "scores": scores}))
        sys.stdout.buffer.flush()


if __name__ == "__main__":
    main()
