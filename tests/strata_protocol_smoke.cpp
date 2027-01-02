// Strata in-process backend protocol smoke.
//
// Drives the DLL-backed backend end to end through ILlmBackend: model load
// (READY handshake), two short generations over one engine session (the
// GEN/T/DONE line protocol), a mid-generation cancel (STOP + drain), and
// unload.  Exits 0 on success, 1 on any failure.
//
// Usage: strata_protocol_test [model selection] [--cpu-bench]
// The selection is a .strata, a run-config .json, or a prepared .gguf.
//
// All diagnostics go to std::cerr (unit-buffered): a crash inside the engine
// thread kills the process before any stdout buffer is flushed, and the last
// checkpoint on stderr then localizes the fault.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h> // CommandLineToArgvW; windows.h does not pull it in

#include <helix/llm_backend.hpp>
#include "../ui/backend_registry.hpp"
#include <algorithm>

#include <chrono>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#ifndef HELIX_NATIVE_STRATA
#error "strata_protocol_test must link helix_backend_basalt (HELIX_NATIVE_STRATA)"
#endif

namespace {

void note(const std::string& line) {
    std::cerr << line << std::endl;
}

std::string to_utf8(const std::wstring& wide) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), out.data(), size, nullptr, nullptr);
    return out;
}

bool run_generation(helix::ILlmBackend& backend, helix::RequestId id, const std::vector<helix::Message>& messages,
                    const helix::SamplingParams& sampling, bool& saw_cancel, bool expect_cancel = false) {
    note("smoke: gen " + std::to_string(id) + " start");
    helix::RequestMetrics metrics{};
    std::string content;
    bool finished = false;
    const auto status = backend.generate_stream(id, messages, {}, sampling,
        [&](const helix::StreamEvent& event) {
            switch (event.kind) {
                case helix::StreamEventKind::ContentDelta:
                    content += event.text;
                    break;
                case helix::StreamEventKind::ReasoningDelta:
                    break;
                case helix::StreamEventKind::ToolCallComplete:
                    break;
                case helix::StreamEventKind::Finished:
                    finished = true;
                    note("  [finished] " + event.finish_reason);
                    break;
                case helix::StreamEventKind::Cancelled:
                    note("  [cancelled] " + event.finish_reason);
                    saw_cancel = true;
                    break;
                case helix::StreamEventKind::Error:
                    note("  [error] " + event.error_message);
                    break;
            }
            return true;
        }, &metrics);
    if (!status.ok) {
        note("  FAILED: " + status.error);
        return false;
    }
    auto clipped = content;
    if (clipped.size() > 120) clipped.resize(120);
    note("  content: " + clipped);
    note("  prompt=" + std::to_string(metrics.prompt_tokens) + " reused=" + std::to_string(metrics.reused_prompt_tokens)
         + " generated=" + std::to_string(metrics.generated_tokens) + " reasoning=" + std::to_string(metrics.reasoning_tokens)
         + " visible=" + std::to_string(metrics.visible_tokens)
         + (metrics.ttft_first_generated_ms ? " ttft_gen_ms=" + std::to_string(*metrics.ttft_first_generated_ms) : "")
         + (metrics.ttft_first_visible_ms ? " ttft_vis_ms=" + std::to_string(*metrics.ttft_first_visible_ms) : "")
         + (metrics.total_ms ? " total_ms=" + std::to_string(*metrics.total_ms) : "")
         + (metrics.tokens_per_sec ? " tps=" + std::to_string(*metrics.tokens_per_sec) : ""));
    const auto t = backend.get_telemetry();
    if (!t || !t->loaded || t->is_decoding || t->is_prefilling || t->map_total_bytes <= 0) return false;
    note("monitor GPU=" + t->gpu_name + " VRAM=" + std::to_string(t->vram_total_mib)
         + " weights=" + std::to_string(t->map_total_bytes) + " experts=" + std::to_string(t->expert_slots)
         + "/" + std::to_string(t->expert_count) + " prefill=" + std::to_string(t->live_prefill_tps)
         + " decode=" + std::to_string(t->live_decode_tps));
    if (id == 1 && (t->live_prefill_tps <= 0 || t->live_decode_tps <= 0 || t->expert_count <= 0)) return false;
    note("smoke: gen " + std::to_string(id) + " done");
    return expect_cancel ? saw_cancel : finished && !saw_cancel && !content.empty();
}

} // namespace

int main(int argc, char** argv) {
    try {
        SetConsoleOutputCP(CP_UTF8);

        std::string selection = R"(E:\Strata\models\qwen4-35b-a3b\Qwen4-35B-A3B-Compact.strata)";
        if (argc > 1) {
            // argv is ANSI on Windows; re-read the command line as wide text so
            // non-ASCII model paths survive into the UTF-8 ModelConfig.
            int wide_count = 0;
            wchar_t** wide = CommandLineToArgvW(GetCommandLineW(), &wide_count);
            if (wide && wide_count > 1) selection = to_utf8(wide[1]);
            LocalFree(wide);
        }

        note("smoke: selection " + selection);
        const auto& providers = helix::ui_backend::providers();
        const auto provider = std::find_if(providers.begin(), providers.end(),
            [](const auto& item) { return item.id == "strata"; });
        if (provider == providers.end()) throw std::runtime_error("Missing Strata UI provider");
        auto selected = provider->defaults();
        selected.model = selection;
        selected.context = 8192;
        selected.values["reserve"] = "2048";
        auto backend = provider->create(selected);
        if (!backend) {
            note("FAILED: make_strata_backend returned null");
            return 1;
        }
        const auto caps = backend->get_capabilities();
        note("smoke: capabilities prefix_cache=" + std::to_string(caps.supports_prefix_cache)
             + " cancel_first_token=" + std::to_string(caps.supports_cancel_before_first_token)
             + " thinking=" + std::to_string(caps.supports_thinking_channel));

        auto cfg = provider->configuration(selected);
        if (cfg.max_context != 8192 || cfg.model_path != selection || cfg.vram_reserve_mib != 2048)
            throw std::runtime_error("Strata UI selection was not applied");
        const auto stdin_before = GetStdHandle(STD_INPUT_HANDLE);
        const auto stdout_before = GetStdHandle(STD_OUTPUT_HANDLE);
        const auto stderr_before = GetStdHandle(STD_ERROR_HANDLE);
        auto check_handles = [&] {
            if (GetStdHandle(STD_INPUT_HANDLE) != stdin_before ||
                GetStdHandle(STD_OUTPUT_HANDLE) != stdout_before ||
                GetStdHandle(STD_ERROR_HANDLE) != stderr_before)
                throw std::runtime_error("Strata changed process standard handles");
        };
        note("smoke: load_model start");
        const auto load_start = std::chrono::steady_clock::now();
        const auto load = backend->load_model(cfg);
        check_handles();
        if (!load.ok) {
            note("FAILED load: " + load.error);
            return 1;
        }
        const auto load_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - load_start).count();
        note("smoke: loaded in " + std::to_string(load_s) + "s; is_loaded=" + std::to_string(backend->is_loaded())
             + " context_capacity=" + std::to_string(backend->get_context_capacity()));
        if (const auto telemetry = backend->get_telemetry()) {
            note("smoke: telemetry arch=" + telemetry->arch + " kv=" + telemetry->kv_format
                 + " spec=" + std::to_string(telemetry->spec_window)
                 + " vram_free_mib=" + std::to_string(telemetry->vram_free_mib));
        }

        // Benchmark uses a separate, bounded stdin handshake per sample so
        // the host can start/stop CPU inference without reloading the GPU.
        if (argc == 3 && std::string_view(argv[2]) == "--cpu-bench") {
            helix::SamplingParams sampling;
            sampling.max_tokens = 96;
            sampling.temperature = 0;
            sampling.seed = 13;
            sampling.enable_thinking = false;
            const std::vector<helix::Message> messages{
                {helix::Role::User, "Write a long story about a robot exploring the ocean, at least 400 words."}};
            for (int i = 0; i < 13; ++i) {
                std::cout << "CPU_READY " << i << std::endl;
                std::string command;
                if (!std::getline(std::cin, command) || command != "go") return 2;
                bool cancelled = false;
                if (!run_generation(*backend, i + 1, messages, sampling, cancelled)) return 1;
                const auto metrics = backend->last_metrics();
                if (!metrics || !metrics->ttft_first_generated_ms || !metrics->tokens_per_sec) return 1;
                std::cout << "CPU_RESULT " << i << " " << metrics->generated_tokens << " "
                          << *metrics->ttft_first_generated_ms << " " << *metrics->tokens_per_sec << std::endl;
            }
            backend->unload_model();
            check_handles();
            return 0;
        }

        // Two short exchanges on one engine session: the second exercises the
        // prefix-reuse path (reused_prompt_tokens > 0 once the prompt matches).
        {
            const std::vector<helix::Message> messages{{helix::Role::User, "Reply with exactly: PROTOCOL OK"}};
            helix::SamplingParams sampling;
            sampling.max_tokens = 32;
            sampling.temperature = 0.2f;
            sampling.enable_thinking = false;
            bool saw_cancel = false;
            if (!run_generation(*backend, 1, messages, sampling, saw_cancel)) return 1;
            if (!run_generation(*backend, 2, messages, sampling, saw_cancel)) return 1;
        }

        // Cancel mid-generation: the adapter must send STOP and drain the engine
        // within its 8s window, then report success.
        {
            const std::vector<helix::Message> messages{
                {helix::Role::User, "Write a very long story about a robot, at least 400 words."}};
            helix::SamplingParams sampling;
            sampling.max_tokens = 512;
            sampling.temperature = 0.7f;
            sampling.enable_thinking = false;
            bool saw_cancel = false;
            note("smoke: cancel test start");
            std::thread canceler([&] {
                std::this_thread::sleep_for(std::chrono::seconds(3));
                backend->cancel(3);
            });
            const bool ok = run_generation(*backend, 3, messages, sampling, saw_cancel, true);
            canceler.join();
            if (!ok) return 1;
            note("smoke: cancel " + std::string(saw_cancel ? "STOP honoured" : "finished before cancel (legal)"));
        }

        note("smoke: unload_model start");
        backend->unload_model();
        check_handles();
        note("smoke: unloaded; is_loaded=" + std::to_string(backend->is_loaded()));
        if (backend->is_loaded()) return 1;
        const auto reload = backend->load_model(cfg);
        check_handles();
        if (!reload.ok) {
            note("FAILED reload: " + reload.error);
            return 1;
        }
        bool saw_cancel = false;
        helix::SamplingParams sampling;
        sampling.max_tokens = 32;
        sampling.enable_thinking = false;
        if (!run_generation(*backend, 4, {{helix::Role::User, "Reply with exactly: RELOAD OK"}}, sampling, saw_cancel))
            return 1;
        backend->unload_model();
        check_handles();
        note("smoke: PASS");
        return 0;
    } catch (const std::exception& e) {
        note("smoke: uncaught exception: " + std::string(e.what()));
        return 1;
    }
}
