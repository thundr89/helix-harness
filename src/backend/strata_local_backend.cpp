// The Strata backend, in-process: helix_backend_strata.dll runs the Qwen4
// engine on a thread of this process instead of a child process.
//
// The engine speaks the same line protocol over the same pipes as the old
// worker executable (READY / INFO / GEN / T / ERR / DONE / STOP); only the
// transport changed:
//   - the DLL is loaded from beside the executable and never unloaded,
//   - every launch hands private pipe endpoints directly to the DLL,
//   - the engine runs on a dedicated 8 MiB thread (the executable's /STACK
//     guarantee; a DLL image cannot carry one),
//   - a fatal engine stop (a poisoned CUDA context) is terminal for the
//     process: the fatal hook marks the backend dead and no further engine is
//     started in-process.  The child-process build could restart after such
//     a stop; the in-process build cannot, and says so.

// windows.h's min/max macros would poison every std::min/std::max in this
// TU (and in any basalt header that reaches the SDK transitively).
#define NOMINMAX

#include "helix/strata_local_backend.hpp"

#include <helix/model_dialect.hpp>
#include <basalt/artifact/gguf_reader.hpp>
#include <basalt/program/qwen_forms.hpp>
#include <basalt/program/tokenizer.hpp>
#include <nlohmann/json.hpp>
#include <windows.h>
#include <nvml.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <locale>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace helix {
namespace {
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

struct Handle {
    HANDLE value = nullptr;
    Handle() = default;
    explicit Handle(HANDLE value) : value(value) {}
    ~Handle() { reset(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    void reset() {
        if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value);
        value = nullptr;
    }
};

void require_win(BOOL ok, const char* message) {
    if (!ok) throw std::runtime_error(std::string(message) + " (Windows " + std::to_string(GetLastError()) + ")");
}

std::string utf8(std::u8string_view view) {
    return std::string(reinterpret_cast<const char*>(view.data()), view.size());
}

fs::path module_path() {
    wchar_t file[32768];
    const auto length = GetModuleFileNameW(nullptr, file, DWORD(std::size(file)));
    if (!length || length >= std::size(file)) throw std::runtime_error("Cannot locate the HELIX executable.");
    return fs::path(file);
}

// ---- process-wide engine state -------------------------------------------------
// The engine is no longer a child process: its CUDA context, its static state
// and its worker threads belong to this process.  Only one engine may run at
// a time, and a fatal stop is terminal - a poisoned CUDA context cannot be
// repaired by starting another engine in the same process.
std::atomic<bool> g_engine_lost{false};
std::atomic<int> g_engines_live{0};
std::mutex g_launch_gate;

// Called by the engine on the stopping thread,
// just before that thread parks.  Never calls back into the engine.
void on_engine_fatal(int, const char*) { g_engine_lost.store(true); }

// The helix_backend_strata.dll exports, all extern "C".
using FatalHook = void (*)(int code, const char* where);
using EngineMain = int (*)(int, char**, HANDLE, HANDLE, FatalHook);

struct BackendExports { EngineMain engine_main; };

// LoadLibraryW on an already-loaded module only bumps the refcount, and the
// DLL is never unloaded: FreeLibrary would tear down its CRT, its static
// state and possibly a parked thread's stack.
BackendExports load_backend_exports() {
    const auto dll = module_path().parent_path() / "helix_backend_strata.dll";
    if (!fs::is_regular_file(dll)) throw std::runtime_error("helix_backend_strata.dll is missing from this HELIX build.");
    const auto module = LoadLibraryW(dll.c_str());
    if (!module) throw std::runtime_error("Cannot load helix_backend_strata.dll (Windows " + std::to_string(GetLastError()) + ").");
    BackendExports exports{reinterpret_cast<EngineMain>(GetProcAddress(module, "helix_strata_run_v2"))};
    if (!exports.engine_main) {
        FreeLibrary(module);
        throw std::runtime_error("helix_backend_strata.dll does not match this HELIX build.");
    }
    return exports;
}

// The engine's argv block.  A cleanly exited engine frees it on its way out;
// a halted engine parks inside helix_strata_main forever and never reaches
// that - the block then stays allocated rather than being freed under a
// parked thread.
struct EngineLaunch {
    EngineMain engine_main;
    Handle reader, writer;
    std::vector<std::string> arguments;
};

DWORD WINAPI engine_thread_proc(void* param) {
    std::unique_ptr<EngineLaunch> launch(static_cast<EngineLaunch*>(param));
    std::vector<char*> argv;
    argv.reserve(launch->arguments.size() + 1);
    for (auto& argument : launch->arguments) argv.push_back(argument.data());
    argv.push_back(nullptr);
    const int code = launch->engine_main(static_cast<int>(launch->arguments.size()), argv.data(),
        std::exchange(launch->reader.value, nullptr), std::exchange(launch->writer.value, nullptr), on_engine_fatal);
    // Released before the thread becomes joinable: a retry sees a free slot
    // as soon as the engine is past its last write.
    --g_engines_live;
    return static_cast<unsigned>(code);
}

class Engine {
    Handle input_;  // host end of the request pipe: GEN/STOP go in here
    Handle output_; // host end of the reply pipe: READY/T/ERR/DONE come out here
    Handle thread_; // the engine thread; closing the handle never aborts the thread
    std::string buffered_;
public:
    ~Engine() { close(); }

    void close() {
        // EOF wakes the reader. Close the reply end before waiting so final
        // writes cannot block on a full pipe while the host is joining.
        input_.reset();
        output_.reset();
        if (thread_.value) {
            const auto deadline = Clock::now() + 20s;
            while (!g_engine_lost.load() && Clock::now() < deadline &&
                   WaitForSingleObject(thread_.value, 50) == WAIT_TIMEOUT) {}
            // A timed-out thread still owns its launch data and live slot.
            thread_.reset();
        }
    }
    bool alive() const {
        return thread_.value && WaitForSingleObject(thread_.value, 0) == WAIT_TIMEOUT && !g_engine_lost.load();
    }

    void launch(const BackendExports& exports, const std::vector<std::string>& args) {
        auto launch = std::make_unique<EngineLaunch>();
        require_win(CreatePipe(&launch->reader.value, &input_.value, nullptr, 0), "Create Strata input pipe");
        require_win(CreatePipe(&output_.value, &launch->writer.value, nullptr, 0), "Create Strata output pipe");

        // argv is UTF-8, exactly what the executable's activeCodePage manifest
        // handed its CRT.  argv[0] only feeds the engine's optional STRP
        // profile lookup next to the executable; the DLL sits beside it, so
        // the module path keeps that semantics.
        launch->engine_main = exports.engine_main;
        launch->arguments.push_back(utf8(module_path().u8string()));
        launch->arguments.insert(launch->arguments.end(), args.begin(), args.end());

        ++g_engines_live;
        // 8 MiB: the executable's /STACK guarantee; a DLL image cannot carry one.
        auto* thread_launch = launch.release();
        thread_.value = CreateThread(nullptr, 8u * 1024u * 1024u, engine_thread_proc, thread_launch, 0, nullptr);
        if (!thread_.value) {
            --g_engines_live;
            delete thread_launch;
            throw std::runtime_error("Cannot start the Strata engine thread (Windows " + std::to_string(GetLastError()) + ").");
        }
    }

    void write(std::string_view text) {
        while (!text.empty()) {
            DWORD sent = 0;
            require_win(WriteFile(input_.value, text.data(), DWORD(text.size()), &sent, nullptr) && sent,
                        "Write Strata request");
            text.remove_prefix(sent);
        }
    }

    // Poll in finite intervals so cancellation is observed even during prefill.
    std::optional<std::string> line(Clock::time_point deadline) {
        for (;;) {
            if (const auto pos = buffered_.find('\n'); pos != std::string::npos) {
                auto result = buffered_.substr(0, pos);
                buffered_.erase(0, pos + 1);
                if (result.ends_with('\r')) result.pop_back();
                return result;
            }
            DWORD available = 0;
            if (!PeekNamedPipe(output_.value, nullptr, 0, nullptr, &available, nullptr))
                throw std::runtime_error("The Strata engine closed its output.");
            if (available) {
                char buffer[8192];
                DWORD got = 0;
                require_win(ReadFile(output_.value, buffer, std::min<DWORD>(sizeof(buffer), available), &got, nullptr),
                            "Read Strata output");
                buffered_.append(buffer, got);
                if (buffered_.size() > 1024 * 1024) throw std::runtime_error("Strata output line is too large.");
                continue;
            }
            if (Clock::now() >= deadline) return std::nullopt;
            if (g_engine_lost.load()) throw std::runtime_error("Fatal Strata engine failure. Restart HELIX.");
            if (!alive()) throw std::runtime_error("The Strata engine stopped.");
            Sleep(8);
        }
    }
};

std::string read_metadata(const fs::path& path) {
    std::error_code ec;
    const auto bytes = fs::file_size(path, ec);
    if (ec || bytes > 64 * 1024 * 1024) throw std::runtime_error("Missing or oversized Strata tokenizer/config file.");
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("Cannot open a Strata tokenizer/config file.");
    return {std::istreambuf_iterator<char>(input), {}};
}

fs::path utf8_path(std::string_view value) {
    return fs::path(std::u8string_view(reinterpret_cast<const char8_t*>(value.data()), value.size()));
}

struct ModelFiles {
    fs::path pack, model, ple, profile;
};

std::wstring model_extension(const fs::path& path) {
    auto ext = path.extension().native();
    CharLowerBuffW(ext.data(), static_cast<DWORD>(ext.size()));
    return ext;
}

fs::path find_prepared_gguf(const fs::path& selection) {
    if (!fs::is_regular_file(selection))
        throw std::runtime_error("The selected .strata file does not exist.");

    fs::path match;
    std::error_code ec;
    fs::recursive_directory_iterator it(selection.parent_path(), fs::directory_options::skip_permission_denied, ec), end;
    for (size_t visited = 0; it != end && !ec && visited < 5000; ++visited, it.increment(ec)) {
        if (it.depth() >= 3) it.disable_recursion_pending();
        const auto& candidate = it->path();
        if (model_extension(candidate) != L".gguf" || !it->is_regular_file() ||
            !fs::is_regular_file(candidate.parent_path() / "pack" / "tokenizer" / "tokenizer.json"))
            continue;

        bool references_selection = false;
        try {
            const auto utf8 = candidate.u8string();
            const basalt::GgufFile gguf(std::string(utf8.begin(), utf8.end()));
            const auto* experts = gguf.get("qwen4exp.strata_experts");
            if (experts && experts->type == basalt::MetaType::STRING && !experts->s.empty()) {
                std::error_code compare_error;
                references_selection = fs::equivalent(candidate.parent_path() / utf8_path(experts->s),
                                                       selection, compare_error);
            }
        } catch (const std::exception&) {
            // Unrelated or unreadable GGUF files are not valid companion files.
            continue;
        }
        if (!references_selection) continue;
        if (!match.empty())
            throw std::runtime_error("Several prepared GGUF files reference this .strata. Select the intended GGUF or run config.");
        match = candidate;
    }
    if (match.empty())
        throw std::runtime_error("No prepared Qwen4 GGUF and tokenizer pack reference this .strata file. "
                                 "Prepare the model in Strata or select an existing run config.");
    return match;
}

ModelFiles model_files(fs::path selection) {
    ModelFiles files;
    const auto extension = model_extension(selection);
    if (extension == L".json") {
        const auto config = nlohmann::json::parse(read_metadata(selection));
        const auto& args = config.at("args");
        if (!args.is_array()) throw std::runtime_error("Invalid Strata model run config.");
        for (size_t i = 0; i + 1 < args.size(); ++i) {
            if (!args[i].is_string() || !args[i + 1].is_string()) continue;
            const auto flag = args[i].get<std::string>();
            fs::path* file = flag == "--pack" ? &files.pack : flag == "--native" ? &files.model :
                flag == "--ple-gguf" ? &files.ple : flag == "--expert-profile" ? &files.profile : nullptr;
            if (file) *file = selection.parent_path() / utf8_path(args[++i].get<std::string>());
        }
    } else {
        files.model = extension == L".strata" ? find_prepared_gguf(selection) : std::move(selection);
        files.pack = files.model.parent_path() / "pack";
        const auto profile = files.model.parent_path() / "profile.bin";
        if (fs::is_regular_file(profile)) files.profile = profile;
        auto dir = files.model.parent_path();
        for (int level = 0; level < 3 && !dir.empty(); ++level, dir = dir.parent_path()) {
            const auto candidate = dir / "Qwen4-35B-A3B-PLE-Q4.gguf";
            if (fs::is_regular_file(candidate)) {
                files.ple = candidate;
                break;
            }
        }
    }
    if (!fs::is_regular_file(files.model) || !fs::is_directory(files.pack) || !fs::is_regular_file(files.ple))
        throw std::runtime_error("The selected Qwen4 model needs its prepared GGUF, tokenizer pack and PLE GGUF. "
                                 "Select the prepared model or its Strata run config.");
    return files;
}

// The serve protocol does not identify a PCI device. Avoid attributing a
// different card's measurements to Strata on multi-GPU systems.
class StrataGpu {
    HMODULE lib = LoadLibraryExW(L"nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    nvmlDevice_t device{};
    bool initialized = false;
    template<class Fn, class... Args>
    bool call(const char* name, Args... args) const {
        auto fn = lib ? reinterpret_cast<Fn>(GetProcAddress(lib, name)) : nullptr;
        return fn && fn(args...) == NVML_SUCCESS;
    }
public:
    StrataGpu() {
        unsigned count = 0;
        initialized = call<decltype(&nvmlInit_v2)>("nvmlInit_v2");
        if (initialized && call<decltype(&nvmlDeviceGetCount_v2)>("nvmlDeviceGetCount_v2", &count) && count == 1)
            call<decltype(&nvmlDeviceGetHandleByIndex_v2)>("nvmlDeviceGetHandleByIndex_v2", 0u, &device);
    }
    ~StrataGpu() {
        if (initialized) call<decltype(&nvmlShutdown)>("nvmlShutdown");
        if (lib) FreeLibrary(lib);
    }
    void sample(EngineTelemetry& t) const {
        if (!device) return;
        char name[128]{};
        if (call<decltype(&nvmlDeviceGetName)>("nvmlDeviceGetName", device, name, unsigned(sizeof name)))
            t.gpu_name = name;
        nvmlMemory_t mem{};
        if (call<decltype(&nvmlDeviceGetMemoryInfo)>("nvmlDeviceGetMemoryInfo", device, &mem)) {
            t.vram_total_mib = mem.total >> 20;
            t.vram_free_mib = mem.free >> 20;
            t.vram_used_mib = mem.used >> 20;
        }
        nvmlUtilization_t util{};
        unsigned value = 0;
        if (call<decltype(&nvmlDeviceGetUtilizationRates)>("nvmlDeviceGetUtilizationRates", device, &util))
            t.utilization_pct = util.gpu;
        if (call<decltype(&nvmlDeviceGetPowerUsage)>("nvmlDeviceGetPowerUsage", device, &value))
            t.power_mw = value;
        if (call<decltype(&nvmlDeviceGetTemperature)>("nvmlDeviceGetTemperature", device, NVML_TEMPERATURE_GPU, &value))
            t.temperature_c = value;
        if (call<decltype(&nvmlDeviceGetClockInfo)>("nvmlDeviceGetClockInfo", device, NVML_CLOCK_SM, &value))
            t.sm_mhz = value;
    }
};

class StrataBackend final : public ILlmBackend {
    mutable std::mutex gate_;
    mutable std::mutex metrics_gate_;
    std::unique_ptr<Engine> engine_;
    mutable basalt::program::Tokenizer tokenizer_;
    std::vector<std::string> args_; // UTF-8, exactly what the executable's CRT received
    int64_t capacity_ = 0;
    std::atomic<RequestId> cancelled_{UINT64_MAX};
    std::atomic<int> phase_{0};
    std::optional<RequestMetrics> last_;
    EngineTelemetry telemetry_;
    int64_t weight_bytes_ = 0;
    StrataGpu gpu_;

    // Launch the engine in this process and wait for its READY line.  The
    // process-wide guards come first: a fatal stop is terminal, and two engine
    // threads would share global GPU state.
    void start() {
        std::lock_guard lock(g_launch_gate);
        if (g_engine_lost.load())
            throw std::runtime_error("The Strata engine stopped fatally earlier in this process; "
                                     "its GPU state cannot be reused. Restart HELIX.");
        if (g_engines_live.load() != 0)
            throw std::runtime_error("The Strata engine from an earlier session is still shutting down.");

        static const auto exports = load_backend_exports();
        auto engine = std::make_unique<Engine>();
        engine->launch(exports, args_);
        const auto deadline = Clock::now() + 180s;
        std::string diagnostic;
        EngineTelemetry info;
        try {
            while (const auto line = engine->line(deadline)) {
                if (line->starts_with("READY ")) {
                    int64_t context = 0;
                    std::istringstream parser(line->substr(6));
                    if (!(parser >> context) || context <= 0 || line->find(" stop") == std::string::npos)
                        throw std::runtime_error("Incompatible Strata engine protocol.");
                    capacity_ = context;
                    engine_ = std::move(engine);
                    std::lock_guard metrics_lock(metrics_gate_);
                    telemetry_ = std::move(info);
                    telemetry_.loaded = true;
                    telemetry_.map_total_bytes = weight_bytes_;
                    telemetry_.kv_vram_mib = -1;
                    telemetry_.arch = "Strata Qwen4";
                    telemetry_.context_capacity = context;
                    return;
                }
                if (line->starts_with("INFO logit_bias=")) {
                    std::istringstream parser(line->substr(5));
                    for (std::string field; parser >> field;) {
                        auto read = [&](auto& value) {
                            std::from_chars(field.data() + field.find('=') + 1, field.data() + field.size(), value);
                        };
                        if (field.starts_with("expert_slots=")) read(info.expert_slots);
                        else if (field.starts_with("experts=")) read(info.expert_count);
                        else if (field.starts_with("expert_cache_mib=")) read(info.expert_cache_mib);
                        else if (field.starts_with("kv=")) info.kv_format = field.substr(3);
                        else if (field.starts_with("vram_free_mib="))
                            std::from_chars(field.data() + 14, field.data() + field.size(), info.vram_free_mib);
                        else if (field.starts_with("spec="))
                            std::from_chars(field.data() + 5, field.data() + field.size(), info.spec_window);
                    }
                }
                if (!line->empty()) diagnostic = *line;
            }
            throw std::runtime_error("Strata model startup timed out.");
        } catch (const std::exception& e) {
            engine->close(); // EOF to the engine, then a bounded wait; a parked engine stays parked.
            if (diagnostic.empty()) throw;
            throw std::runtime_error(std::string(e.what()) + " " + diagnostic.substr(0, 512));
        }
    }

public:
    BackendStatus load_model(const ModelConfig& cfg) override {
        std::lock_guard lock(gate_);
        engine_.reset();
        capacity_ = 0;
        {
            std::lock_guard metrics_lock(metrics_gate_);
            last_.reset();
            telemetry_ = {};
        }
        try {
            const auto files = model_files(fs::absolute(utf8_path(cfg.model_path)));
            weight_bytes_ = fs::file_size(files.model) + fs::file_size(files.ple);
            const auto path = files.model.u8string();
            const basalt::GgufFile gguf(std::string(path.begin(), path.end()));
            if (const auto* experts = gguf.get("qwen4exp.strata_experts");
                experts && experts->type == basalt::MetaType::STRING && !experts->s.empty()) {
                std::error_code ec;
                const auto bytes = fs::file_size(files.model.parent_path() / utf8_path(experts->s), ec);
                if (!ec) weight_bytes_ += bytes;
            }
            const auto tokens = files.pack / "tokenizer";
            const auto metadata = nlohmann::json::parse(read_metadata(tokens / "tokenizer.json"));
            const auto ignore_merges = metadata.value("ignore_merges", true);
            tokenizer_ = basalt::program::Tokenizer{};
            tokenizer_.set_pretokenize(basalt::program::tokenizer::pretok_qwen35);
            tokenizer_.set_ignore_merges(ignore_merges);
            std::string error;
            if (!tokenizer_.load(read_metadata(tokens / "vocab.json"), read_metadata(tokens / "merges.txt"),
                                 read_metadata(tokens / "token_type.json"), error))
                return BackendStatus::fail(error);
            args_ = {"--serve", "--native", utf8(files.model.u8string()), "--pack", utf8(files.pack.u8string()),
                     "--ple-gguf", utf8(files.ple.u8string()),
                     "--max-context", std::to_string(std::clamp<int64_t>(cfg.max_context, 512, 131072)),
                     "--vram-reserve-mib", std::to_string(std::max(cfg.vram_reserve_mib, 1280)),
                     "--prefill", "auto", "--kv", "int8", "--kv-grow", "--spec", "2",
                     "--ple-io", "direct", "--expert-cache", "1024"};
            if (cfg.reserve_cpu_ranker_ram) args_.push_back("--helix-cpu-ranker");
            if (!files.profile.empty() && fs::is_regular_file(files.profile))
                args_.insert(args_.end(), {"--expert-profile", utf8(files.profile.u8string())});
            start();
            return BackendStatus::success();
        } catch (const std::exception& e) {
            return BackendStatus::fail(e.what());
        }
    }
    void unload_model() override {
        std::lock_guard lock(gate_);
        engine_.reset();
        capacity_ = 0;
        args_.clear();
        tokenizer_ = basalt::program::Tokenizer{};
        std::lock_guard metrics_lock(metrics_gate_);
        last_.reset();
        telemetry_ = {};
    }
    bool is_loaded() const override {
        std::lock_guard lock(gate_);
        return capacity_ > 0 && engine_ && engine_->alive();
    }
    // Every GEN contains the full prompt. The engine reuses only matching prefixes.
    void reset_session() override {}
    BackendCapabilities get_capabilities() const override {
        BackendCapabilities caps;
        caps.supports_prefix_cache = true;
        caps.supports_cancel_before_first_token = true;
        caps.supports_thinking_channel = true;
        return caps;
    }
    int64_t get_context_capacity() const override {
        std::lock_guard lock(gate_);
        return capacity_;
    }
    std::optional<int64_t> count_tokens(const std::vector<Message>& messages, const std::vector<ToolSchema>& tools,
                                        bool thinking) const override {
        std::lock_guard lock(gate_);
        std::vector<int32_t> ids;
        std::string error;
        if (!capacity_ || !tokenizer_.encode(Qwen35Dialect(true).render_prompt(messages, tools, thinking),
                                             true, {}, {}, ids, error)) return std::nullopt;
        return int64_t(ids.size());
    }

    BackendStatus generate_stream(RequestId id, const std::vector<Message>& messages, const std::vector<ToolSchema>& tools,
                                  const SamplingParams& sampling, StreamCallback emit, RequestMetrics* metrics) override {
        std::lock_guard lock(gate_);
        if (!capacity_) return BackendStatus::fail("Strata model is not loaded.");
        if (cancelled_ == id) {
            if (emit) emit({id, StreamEventKind::Cancelled, {}, std::nullopt, "cancelled"});
            return BackendStatus::success();
        }
        if (std::any_of(messages.begin(), messages.end(), [](const auto& m) { return !m.images.empty(); }))
            return BackendStatus::fail("This Strata build accepts text and tools.");
        Qwen35Dialect dialect(true);
        const auto prompt = dialect.render_prompt(messages, tools, sampling.enable_thinking);
        dialect.reset_parser(id, sampling.enable_thinking);
        std::vector<int32_t> ids;
        std::string error;
        if (!tokenizer_.encode(prompt, true, {}, {}, ids, error)) return BackendStatus::fail(error);
        const int64_t remaining = capacity_ - int64_t(ids.size());
        const int max_new = int(std::min<int64_t>(sampling.max_tokens, remaining));
        if (max_new <= 0 || ids.empty()) return BackendStatus::fail("Strata context capacity exceeded.");
        const auto started = Clock::now();
        auto elapsed = [&] { return std::chrono::duration<double, std::milli>(Clock::now() - started).count(); };
        RequestMetrics m;
        m.request_id = id;
        m.prompt_tokens = int64_t(ids.size());
        bool stop_sent = false, callback_stopped = false;
        {
            std::lock_guard metrics_lock(metrics_gate_);
            telemetry_.live_prefill_tps = telemetry_.live_decode_tps = 0;
            telemetry_.drafts_offered = telemetry_.drafts_accepted = 0;
            telemetry_.context_used = m.prompt_tokens;
        }
        phase_ = 1;
        struct ResetPhase { std::atomic<int>& phase; ~ResetPhase() { phase = 0; } } reset{phase_};
        try {
            // The engine may have exited on its own (a caught fault returns
            // cleanly); a fatal stop throws from start() instead of restarting.
            if (!engine_ || !engine_->alive()) start();
            std::ostringstream command;
            command.imbue(std::locale::classic());
            command << "GEN " << max_new << " temperature=" << sampling.temperature
                    << " top_p=" << sampling.top_p << " top_k=" << sampling.top_k;
            if (sampling.seed) command << " seed=" << sampling.seed;
            command << ' ';
            for (size_t i = 0; i < ids.size(); ++i) {
                if (i) command << ',';
                command << ids[i];
            }
            command << '\n';
            engine_->write(command.str());
            auto deadline = Clock::now() + 180s;
            std::vector<StreamEvent> events;
            auto emit_events = [&] {
                for (const auto& event : events) {
                    if (event.kind == StreamEventKind::ReasoningDelta) ++m.reasoning_tokens;
                    if (event.kind == StreamEventKind::ContentDelta || event.kind == StreamEventKind::ToolCallComplete) {
                        ++m.visible_tokens;
                        if (!m.ttft_first_visible_ms) m.ttft_first_visible_ms = elapsed();
                    }
                    if (emit && !emit(event)) { callback_stopped = true; break; }
                }
                events.clear();
            };
            while (Clock::now() < deadline) {
                const bool cancelling = cancelled_ == id || callback_stopped;
                if (cancelling && !stop_sent) {
                    engine_->write("STOP\n");
                    stop_sent = true;
                    deadline = Clock::now() + 8s;
                }
                const auto line = engine_->line(std::min(deadline, Clock::now() + 40ms));
                if (!line) continue;
                if (line->starts_with("T ") && !cancelling) {
                    phase_ = 2;
                    int32_t token = -1;
                    std::istringstream parser(line->substr(2));
                    if (!(parser >> token) || token < 0 || size_t(token) >= tokenizer_.vocab_size())
                        throw std::runtime_error("Invalid token from the Strata engine.");
                    ++m.generated_tokens;
                    if (!m.ttft_first_generated_ms) m.ttft_first_generated_ms = elapsed();
                    {
                        const double ms = elapsed() - *m.ttft_first_generated_ms;
                        std::lock_guard metrics_lock(metrics_gate_);
                        telemetry_.context_used = m.prompt_tokens + m.generated_tokens;
                        if (ms > 0 && m.generated_tokens > 1)
                            telemetry_.live_decode_tps = (m.generated_tokens - 1) * 1000.0 / ms;
                    }
                    const auto& piece = tokenizer_.token_bytes(token);
                    if (piece != "<|im_end|>" && piece != "<|endoftext|>") {
                        dialect.feed(piece, events);
                        emit_events();
                    }
                } else if (line->starts_with("ERR ")) {
                    return BackendStatus::fail("Strata: " + line->substr(4, 512));
                } else if (line->starts_with("DONE ")) {
                    std::istringstream parser(line->substr(5));
                    parser.imbue(std::locale::classic());
                    double prompt_ms = 0, decode_ms = 0;
                    int64_t accepted = 0, offered = 0;
                    std::string reason;
                    if (!(parser >> m.generated_tokens >> m.prompt_tokens >> prompt_ms >> decode_ms >> reason))
                        throw std::runtime_error("Invalid completion from the Strata engine.");
                    parser >> accepted >> offered >> m.reused_prompt_tokens;
                    if (reason == "nonfinite") return BackendStatus::fail("Strata returned nonfinite logits.");
                    if (!cancelling && reason != "cancel") {
                        dialect.finish(events);
                        emit_events();
                    }
                    m.total_ms = elapsed();
                    if (decode_ms > 0) m.tokens_per_sec = m.generated_tokens * 1000.0 / decode_ms;
                    {
                        std::lock_guard metrics_lock(metrics_gate_);
                        telemetry_.context_used = m.prompt_tokens + m.generated_tokens;
                        int64_t hits, lookups, ram, disk, read;
                        double mb;
                        const auto fresh = parser >> hits >> lookups >> ram >> disk >> mb >> read
                            ? read : m.prompt_tokens - m.reused_prompt_tokens;
                        telemetry_.live_prefill_tps = prompt_ms > 0 && fresh > 0 ? fresh * 1000.0 / prompt_ms : 0;
                        m.prefill_tokens_per_sec = telemetry_.live_prefill_tps;
                        last_ = m;
                        telemetry_.drafts_offered = offered;
                        telemetry_.drafts_accepted = accepted;
                        telemetry_.live_decode_tps = m.tokens_per_sec.value_or(0.0);
                    }
                    if (metrics) *metrics = m;
                    const bool stopped = cancelling || callback_stopped || reason == "cancel";
                    if (emit) emit({id, stopped ? StreamEventKind::Cancelled : StreamEventKind::Finished,
                                    {}, std::nullopt, stopped ? "cancelled" : reason});
                    return BackendStatus::success();
                }
            }
            throw std::runtime_error("Strata generation timed out.");
        } catch (const std::exception& e) {
            engine_.reset();
            if (cancelled_ == id || callback_stopped) {
                if (emit) emit({id, StreamEventKind::Cancelled, {}, std::nullopt, "cancelled"});
                return BackendStatus::success();
            }
            return BackendStatus::fail(e.what());
        }
    }
    void cancel(RequestId id) override { cancelled_ = id; }
    std::optional<RequestMetrics> last_metrics() const override {
        std::lock_guard metrics_lock(metrics_gate_);
        return last_;
    }
    std::optional<EngineTelemetry> get_telemetry() const override {
        std::unique_lock lock(metrics_gate_);
        auto current = telemetry_;
        if (g_engine_lost.load()) current.loaded = false;
        current.is_prefilling = phase_ == 1;
        current.is_decoding = phase_ == 2;
        lock.unlock();
        if (current.loaded) gpu_.sample(current);
        return current;
    }
};
}

std::unique_ptr<ILlmBackend> make_strata_backend() {
    return std::make_unique<StrataBackend>();
}
}
