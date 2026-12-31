// Hardware integration test. Pass the Qwen4 pack and optionally another pack to test switching.
#include "helix/basalt_local_backend.hpp"
#include <cuda_runtime.h>
#include <cstdio>

int main(int argc, char** argv) {
    using namespace helix;
    if (argc < 2) return 2;
    BasaltLocalBackend backend;
    for (int i = 1; i < argc; ++i) {
        ModelConfig cfg;
        cfg.model_path = argv[i];
        cfg.spec = i == 3 ? 0 : 7;
        cfg.kv_pool_full = i != 4;
        size_t before = 0, after = 0, total = 0;
        if (cudaMemGetInfo(&before, &total) != cudaSuccess) return 2;
        auto loaded = backend.load_model(cfg);
        if (!loaded.ok) {
            std::fprintf(stderr, "Load failed: %s\n", loaded.error.c_str());
            return 1;
        }
        auto info = backend.get_telemetry();
        if (!info || (i == 1 && info->arch != "qwen4exp")) return 1;
        if (info->arch == "qwen4exp") {
            BasaltLocalBackend concurrent;
            auto blocked = concurrent.load_model(cfg);
            if (blocked.ok || blocked.error.find("Unload the other backend") == std::string::npos) return 1;
        }
        SamplingParams sampling;
        sampling.enable_thinking = false;
        sampling.temperature = 0;
        sampling.max_tokens = 48;
        for (int pass = 0; pass < 3; ++pass) {
            const RequestId id = 100 * i + pass;
            if (pass == 0) backend.cancel(id);
            if (pass == 2) backend.reset_session();
            int cancelled = 0, finished = 0, visible = 0;
            std::string answer;
            auto status = backend.generate_stream(id, {{Role::User, pass == 2 ?
                "Reply with only the number 5743." : "Count from one to fifty."}}, {}, sampling,
                [&](const StreamEvent& e) {
                    if (e.kind == StreamEventKind::Cancelled) ++cancelled;
                    if (e.kind == StreamEventKind::Finished) ++finished;
                    if (e.kind == StreamEventKind::ContentDelta) {
                        ++visible;
                        answer += e.text;
                        if (pass == 1 && visible == 2) backend.cancel(id);
                    }
                    return true;
                });
            std::fprintf(stderr, "pass %d cancel=%d finish=%d text=%s error=%s\n",
                         pass, cancelled, finished, answer.c_str(), status.error.c_str());
            if (!status.ok || cancelled != (pass < 2) || finished != (pass == 2) ||
                (!pass && visible) || (pass == 2 && answer.find("5743") == std::string::npos)) return 1;
        }
        if (info->arch == "qwen4exp") {
            sampling.grammar_json_schema = R"({"type":"object","properties":{"answer":{"type":"integer"}},"required":["answer"],"additionalProperties":false})";
            std::string json;
            auto status = backend.generate_stream(i * 100 + 4, {{Role::User,
                "Return a JSON object with the integer 5743 in field answer."}}, {}, sampling,
                [&](const StreamEvent& e) {
                    if (e.kind == StreamEventKind::ContentDelta) json += e.text;
                    return true;
                });
            std::fprintf(stderr, "grammar result=%s error=%s\n", json.c_str(), status.error.c_str());
            if (!status.ok || json.find("answer") == std::string::npos || json.find("5743") == std::string::npos) return 1;
        }
        backend.unload_model();
        if (backend.is_loaded() || cudaMemGetInfo(&after, &total) != cudaSuccess) return 1;
        std::fprintf(stderr, "Free GPU MiB before=%zu after=%zu\n", before >> 20, after >> 20);
        if (before > after + (1024ull << 20)) return 1;
    }
    return 0;
}
