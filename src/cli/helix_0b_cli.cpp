#include "helix/basalt_local_backend.hpp"
#include "helix/model_dialect.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace {

bool run_dialect_unit_tests() {
    std::printf("=== [TEST 1] Gemma4Dialect chunk-boundary & tool-call parser ===\n");
    helix::Gemma4Dialect d;
    helix::Message picture{helix::Role::User, "Describe."};
    picture.images.resize(2);
    auto rendered = d.render_prompt({picture}, {}, false);
    if (rendered.find("<|image><|image|><image|><|image><|image|><image|>Describe.") == std::string::npos)
        return false;
    for (bool qwen4 : {false, true}) {
        helix::Qwen35Dialect dialect(qwen4);
        if (dialect.render_prompt({picture}, {}, false).find(
            "<|vision_start|><|image_pad|><|vision_end|><|vision_start|><|image_pad|><|vision_end|>Describe.") == std::string::npos)
            return false;
    }
    d.reset_parser(42);

    const std::string full =
        "<|channel>thought\nI should read src/main.cpp first.<channel|>"
        "Let me check that file."
        "<|tool_call>call:read_lines{path:<|\"|>src/main.cpp<|\"|>,start:1,end:50}<tool_call|>";

    std::string reasoning, content;
    std::vector<helix::ParsedToolCall> calls;

    // Feed 3 bytes at a time to stress every marker boundary
    for (size_t i = 0; i < full.size(); i += 3) {
        std::vector<helix::StreamEvent> evs;
        d.feed(std::string_view(full).substr(i, std::min<size_t>(3, full.size() - i)), evs);
        for (const auto& ev : evs) {
            if (ev.kind == helix::StreamEventKind::ReasoningDelta) reasoning += ev.text;
            else if (ev.kind == helix::StreamEventKind::ContentDelta) content += ev.text;
            else if (ev.kind == helix::StreamEventKind::ToolCallComplete && ev.tool_call) calls.push_back(*ev.tool_call);
        }
    }
    {
        std::vector<helix::StreamEvent> evs;
        d.finish(evs);
        for (const auto& ev : evs) {
            if (ev.kind == helix::StreamEventKind::ContentDelta) content += ev.text;
        }
    }

    const bool ok =
        reasoning == "I should read src/main.cpp first." &&
        content == "Let me check that file." &&
        calls.size() == 1 &&
        calls[0].name == "read_lines" &&
        calls[0].arguments_json == "{\"path\":\"src/main.cpp\",\"start\":1,\"end\":50}";

    std::printf("  reasoning: %s\n", reasoning.c_str());
    std::printf("  content:   %s\n", content.c_str());
    if (!calls.empty()) {
        std::printf("  tool_call: %s %s\n", calls[0].name.c_str(), calls[0].arguments_json.c_str());
    }
    std::printf("  result:    %s\n\n", ok ? "PASS" : "FAIL");
    if (!ok) return false;

    std::printf("=== [TEST 1B] Qwen35Dialect chunk-boundary & XML tool-call parser ===\n");
    helix::Qwen35Dialect qd;
    qd.reset_parser(43, /*start_in_thought=*/true);

    const std::string qfull =
        "I should read src/main.cpp first.\n</think>\n\n"
        "Let me check that file."
        "<tool_call>\n<function=read_lines>\n<parameter=path>\nsrc/main.cpp\n</parameter>\n"
        "<parameter=start>\n1\n</parameter>\n<parameter=end>\n50\n</parameter>\n</function>\n</tool_call>";

    std::string qreasoning, qcontent;
    std::vector<helix::ParsedToolCall> qcalls;
    for (size_t i = 0; i < qfull.size(); i += 3) {
        std::vector<helix::StreamEvent> evs;
        qd.feed(std::string_view(qfull).substr(i, std::min<size_t>(3, qfull.size() - i)), evs);
        for (const auto& ev : evs) {
            if (ev.kind == helix::StreamEventKind::ReasoningDelta) qreasoning += ev.text;
            else if (ev.kind == helix::StreamEventKind::ContentDelta) qcontent += ev.text;
            else if (ev.kind == helix::StreamEventKind::ToolCallComplete && ev.tool_call) qcalls.push_back(*ev.tool_call);
        }
    }
    {
        std::vector<helix::StreamEvent> evs;
        qd.finish(evs);
        for (const auto& ev : evs) {
            if (ev.kind == helix::StreamEventKind::ContentDelta) qcontent += ev.text;
        }
    }

    const bool qok =
        qreasoning == "I should read src/main.cpp first.\n" &&
        qcontent == "Let me check that file." &&
        qcalls.size() == 1 &&
        qcalls[0].name == "read_lines" &&
        qcalls[0].arguments_json == "{\"path\":\"src/main.cpp\",\"start\":1,\"end\":50}";

    std::printf("  reasoning: %s", qreasoning.c_str());
    std::printf("  content:   %s\n", qcontent.c_str());
    if (!qcalls.empty()) {
        std::printf("  tool_call: %s %s\n", qcalls[0].name.c_str(), qcalls[0].arguments_json.c_str());
    }
    std::printf("  result:    %s\n\n", qok ? "PASS" : "FAIL");
    return qok;
}

void print_metrics(const char* label, const helix::RequestMetrics& m) {
    const double hit = m.prompt_tokens > 0
                           ? 100.0 * static_cast<double>(m.reused_prompt_tokens) / static_cast<double>(m.prompt_tokens)
                           : 0.0;
    std::printf("  %-22s prompt=%lld reused=%lld (%.2f%%) gen=%lld (think=%lld vis=%lld) "
                "ttft_gen=%.1fms ttft_vis=%.1fms total=%.1fms tps=%.1f vram_used=%lldMiB vram_free_min=%lldMiB\n",
                label,
                static_cast<long long>(m.prompt_tokens),
                static_cast<long long>(m.reused_prompt_tokens),
                hit,
                static_cast<long long>(m.generated_tokens),
                static_cast<long long>(m.reasoning_tokens),
                static_cast<long long>(m.visible_tokens),
                m.ttft_first_generated_ms.value_or(-1.0),
                m.ttft_first_visible_ms.value_or(-1.0),
                m.total_ms.value_or(-1.0),
                m.tokens_per_sec.value_or(0.0),
                static_cast<long long>(m.vram_used_mib.value_or(-1)),
                static_cast<long long>(m.vram_free_min_mib.value_or(-1)));
    if (m.cancel_to_done_ms.has_value()) {
        std::printf("    cancel_to_last_tok=%.2fms cancel_to_done=%.2fms\n",
                    m.cancel_to_last_token_ms.value_or(-1.0),
                    *m.cancel_to_done_ms);
    }
}

int run_self_test(const std::string& model_path, int spec) {
    if (!run_dialect_unit_tests()) return 1;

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
    std::printf("Loaded. context_capacity=%lld\n\n", static_cast<long long>(backend.get_context_capacity()));

    // Static HELIX system prompt (~1.3k tokens)
    std::string sys =
        "You are the HELIX Local-First Agent Harness assistant.\n"
        "Rules: 1) Be concise. 2) Never invent file paths. 3) Keep tool calls valid.\n";
    for (int i = 0; i < 35; ++i) {
        sys += "- HELIX invariant: deterministic Vulkan render passes, zero per-frame heap allocations, strict barrier ordering.\n";
    }

    // ---- [TEST 2] Cold + 2 warm append-only turns ----
    std::printf("=== [TEST 2] Cold + 2 warm append-only turns ===\n");
    std::vector<helix::Message> msgs = {
        {helix::Role::System, sys},
        {helix::Role::User, "Reply in one short sentence: what is Rule 2?"},
    };
    helix::SamplingParams sp;
    sp.max_tokens = 96;
    sp.temperature = 0.2f;
    sp.enable_thinking = true;

    auto run_turn = [&](helix::RequestId id, const char* label, const std::vector<helix::Message>& m_in,
                        const helix::SamplingParams& s_in, std::string& out_visible, int& terminal_count) {
        terminal_count = 0;
        out_visible.clear();
        helix::RequestMetrics met;
        auto r = backend.generate_stream(
            id, m_in, {}, s_in,
            [&](const helix::StreamEvent& ev) {
                if (ev.request_id != id) {
                    std::fprintf(stderr, "ERROR: cross-request leak! expected=%llu got=%llu\n",
                                 static_cast<unsigned long long>(id),
                                 static_cast<unsigned long long>(ev.request_id));
                }
                if (ev.kind == helix::StreamEventKind::ContentDelta) out_visible += ev.text;
                if (ev.kind == helix::StreamEventKind::Finished ||
                    ev.kind == helix::StreamEventKind::Cancelled ||
                    ev.kind == helix::StreamEventKind::Error) {
                    ++terminal_count;
                }
                return true;
            },
            &met);
        print_metrics(label, met);
        if (!r.ok) {
            std::fprintf(stderr, "  ERROR [%s]: %s\n", label, r.error.c_str());
        }
        std::fflush(stdout);
        std::fflush(stderr);
        return r.ok && terminal_count == 1;
    };

    std::string a1, a2, a3;
    int tc1 = 0, tc2 = 0, tc3 = 0;
    if (!run_turn(101, "Turn 1 (cold)", msgs, sp, a1, tc1)) return 1;

    msgs.push_back({helix::Role::Assistant, a1});
    msgs.push_back({helix::Role::User, "Reply in one short sentence: what is Rule 1?"});
    if (!run_turn(102, "Turn 2 (warm)", msgs, sp, a2, tc2)) return 1;

    msgs.push_back({helix::Role::Assistant, a2});
    msgs.push_back({helix::Role::User, "Reply in one short sentence: what is Rule 3?"});
    if (!run_turn(103, "Turn 3 (warm)", msgs, sp, a3, tc3)) return 1;
    std::printf("\n");

    // ---- [TEST 3A] Cancel BEFORE first token (during long prefill) ----
    std::printf("=== [TEST 3A] Cancel BEFORE first token (long prefill) ===\n");
    std::string big_doc;
    for (int i = 0; i < 400; ++i) {
        big_doc += "Line " + std::to_string(i) + ": Vulkan command buffer recording and pipeline barrier synchronization details.\n";
    }
    std::vector<helix::Message> prefill_msgs = {
        {helix::Role::System, sys},
        {helix::Role::User, "Summarize this document:\n" + big_doc},
    };
    {
        std::atomic<int> term{0};
        std::atomic<int> leaked_tokens{0};
        helix::RequestMetrics met;
        std::thread canceller([&]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
            backend.cancel(201);
        });
        backend.generate_stream(
            201, prefill_msgs, {}, sp,
            [&](const helix::StreamEvent& ev) {
                if (ev.kind == helix::StreamEventKind::ReasoningDelta || ev.kind == helix::StreamEventKind::ContentDelta) {
                    ++leaked_tokens;
                }
                if (ev.kind == helix::StreamEventKind::Cancelled || ev.kind == helix::StreamEventKind::Finished) {
                    ++term;
                }
                return true;
            },
            &met);
        canceller.join();
        print_metrics("Prefill cancel", met);
        std::printf("  terminal_events=%d generated_before_cancel=%lld\n\n",
                    term.load(), static_cast<long long>(met.generated_tokens));
        if (term.load() != 1) return 1;
    }

    // ---- [TEST 3B] Cancel DURING decode (after 12 events via callback) ----
    std::printf("=== [TEST 3B] Cancel DURING decode (after 12 events) ===\n");
    {
        helix::SamplingParams long_sp = sp;
        long_sp.max_tokens = 256;
        std::vector<helix::Message> long_msgs = msgs;
        long_msgs.push_back({helix::Role::Assistant, a3});
        long_msgs.push_back({helix::Role::User, "Write a 300 word essay about Vulkan synchronization."});

        int seen = 0;
        int term = 0;
        helix::RequestMetrics met;
        backend.generate_stream(
            202, long_msgs, {}, long_sp,
            [&](const helix::StreamEvent& ev) {
                if (ev.kind == helix::StreamEventKind::Cancelled || ev.kind == helix::StreamEventKind::Finished) {
                    ++term;
                    return true;
                }
                ++seen;
                return seen < 12;
            },
            &met);
        print_metrics("Decode cancel", met);
        std::printf("  terminal_events=%d\n\n", term);
        if (term != 1) return 1;
    }

    // ---- [TEST 4] Immediate recovery & reset_session isolation ----
    std::printf("=== [TEST 4] Post-cancel recovery & reset_session isolation ===\n");
    {
        helix::SamplingParams short_sp = sp;
        short_sp.max_tokens = 32;
        short_sp.enable_thinking = false;
        std::string out_rec;
        int term = 0;
        std::vector<helix::Message> rec_msgs = {
            {helix::Role::System, sys},
            {helix::Role::User, "Reply with ONLY the word READY."},
        };
        if (!run_turn(301, "Post-cancel", rec_msgs, short_sp, out_rec, term)) return 1;
        std::printf("  post-cancel reply: [%s]\n", out_rec.c_str());

        backend.reset_session();
        std::string out_rst;
        if (!run_turn(302, "Post-reset", rec_msgs, short_sp, out_rst, term)) return 1;
        std::printf("  post-reset reply:  [%s]\n", out_rst.c_str());
    }

    backend.unload_model();
    std::printf("\n=== ALL 0B SELF-TESTS PASSED ===\n");
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    std::string model_path;
    std::string image_path;
    bool self_test = false;
    bool dump_tokens = false;
    int spec = 0;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--model" && i + 1 < argc) model_path = argv[++i];
        else if (a == "--image" && i + 1 < argc) image_path = argv[++i];
        else if (a == "--self-test") self_test = true;
        else if (a == "--dump-tokens") dump_tokens = true;
        else if (a == "--spec" && i + 1 < argc) spec = std::atoi(argv[++i]);
    }

    if (argc == 2 && std::string(argv[1]) == "--unit-only") return run_dialect_unit_tests() ? 0 : 1;
    if (model_path.empty()) {
        std::fprintf(stderr, "Usage: helix_0b_cli --model <path.basalt> [--spec 0|7] [--self-test | --dump-tokens | --image <img.png>]\n");
        return 2;
    }

    if (!image_path.empty()) {
        std::ifstream in(image_path, std::ios::binary);
        if (!in) {
            std::fprintf(stderr, "Cannot open image: %s\n", image_path.c_str());
            return 1;
        }
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        helix::BasaltLocalBackend backend;
        helix::ModelConfig cfg;
        cfg.model_path = model_path;
        cfg.max_context = 16384;
        cfg.kv_format = "fp8";
        cfg.kv_pool_full = true;
        cfg.spec = spec;
        cfg.enable_vision = true;
        auto st = backend.load_model(cfg);
        if (!st.ok) {
            std::fprintf(stderr, "load_model failed: %s\n", st.error.c_str());
            return 1;
        }
        std::printf("supports_vision=%d\n", backend.get_capabilities().supports_vision ? 1 : 0);
        helix::Message um;
        um.role = helix::Role::User;
        um.content = "Describe what you see in this image in one short sentence.";
        um.images.push_back({"input", std::move(bytes)});
        std::vector<helix::Message> msgs = {
            {helix::Role::System, "Be concise and accurate."},
            std::move(um),
        };
        helix::SamplingParams sp;
        sp.max_tokens = 128;
        sp.temperature = 0.0f;
        sp.enable_thinking = false;
        std::string reply;
        helix::RequestMetrics met;
        auto r = backend.generate_stream(
            901, msgs, {}, sp,
            [&](const helix::StreamEvent& ev) {
                if (ev.kind == helix::StreamEventKind::ContentDelta) reply += ev.text;
                return true;
            },
            &met);
        if (!r.ok) std::fprintf(stderr, "Image request failed: %s\n", r.error.c_str());
        print_metrics("Multimodal", met);
        std::printf("REPLY: %s\n", reply.c_str());
        backend.unload_model();
        return (r.ok && !reply.empty()) ? 0 : 1;
    }

    if (dump_tokens) {
        helix::BasaltLocalBackend backend;
        helix::ModelConfig cfg;
        cfg.model_path = model_path;
        cfg.max_context = 8192;
        cfg.kv_format = "fp8";
        cfg.kv_pool_full = false;
        cfg.spec = 0;
        auto st = backend.load_model(cfg);
        if (!st.ok) {
            std::fprintf(stderr, "load_model failed: %s\n", st.error.c_str());
            return 1;
        }
        std::vector<helix::Message> msgs = {
            {helix::Role::System, "Be concise."},
            {helix::Role::User, "Hello world"},
        };
        std::vector<int32_t> toks;
        std::string rendered, err;
        if (!backend.encode_prompt_tokens(msgs, {}, true, toks, rendered, err)) {
            std::fprintf(stderr, "encode failed: %s\n", err.c_str());
            return 1;
        }
        std::printf("RENDERED:\n%s\nTOKENS (%zu):\n", rendered.c_str(), toks.size());
        for (size_t i = 0; i < toks.size(); ++i) {
            std::printf("%s%d", i ? "," : "", toks[i]);
        }
        std::printf("\n");
        backend.unload_model();
        return 0;
    }

    if (self_test) {
        return run_self_test(model_path, spec);
    }

    std::fprintf(stderr, "Specify --self-test or --dump-tokens.\n");
    return 2;
}
