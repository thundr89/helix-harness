// One AppContainer request per process. No workspace paths or user arguments.
#include <windows.h>
#include <bcrypt.h>
#include <onnxruntime_cxx_api.h>
#include <sentencepiece_processor.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <vector>

namespace {
using namespace std;
struct View {
    const char* data;
    View(const char* arg, size_t size) :
        data(static_cast<const char*>(MapViewOfFile(reinterpret_cast<HANDLE>(stoull(arg)),
                                                   FILE_MAP_READ, 0, 0, size))) {
        if (!data) throw runtime_error("mapping");
    }
    ~View() { UnmapViewOfFile(data); }
    void verify(ULONG size, string_view digest) const {
        unsigned char hash[32];
        if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0,
                       reinterpret_cast<PUCHAR>(const_cast<char*>(data)), size, hash, 32) < 0)
            throw runtime_error("hash");
        string hex;
        for (auto byte : hash) {
            hex += "0123456789abcdef"[byte >> 4];
            hex += "0123456789abcdef"[byte & 15];
        }
        if (hex != digest) throw runtime_error("model");
    }
};
using Tokens = vector<int64_t>;
Tokens encode(const sentencepiece::SentencePieceProcessor& codec, const string& text) {
    vector<int> ids;
    if (!codec.Encode(text, &ids).ok()) throw runtime_error("encode");
    Tokens result;
    // XLM-R reserves 0,1,2,3 for BOS, padding, EOS, unknown.
    for (int id : ids) result.push_back(id == codec.unk_id() ? 3 : id + 1);
    return result;
}
}

int main(int argc, char** argv) {
    if (argc != 5) return 2;
    try {
        const auto size = stoull(argv[1]);
        if (!size || size > 262144) return 2;
        View request(argv[2], size), tokenizer(argv[3], 5069051), weights(argv[4], 118620016);
        auto input = nlohmann::json::parse(request.data, request.data + size);
        const auto& snippets = input.at("hits");
        if (!snippets.is_array() || snippets.empty() || snippets.size() > 20) return 2;
        tokenizer.verify(5069051, "cfc8146abe2a0488e9e2a0c56de7952f7c11ab059eca145a0a727afce0db2865");
        weights.verify(118620016, "6c2513767fb63d008a4377bef7a7a3555433d9436342bb53e35a3a72ffc52d4b");
        sentencepiece::SentencePieceProcessor codec;
        if (!codec.LoadFromSerializedProto(string(tokenizer.data, 5069051)).ok()) return 3;
        const auto query = encode(codec, input.at("question").get<string>());
        Ort::Env env(ORT_LOGGING_LEVEL_FATAL, "helix_rank");
        Ort::SessionOptions options;
        options.SetIntraOpNumThreads(2);
        options.SetInterOpNumThreads(1);
        options.AddConfigEntry("session.intra_op.allow_spinning", "0");
        Ort::Session session(env, weights.data, 118620016, options);
        auto memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        const char* names[] = {"input_ids", "attention_mask"};
        Ort::AllocatorWithDefaultOptions allocator;
        auto outputName = session.GetOutputNameAllocated(0, allocator);
        const char* outputs[] = {outputName.get()};
        vector<float> scores;
        for (size_t start = 0; start < snippets.size(); start += 4) {
            vector<Tokens> batch;
            size_t width = 0;
            for (size_t i = start; i < min(start + 4, snippets.size()); ++i) {
                auto doc = encode(codec, snippets[i].get<string>());
                auto q = query.size(), d = doc.size();
                while (q + d > 252) (q > d ? q : d)--;
                Tokens row{0};
                row.insert(row.end(), query.begin(), query.begin() + q);
                row.insert(row.end(), {2, 2});
                row.insert(row.end(), doc.begin(), doc.begin() + d);
                row.push_back(2);
                width = max(width, row.size());
                batch.push_back(move(row));
            }
            Tokens ids(batch.size() * width, 1), mask(ids.size(), 0);
            for (size_t i = 0; i < batch.size(); ++i) {
                copy(batch[i].begin(), batch[i].end(), ids.begin() + i * width);
                fill_n(mask.begin() + i * width, batch[i].size(), 1);
            }
            int64_t dims[] = {int64_t(batch.size()), int64_t(width)};
            Ort::Value values[] = {
                Ort::Value::CreateTensor<int64_t>(memory, ids.data(), ids.size(), dims, 2),
                Ort::Value::CreateTensor<int64_t>(memory, mask.data(), mask.size(), dims, 2)};
            auto result = session.Run(Ort::RunOptions{nullptr}, names, values, 2, outputs, 1);
            if (result[0].GetTensorTypeAndShapeInfo().GetElementCount() != batch.size()) return 4;
            auto logits = result[0].GetTensorData<float>();
            for (size_t i = 0; i < batch.size(); ++i) {
                if (!isfinite(logits[i])) return 4;
                scores.push_back(logits[i]);
            }
        }
        cout << nlohmann::json(scores).dump() << endl;
        return 0;
    } catch (...) { return 5; }
}
