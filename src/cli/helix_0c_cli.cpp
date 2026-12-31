#include "helix/basalt_local_backend.hpp"
#include "helix/tool_schema.hpp"

#include <cstdio>
#include <string>
#include <vector>

namespace {

bool run_schema_unit_tests(const helix::SchemaValidator& validator) {
    std::printf("=== [0C UNIT] SchemaValidator negative & positive tests ===\n");
    int passed = 0, failed = 0;

    auto expect = [&](const char* label, const helix::ParsedToolCall& call, bool want_ok) {
        const auto res = validator.validate(call);
        if (res.ok == want_ok) {
            ++passed;
        } else {
            ++failed;
            std::printf("  FAIL [%s]: expected ok=%d got ok=%d (err=%s)\n",
                        label, want_ok ? 1 : 0, res.ok ? 1 : 0, res.error.c_str());
        }
    };

    // Valid calls for the local tools
    expect("read_lines valid", {"c1", "read_lines", R"({"path":"src/main.cpp","start":1,"end":50,"mode":"lines"})"}, true);
    expect("edit_block valid", {"c2", "edit_block", R"({"path":"src/a.cpp","target":"int x=1;","replacement":"int x=2;"})"}, true);
    expect("search_code valid", {"c3", "search_code", R"({"query":"ModelSession","path":"include","max_results":10})"}, true);
    expect("list_dir valid", {"c4", "list_dir", R"({"path":"src","depth":2})"}, true);
    expect("run_cmd valid", {"c5", "run_cmd", R"({"cmd":"cmake --version","timeout_s":15})"}, true);
    expect("helix_action valid", {"c6", "helix_action", R"({"action":"build","target":"helix_core"})"}, true);

    // Negative cases: must NEVER execute
    expect("missing call_id", {"", "list_dir", R"({})"}, false);
    expect("unknown tool", {"c7", "delete_disk", R"({})"}, false);
    expect("truncated JSON", {"c8", "read_lines", R"({"path":"src/main.cpp","start":1)"}, false);
    expect("trailing garbage", {"c9", "list_dir", R"({} extra)"}, false);
    expect("duplicate key", {"c10", "list_dir", R"({"depth":1,"depth":2})"}, false);
    expect("unknown arg", {"c11", "list_dir", R"({"depth":1,"evil":true})"}, false);
    expect("missing required", {"c12", "read_lines", R"({"start":1})"}, false);
    expect("wrong type", {"c13", "read_lines", R"({"path":"a.cpp","start":"1"})"}, false);
    expect("invalid enum", {"c14", "helix_action", R"({"action":"deploy"})"}, false);
    expect("end < start", {"c15", "read_lines", R"({"path":"a.cpp","start":50,"end":10})"}, false);
    expect("long range paged", {"c16", "read_lines", R"({"path":"a.cpp","start":1,"end":250})"}, true);
    expect("empty target", {"c17", "edit_block", R"({"path":"a.cpp","target":"","replacement":"x"})"}, false);

    std::printf("  passed=%d failed=%d -> %s\n\n", passed, failed, failed == 0 ? "PASS" : "FAIL");
    return failed == 0;
}

int run_live_0c_tests(const std::string& model_path, int spec) {
    const auto specs = helix::builtin_helix_tools();
    helix::SchemaValidator validator(specs);
    if (!run_schema_unit_tests(validator)) return 1;

    helix::BasaltLocalBackend backend;
    helix::ModelConfig cfg;
    cfg.model_path = model_path;
    cfg.max_context = 32768;
    cfg.kv_format = "fp8";
    cfg.kv_pool_full = true;
    cfg.spec = spec;
    cfg.vram_reserve_mib = 1024;

    std::printf("=== Loading model (spec=%d): %s ===\n", spec, model_path.c_str());
    const auto st = backend.load_model(cfg);
    if (!st.ok) {
        std::fprintf(stderr, "load_model failed: %s\n", st.error.c_str());
        return 1;
    }

    const std::string base_system =
        "You are the HELIX local coding agent. Use the provided tools when inspecting or modifying the workspace. "
        "Keep answers concise and call exactly one appropriate tool when asked.";
    const auto tool_schemas = validator.tool_schemas();

    // 1. Verify base prompt token overhead with all tool schemas (< 1500 tokens target)
    const auto base_toks = backend.count_tokens(
        {{helix::Role::System, base_system}, {helix::Role::User, "List files in src."}},
        tool_schemas,
        /*enable_thinking=*/true);
    std::printf("=== [0C BUDGET] Base prompt + all tool schemas ===\n");
    std::printf("  total_tokens=%lld (budget target: < 1500) -> %s\n\n",
                static_cast<long long>(base_toks.value_or(-1)),
                (base_toks.has_value() && *base_toks < 1500) ? "PASS" : "OVER_BUDGET");
    if (!base_toks.has_value() || *base_toks >= 1500) {
        backend.unload_model();
        return 1;
    }

    // 2. Test the local tools live: compare unconstrained vs grammar-constrained
    struct ToolPrompt {
        const char* expected_tool;
        const char* user_prompt;
    };
    const std::vector<ToolPrompt> cases = {
        {"read_lines", "Call read_lines on path 'include/helix/llm_backend.hpp' from line 1 to 40 in lines mode."},
        {"edit_block", "Call edit_block on path 'src/demo.cpp' to replace 'int a = 1;' with 'int a = 2;'."},
        {"search_code", "Call search_code with query 'SchemaValidator' in path 'include' with max_results 5."},
        {"list_dir", "Call list_dir on path 'src' with depth 2."},
        {"run_cmd", "Call run_cmd with cmd 'cmake --version' and timeout_s 10."},
        {"helix_action", "Call helix_action with action 'build' and target 'helix_core'."},
    };

    auto run_suite = [&](bool with_grammar) -> bool {
        std::printf("=== [0C LIVE] 6-tool suite (grammar=%s, spec=%d) ===\n",
                    with_grammar ? "ON" : "OFF", spec);
        int ok_count = 0;
        double tps_sum = 0.0;
        int tps_n = 0;

        for (size_t i = 0; i < cases.size(); ++i) {
            const helix::RequestId req_id = (with_grammar ? 2000 : 1000) + static_cast<helix::RequestId>(i + 1);
            std::vector<helix::Message> msgs = {
                {helix::Role::System, base_system},
                {helix::Role::User, cases[i].user_prompt},
            };
            helix::SamplingParams sp;
            sp.max_tokens = 256;
            sp.temperature = 0.0f;
            sp.enable_thinking = false;  // direct tool call speed & accuracy test
            if (with_grammar) {
                sp.basalt_grammar_json = helix::build_basalt_tools_grammar_json(specs, "required", false);
            }

            std::vector<helix::ParsedToolCall> emitted_calls;
            helix::RequestMetrics met;
            const auto r = backend.generate_stream(
                req_id, msgs, tool_schemas, sp,
                [&](const helix::StreamEvent& ev) {
                    if (ev.kind == helix::StreamEventKind::ToolCallComplete && ev.tool_call) {
                        emitted_calls.push_back(*ev.tool_call);
                    }
                    return true;
                },
                &met);

            bool case_ok = false;
            std::string detail = "no tool_call emitted";
            if (!r.ok) {
                detail = "backend error: " + r.error;
            } else if (!emitted_calls.empty()) {
                const auto& tc = emitted_calls[0];
                const auto vr = validator.validate(tc);
                if (vr.ok && tc.name == cases[i].expected_tool) {
                    case_ok = true;
                    detail = tc.name + " " + tc.arguments_json;
                } else {
                    detail = "got " + tc.name + " " + tc.arguments_json + " (val_err=" + vr.error + ")";
                }
            }

            if (case_ok) ++ok_count;
            if (met.tokens_per_sec.has_value() && *met.tokens_per_sec > 0.0) {
                tps_sum += *met.tokens_per_sec;
                ++tps_n;
            }
            std::printf("  %-13s [%s] tps=%5.1f ttft=%5.1fms misses=%lld pruned=%lld | %s\n",
                        cases[i].expected_tool,
                        case_ok ? "PASS" : "FAIL",
                        met.tokens_per_sec.value_or(0.0),
                        met.ttft_first_generated_ms.value_or(-1.0),
                        static_cast<long long>(met.grammar_misses),
                        static_cast<long long>(met.grammar_drafts_pruned),
                        detail.c_str());
        }
        const double avg_tps = tps_n > 0 ? tps_sum / tps_n : 0.0;
        std::printf("  summary: %d/6 passed, avg_tps=%.1f\n\n", ok_count, avg_tps);
        return ok_count == static_cast<int>(cases.size());
    };

    const bool unconst_ok = run_suite(false);
    const bool gram_ok = run_suite(true);

    backend.unload_model();
    std::printf("=== PHASE 0C RESULT: unconstrained=%s grammar=%s ===\n",
                unconst_ok ? "PASS" : "FAIL", gram_ok ? "PASS" : "FAIL");
    return (unconst_ok && gram_ok) ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    std::string model_path;
    int spec = 7;
    bool unit_only = false;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--model" && i + 1 < argc) model_path = argv[++i];
        else if (a == "--spec" && i + 1 < argc) spec = std::atoi(argv[++i]);
        else if (a == "--unit-only") unit_only = true;
    }

    if (unit_only) {
        helix::SchemaValidator validator(helix::builtin_helix_tools());
        return run_schema_unit_tests(validator) ? 0 : 1;
    }
    if (model_path.empty()) {
        std::fprintf(stderr, "Usage: helix_0c_cli --model <path.basalt> [--spec 7] | --unit-only\n");
        return 2;
    }
    return run_live_0c_tests(model_path, spec);
}
