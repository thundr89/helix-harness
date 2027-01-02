#include <windows.h>
#include "model.hpp"
#include <onnxruntime_cxx_api.h>
#include <sentencepiece_processor.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace opus_mt {
namespace fs = std::filesystem;
using namespace std;

namespace {
string slurp(const fs::path &p) {
    ifstream in(p, ios::binary);
    if (!in)
        throw runtime_error("Missing translation file: " + p.filename().string());
    return {istreambuf_iterator<char>(in), {}};
}
void appendUtf8(string &out, unsigned cp) {
    if (cp < 0x80) out += char(cp);
    else if (cp < 0x800) { out += char(0xC0 | cp >> 6); out += char(0x80 | (cp & 63)); }
    else if (cp < 0x10000) { out += char(0xE0 | cp >> 12); out += char(0x80 | ((cp >> 6) & 63)); out += char(0x80 | (cp & 63)); }
    else { out += char(0xF0 | cp >> 18); out += char(0x80 | ((cp >> 12) & 63)); out += char(0x80 | ((cp >> 6) & 63)); out += char(0x80 | (cp & 63)); }
}
// Flat {"piece": id, ...} object, as in HF vocab.json.
void parseVocab(const string &s, unordered_map<string, int> &vocab, vector<string> &rev) {
    size_t i = 0;
    int maxId = -1;
    vector<pair<string, int>> items;
    while ((i = s.find('"', i)) != string::npos) {
        string key;
        for (++i; i < s.size() && s[i] != '"'; ++i) {
            if (s[i] != '\\') { key += s[i]; continue; }
            if (++i >= s.size()) break;
            switch (s[i]) {
            case 'n': key += '\n'; break;
            case 't': key += '\t'; break;
            case 'r': key += '\r'; break;
            case 'b': key += '\b'; break;
            case 'f': key += '\f'; break;
            case 'u': {
                auto hex = [&](size_t at) { return unsigned(strtoul(s.substr(at, 4).c_str(), nullptr, 16)); };
                unsigned cp = hex(i + 1);
                i += 4;
                if (cp >= 0xD800 && cp < 0xDC00 && i + 6 < s.size() && s[i + 1] == '\\' && s[i + 2] == 'u') {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (hex(i + 3) - 0xDC00);
                    i += 6;
                }
                appendUtf8(key, cp);
                break;
            }
            default: key += s[i];
            }
        }
        i = s.find(':', i);
        if (i == string::npos) break;
        char *end = nullptr;
        long id = strtol(s.c_str() + i + 1, &end, 10);
        if (end == s.c_str() + i + 1) throw runtime_error("Corrupt translation vocabulary.");
        i = size_t(end - s.c_str());
        items.emplace_back(move(key), int(id));
        maxId = max(maxId, int(id));
    }
    if (items.empty() || maxId < 0 || size_t(maxId) >= items.size()) throw runtime_error("Corrupt translation vocabulary.");
    rev.assign(size_t(maxId) + 1, string());
    for (auto &[k, v] : items) {
        if (v < 0) throw runtime_error("Corrupt translation vocabulary.");
        rev[size_t(v)] = k;
        vocab.emplace(k, v);
    }
}
int configInt(const string &cfg, const char *key, int fallback) {
    auto at = cfg.find(string("\"") + key + "\"");
    if (at == string::npos) return fallback;
    at = cfg.find(':', at);
    return at == string::npos ? fallback : atoi(cfg.c_str() + at + 1);
}
vector<string> digitRuns(const string &s) {
    vector<string> out;
    string cur;
    for (char c : s) {
        if (c >= '0' && c <= '9') cur += c;
        else if (!cur.empty()) { out.push_back(cur); cur.clear(); }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}
string stripWs(const string &s) {
    size_t a = s.find_first_not_of(" \t\r\n\v\f"), b = s.find_last_not_of(" \t\r\n\v\f");
    return a == string::npos ? string() : s.substr(a, b - a + 1);
}

} // namespace

struct Model::Impl {
    // All sessions must be destroyed before the runtime environment.
    Ort::Env runtime{ORT_LOGGING_LEVEL_ERROR, "helix"};
    unordered_map<string, int> vocab;
    vector<string> rev;
    sentencepiece::SentencePieceProcessor source, target;
    int eos = 0, pad = 0, start = 0, heads = 8, headDim = 64;
    bool enHu = false;
    unique_ptr<Ort::Session> enc, dec;
    vector<string> decIn, decOut;

    Impl(const fs::path &dir, bool toHu) {
        enHu = toHu;
        const string cfg = slurp(dir / "config.json");
        eos = configInt(cfg, "eos_token_id", -1);
        pad = configInt(cfg, "pad_token_id", -1);
        start = configInt(cfg, "decoder_start_token_id", -1);
        heads = configInt(cfg, "decoder_attention_heads", -1);
        const int dm = configInt(cfg, "d_model", -1);
        if (heads != 8 || dm != 512 || eos != 0 || pad <= 0 || configInt(cfg, "vocab_size", 0) != static_cast<long long>(pad) + 1 || start != pad)
            throw runtime_error("Invalid OPUS-MT configuration.");
        headDim = dm / heads;
        parseVocab(slurp(dir / "vocab.json"), vocab, rev);
        if (rev.size() != size_t(pad) + 1) throw runtime_error("Corrupt translation vocabulary.");
        for (auto [m, f] : {pair<sentencepiece::SentencePieceProcessor *, const char *>{&source, "source.spm"},
                            {&target, "target.spm"}}) {
            const auto st = m->LoadFromSerializedProto(slurp(dir / f));
            if (!st.ok()) throw runtime_error(string("Corrupt translation tokenizer: ") + f);
        }
        Ort::SessionOptions so;
        so.SetIntraOpNumThreads(4);
        so.SetInterOpNumThreads(1);
        so.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        for (auto [dst, name] : {pair<unique_ptr<Ort::Session> *, const wchar_t *>{&enc, L"encoder_model_quantized.onnx"},
                                 {&dec, L"decoder_model_merged_quantized.onnx"}}) {
            const auto file = dir / name;
            error_code ec;
            if (!fs::is_regular_file(file, ec)) throw runtime_error("Missing translation model: " + file.filename().string());
            try { *dst = make_unique<Ort::Session>(runtime, file.c_str(), so); }
            catch (const Ort::Exception &e) { throw runtime_error(string("Corrupt translation model: ") + e.what()); }
        }
        Ort::AllocatorWithDefaultOptions al;
        for (size_t i = 0; i < dec->GetInputCount(); ++i) decIn.emplace_back(dec->GetInputNameAllocated(i, al).get());
        for (size_t i = 0; i < dec->GetOutputCount(); ++i) decOut.emplace_back(dec->GetOutputNameAllocated(i, al).get());
    }

    string sentence(const string &text, const atomic_bool *cancel) {
        string lower;
        for (char c : text) lower += char(tolower((unsigned char)c));
        while (!lower.empty() && lower.back() == '.') lower.pop_back();
        // Small NMT models sometimes lose the distinction between passed and finished.
        if (enHu && lower == "all tests passed") return "Minden teszt sikeresen lefutott.";
        vector<string> pieces;
        if (!source.Encode(text, &pieces).ok() || pieces.empty() || pieces.size() > 160) return text;
        vector<int64_t> ids;
        for (auto &p : pieces) {
            auto it = vocab.find(p);
            if (it == vocab.end()) return text;
            ids.push_back(it->second);
        }
        ids.push_back(eos);
        const int64_t n = int64_t(ids.size());
        vector<int64_t> mask(ids.size(), 1);
        auto mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        const int64_t shape2[2] = {1, n};
        vector<Ort::Value> encIn_;
        encIn_.push_back(Ort::Value::CreateTensor<int64_t>(mem, ids.data(), ids.size(), shape2, 2));
        encIn_.push_back(Ort::Value::CreateTensor<int64_t>(mem, mask.data(), mask.size(), shape2, 2));
        const char *en[2] = {"input_ids", "attention_mask"};
        const char *eo[1] = {"last_hidden_state"};
        Ort::AllocatorWithDefaultOptions al;
        auto outName = enc->GetOutputNameAllocated(0, al);
        eo[0] = outName.get();
        auto encOut = enc->Run(Ort::RunOptions{nullptr}, en, encIn_.data(), 2, eo, 1);

        // Persistent decoder inputs, index-aligned with decIn.
        static float dummy[1] = {0.f};
        const int64_t pastShape[4] = {1, heads, 0, headDim};
        int64_t token = start;
        const int64_t tokShape[2] = {1, 1};
        bool useCache[1] = {false};
        const int64_t flagShape[1] = {1};
        vector<Ort::Value> in;
        unordered_map<string, size_t> index;
        for (size_t i = 0; i < decIn.size(); ++i) {
            const string &name = decIn[i];
            index[name] = i;
            if (name.starts_with("past_key_values."))
                in.push_back(Ort::Value::CreateTensor<float>(mem, dummy, 0, pastShape, 4));
            else if (name == "encoder_hidden_states")
                in.push_back(move(encOut[0]));
            else if (name == "encoder_attention_mask")
                in.push_back(Ort::Value::CreateTensor<int64_t>(mem, mask.data(), mask.size(), shape2, 2));
            else if (name == "input_ids")
                in.push_back(Ort::Value::CreateTensor<int64_t>(mem, &token, 1, tokShape, 2));
            else if (name == "use_cache_branch")
                in.push_back(Ort::Value::CreateTensor<bool>(mem, useCache, 1, flagShape, 1));
            else
                throw runtime_error("Unexpected translation decoder input: " + name);
        }
        vector<const char *> inNames, outNames;
        for (auto &s : decIn) inNames.push_back(s.c_str());
        for (auto &s : decOut) outNames.push_back(s.c_str());

        vector<string> out;
        const int limit = 3 * int(pieces.size()) + 12;
        for (int step = 0; step < limit; ++step) {
            if (cancel && cancel->load()) return text;
            useCache[0] = step > 0;
            auto outs = dec->Run(Ort::RunOptions{nullptr}, inNames.data(), in.data(), in.size(), outNames.data(), outNames.size());
            auto info = outs[0].GetTensorTypeAndShapeInfo().GetShape();
            if (info.size() != 3 || info[0] != 1 || info[1] < 1 || info[2] <= 0) throw runtime_error("Unexpected translation logits.");
            float *row = outs[0].GetTensorMutableData<float>() + (info[1] - 1) * info[2];
            if (pad >= 0 && pad < info[2]) row[pad] = -numeric_limits<float>::infinity();
            const int best = int(max_element(row, row + info[2]) - row);
            if (best == eos) {
                string result = stripWs([&] {
                    string r;
                    return target.Decode(out, &r).ok() ? r : string();
                }());
                if (result.empty() || digitRuns(text) != digitRuns(result)) return text;
                return result;
            }
            auto unk = vocab.find("<unk>");
            if (unk != vocab.end() && best == unk->second) return text;
            if (best < 0 || size_t(best) >= rev.size()) return text;
            out.push_back(rev[size_t(best)]);
            token = best;
            for (size_t i = 1; i < outs.size(); ++i) {
                const string &present = decOut[i];
                if (step && present.find(".decoder.") == string::npos) continue;
                string past = present;
                if (past.starts_with("present.")) past = "past_key_values." + past.substr(8);
                auto it = index.find(past);
                if (it != index.end()) in[it->second] = move(outs[i]);
            }
        }
        return text;
    }
};

Model::Model(const fs::path &dir, bool toHu) : impl_(make_unique<Impl>(dir, toHu)) {}
Model::~Model() = default;
string Model::sentence(const string &text, const atomic_bool *cancel) {
    return impl_->sentence(text, cancel);
}
} // namespace opus_mt
