#include "helix/basalt_local_backend.hpp"

#include "basalt/artifact/gguf_reader.hpp"
#include "basalt/core/checkpoint_transfer.hpp"
#include "basalt/core/kv_floor.hpp"
#include "basalt/core/model_file.hpp"
#include "basalt/kernels/sampler.hpp"
#include "basalt/model/adapter.hpp"
#include "basalt/model/multi_gpu.hpp"
#include "basalt/models/builtin.hpp"
#include "basalt/program/grammar/guard.hpp"
#include "basalt/program/grammar/reply_form.hpp"
#include "basalt/program/grammar/tool_form.hpp"
#include "basalt/program/tokenizer.hpp"

#include "qwen4_native.hpp"
#include <cuda_runtime.h>
#include <nvml.h>
#include "basalt/platform/dynlib.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_set>
#include <vector>

namespace helix {

namespace {

using Clock = std::chrono::steady_clock;

// Qwen4 uses process-wide routing and KV state. Keep other Basalt models
// out while it runs. Model unload may run on another thread.
struct DeviceLease {
    static inline std::mutex mutex;
    static inline unsigned users = 0;
    static inline bool exclusive = false;
    static std::unique_ptr<DeviceLease> acquire(bool qwen4) {
        std::lock_guard lock(mutex);
        if (exclusive || (qwen4 && users)) return {};
        auto lease = std::make_unique<DeviceLease>();
        ++users;
        exclusive = qwen4;
        return lease;
    }
    ~DeviceLease() {
        std::lock_guard lock(mutex);
        if (!--users) exclusive = false;
    }
};

double elapsed_ms(Clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

void sample_vram(std::optional<int64_t>& used_mib, std::optional<int64_t>& free_min_mib) {
    size_t free_b = 0, total_b = 0;
    if (cudaMemGetInfo(&free_b, &total_b) == cudaSuccess && total_b > 0) {
        const int64_t free_m = static_cast<int64_t>(free_b / (1024ULL * 1024ULL));
        const int64_t used_m = static_cast<int64_t>((total_b - free_b) / (1024ULL * 1024ULL));
        used_mib = used_m;
        if (!free_min_mib.has_value() || free_m < *free_min_mib) {
            free_min_mib = free_m;
        }
    }
}

void ensure_builtin_models_registered() {
    static std::once_flag once;
    std::call_once(once, []() {
        basalt::models::register_builtin_models();
    });
}

}  // namespace

struct BasaltLocalBackend::Impl {
    std::unique_ptr<DeviceLease> device_lease;
    Qwen4Native q4;
    mutable std::mutex op_mu;
    std::atomic<uint64_t> active_req_id{0};
    std::atomic<uint64_t> cancelled_req_id{0};
    std::atomic<int64_t> cancel_time_ns{0};

    ModelConfig cfg;
    bool loaded = false;
    int64_t context_capacity = 0;

    basalt::core::ModelFile model_file;
    const basalt::model::ModelAdapter* adapter = nullptr;
    basalt::model::Started started;
    basalt::program::Tokenizer tokenizer;
    basalt::program::grammar::PackVocab pack_vocab;
    size_t n_vocab = 0;
    std::unique_ptr<IModelDialect> dialect;

    struct PrefixCheckpoint {
        std::vector<int32_t> tokens;
        std::vector<uint8_t> bytes;
    };

    std::unordered_set<int32_t> stop_ids;
    std::vector<int32_t> session_tokens;
    std::vector<PrefixCheckpoint> checkpoints;
    int32_t im_end_id = -1;
    int32_t image_pad_id = -1;
    bool vision_enabled = false;
    std::optional<RequestMetrics> last_m;

    mutable std::mutex telem_mu;
    struct Sensors {
        basalt::platform::DynLib lib = basalt::platform::DynLib::open_nvml();
        nvmlDevice_t device = nullptr;
        bool initialized = false;
        int ordinal = -1;
        ~Sensors() {
            if (initialized)
                if (auto shutdown = lib.sym<decltype(&nvmlShutdown)>("nvmlShutdown")) shutdown();
        }
        void bind(int gpu) {
            device = nullptr;
            ordinal = gpu;
            if (!lib) return;
            auto init = lib.sym<decltype(&nvmlInit_v2)>("nvmlInit_v2");
            auto lookup = lib.sym<decltype(&nvmlDeviceGetHandleByPciBusId_v2)>("nvmlDeviceGetHandleByPciBusId_v2");
            if (!init || !lookup || (!initialized && init() != NVML_SUCCESS)) return;
            initialized = true;
            char pci[32]{};
            if (cudaDeviceGetPCIBusId(pci, sizeof(pci), gpu) == cudaSuccess &&
                lookup(pci, &device) != NVML_SUCCESS) device = nullptr;
        }
        bool memory(EngineTelemetry& out) {
            if (!device) return false;
            auto read = lib.sym<decltype(&nvmlDeviceGetMemoryInfo)>("nvmlDeviceGetMemoryInfo");
            nvmlMemory_t info{};
            if (!read || read(device, &info) != NVML_SUCCESS || !info.total) return false;
            out.vram_free_mib = info.free >> 20;
            out.vram_total_mib = info.total >> 20;
            out.vram_used_mib = out.vram_total_mib - out.vram_free_mib;
            return true;
        }
        void sample(EngineTelemetry& out) {
            if (!device) return;
            unsigned value = 0;
            nvmlUtilization_t usage{};
            auto power = lib.sym<decltype(&nvmlDeviceGetPowerUsage)>("nvmlDeviceGetPowerUsage");
            auto temp = lib.sym<decltype(&nvmlDeviceGetTemperature)>("nvmlDeviceGetTemperature");
            auto util = lib.sym<decltype(&nvmlDeviceGetUtilizationRates)>("nvmlDeviceGetUtilizationRates");
            auto clock = lib.sym<decltype(&nvmlDeviceGetClockInfo)>("nvmlDeviceGetClockInfo");
            if (power && power(device, &value) == NVML_SUCCESS) out.power_mw = value;
            if (temp && temp(device, NVML_TEMPERATURE_GPU, &value) == NVML_SUCCESS) out.temperature_c = value;
            if (util && util(device, &usage) == NVML_SUCCESS) out.utilization_pct = usage.gpu;
            if (clock && clock(device, NVML_CLOCK_SM, &value) == NVML_SUCCESS) out.sm_mhz = value;
        }
    } sensors;
    EngineTelemetry telem;

    void refresh_session_telemetry(basalt::model::ModelSession& sess) {
        int64_t kv_b = 0, kv_unmapped_b = 0;
        for (const auto& c : sess.kv_by_card()) kv_b += static_cast<int64_t>(c.bytes);
        for (const auto& c : sess.kv_unmapped_by_card()) kv_unmapped_b += static_cast<int64_t>(c.bytes);
        const std::string pool_line = sess.kv_pool_line();

        int64_t map_tot = 0;
        std::vector<uint8_t> homes;
        std::vector<uint32_t> routed;
        bool is_exp = sess.expert_map(map_tot, homes, routed);
        if (!is_exp) {
            sess.weight_map(map_tot, homes, routed);
        }

        size_t free_b = 0, total_b = 0;
        cudaMemGetInfo(&free_b, &total_b);

        std::lock_guard<std::mutex> tlk(telem_mu);
        telem.kv_vram_mib = kv_b / (1024LL * 1024LL);
        telem.kv_unmapped_mib = kv_unmapped_b / (1024LL * 1024LL);
        telem.kv_pool_line = pool_line;
        telem.context_used = static_cast<int64_t>(session_tokens.size());
        if (total_b > 0) {
            telem.vram_free_mib = static_cast<int64_t>(free_b / (1024ULL * 1024ULL));
            telem.vram_total_mib = static_cast<int64_t>(total_b / (1024ULL * 1024ULL));
            telem.vram_used_mib = telem.vram_total_mib - telem.vram_free_mib;
        }
        if (!homes.empty()) {
            telem.map_total_bytes = map_tot;
            telem.map_is_experts = is_exp;
            telem.map_homes = std::move(homes);
        }
    }

    bool save_checkpoint(basalt::model::ModelSession& sess, const std::vector<int32_t>& prompt_tokens, size_t cp_pos) {
        if (sess.running_bytes() == 0 || cp_pos == 0 || cp_pos > prompt_tokens.size()) return false;
        basalt::core::RunningState rs;
        if (!sess.running_state(static_cast<int64_t>(cp_pos), /*save=*/true, rs).ok()) return false;
        const size_t total = rs.bytes();
        if (total == 0) return false;
        std::vector<uint8_t> buf(total);
        if (!rs.head.empty()) std::memcpy(buf.data(), rs.head.data(), rs.head.size());
        std::string cerr;
        if (!basalt::core::running_copy_out(rs, buf.data(), cerr)) return false;

        // Replace existing checkpoint at same length or keep at most 4 (drop oldest)
        for (auto& cp : checkpoints) {
            if (cp.tokens.size() == cp_pos) {
                cp.tokens.assign(prompt_tokens.begin(), prompt_tokens.begin() + static_cast<ptrdiff_t>(cp_pos));
                cp.bytes = std::move(buf);
                return true;
            }
        }
        if (checkpoints.size() >= 4) checkpoints.erase(checkpoints.begin());
        PrefixCheckpoint cp;
        cp.tokens.assign(prompt_tokens.begin(), prompt_tokens.begin() + static_cast<ptrdiff_t>(cp_pos));
        cp.bytes = std::move(buf);
        checkpoints.push_back(std::move(cp));
        return true;
    }

    size_t try_restore_checkpoint(basalt::model::ModelSession& sess,
                                  const std::vector<int32_t>& prompt_tokens,
                                  size_t max_reuse) {
        const PrefixCheckpoint* best = nullptr;
        for (const auto& cp : checkpoints) {
            if (cp.tokens.empty() || cp.tokens.size() > max_reuse) continue;
            if (best && cp.tokens.size() <= best->tokens.size()) continue;
            if (std::equal(cp.tokens.begin(), cp.tokens.end(), prompt_tokens.begin())) {
                best = &cp;
            }
        }
        if (!best) return 0;
        const int64_t pos = static_cast<int64_t>(best->tokens.size());
        if (!sess.running_restore_begin(pos).ok()) return 0;
        basalt::core::RunningState rs;
        if (!sess.running_state(pos, /*save=*/false, rs).ok()) return 0;
        if (rs.bytes() != best->bytes.size()) return 0;
        std::string cerr;
        if (!basalt::core::running_copy_in(rs, best->bytes.data(), cerr)) return 0;
        if (!sess.running_restored(pos, best->bytes.data()).ok()) return 0;
        return best->tokens.size();
    }

    bool is_cancelled(RequestId id) const {
        return cancelled_req_id.load(std::memory_order_acquire) == id;
    }

    double ms_since_cancel() const {
        const int64_t ns = cancel_time_ns.load(std::memory_order_acquire);
        if (ns == 0) return 0.0;
        const int64_t now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                   Clock::now().time_since_epoch())
                                   .count();
        return static_cast<double>(now_ns - ns) / 1e6;
    }

    bool setup_tokenizer(std::string& err) {
        std::vector<uint8_t> vj, mj, tj, cj;
        if (!basalt::core::read_range(model_file.range("tokenizer/vocab.json"), vj, err) ||
            !basalt::core::read_range(model_file.range("tokenizer/merges.txt"), mj, err) ||
            !basalt::core::read_range(model_file.range("tokenizer/token_type.json"), tj, err)) {
            return false;
        }

        auto pre = adapter->pretokenizer();
        if (basalt::core::read_range(model_file.range("tokenizer/tokenizer.json"), cj, err)) {
            const std::string_view json(reinterpret_cast<const char*>(cj.data()), cj.size());
            for (const auto& p : adapter->pretokenizers()) {
                if (json.find("\"pre\": \"" + std::string(p.name) + "\"") != std::string_view::npos) {
                    pre = p;
                    break;
                }
            }
        }
        err.clear();

        tokenizer = basalt::program::Tokenizer();
        tokenizer.set_pretokenize(pre.split);
        tokenizer.set_ignore_merges(pre.ignore_merges);
        tokenizer.set_sentencepiece(pre.sentencepiece);

        if (!tokenizer.load(std::string_view(reinterpret_cast<const char*>(vj.data()), vj.size()),
                            std::string_view(reinterpret_cast<const char*>(mj.data()), mj.size()),
                            std::string_view(reinterpret_cast<const char*>(tj.data()), tj.size()),
                            err)) {
            return false;
        }

        stop_ids.clear();
        auto add_stop_str = [&](const std::string& s) {
            if (s.empty()) return;
            std::vector<int32_t> ids;
            std::string e;
            if (tokenizer.encode(s, /*parse_special=*/true, {}, {}, ids, e) && ids.size() == 1) {
                stop_ids.insert(ids[0]);
            }
        };
        const auto tn = adapter->token_names();
        for (const std::string& s : tn.eos) add_stop_str(s);
        for (const char* extra : {"<turn|>", "<eos>", "<|tool_response>", "<|im_end|>", "<|endoftext|>"}) add_stop_str(extra);

        im_end_id = -1;
        {
            std::vector<int32_t> ids;
            std::string e;
            if (tokenizer.encode("<|im_end|>", /*parse_special=*/true, {}, {}, ids, e) && ids.size() == 1) {
                im_end_id = ids[0];
            }
        }
        image_pad_id = -1;
        if (!tn.image_pad.empty()) {
            std::vector<int32_t> ids;
            std::string e;
            if (tokenizer.encode(tn.image_pad, /*parse_special=*/true, {}, {}, ids, e) && ids.size() == 1) {
                image_pad_id = ids[0];
            }
        }

        // Build PackVocab for Basalt grammar::Guard
        n_vocab = tokenizer.vocab_size();
        basalt::program::grammar::set_reply_form(adapter->reply_form(model_file));
        basalt::program::grammar::set_tool_form(adapter->tool_form(model_file));
        std::vector<int32_t> end_ids(stop_ids.begin(), stop_ids.end());
        std::string gerr;
        if (!basalt::program::grammar::vocab_from_pack(
                std::string_view(reinterpret_cast<const char*>(vj.data()), vj.size()),
                std::string_view(reinterpret_cast<const char*>(tj.data()), tj.size()),
                n_vocab, end_ids, pack_vocab, gerr)) {
            pack_vocab = {};
        }
        return true;
    }
};

BasaltLocalBackend::BasaltLocalBackend() : impl_(std::make_unique<Impl>()) {}

BasaltLocalBackend::~BasaltLocalBackend() {
    unload_model();
}

BackendStatus BasaltLocalBackend::load_model(const ModelConfig& cfg) {
    std::lock_guard<std::mutex> lk(impl_->op_mu);
    ensure_builtin_models_registered();

    impl_->q4.stop();
    // Unload previous model if any
    if (impl_->loaded) {
        if (!impl_->started.sessions.empty()) {
            impl_->started.sessions[0]->end_serving();
        }
        impl_->started.sessions.clear();
        impl_->started.model.reset();
        impl_->model_file = basalt::core::ModelFile();
        impl_->adapter = nullptr;
        impl_->session_tokens.clear();
        impl_->checkpoints.clear();
        impl_->loaded = false;
    }

    {
        std::lock_guard lock(impl_->telem_mu);
        impl_->telem = EngineTelemetry{};
    }
    impl_->device_lease.reset();

    std::string err;
    if (!impl_->model_file.open(cfg.model_path, err)) {
        return BackendStatus::fail("open pack failed: " + err);
    }
    if (!impl_->model_file.load_meta(err)) {
        return BackendStatus::fail("load_meta failed: " + err);
    }
    if (!impl_->model_file.register_gguf_view(err)) {
        return BackendStatus::fail("register_gguf_view failed: " + err);
    }

    basalt::GgufFile gguf(cfg.model_path);

    impl_->adapter = basalt::model::adapter_for(gguf, err);
    if (!impl_->adapter) {
        return BackendStatus::fail("adapter_for failed: " + err);
    }

    // Select dialect by architecture
    const std::string arch = impl_->adapter->arch();
    const bool is_qwen35 = (arch == "qwen35" || arch == "qwen35moe");
    const bool qwen4 = arch == "qwen4exp";
    if (arch == "gemma4") {
        impl_->dialect = std::make_unique<Gemma4Dialect>();
    } else if (is_qwen35 || qwen4) {
        impl_->dialect = std::make_unique<Qwen35Dialect>(qwen4);
    } else {
        return BackendStatus::fail("Unsupported chat protocol: " + arch);
    }

    auto lease = DeviceLease::acquire(qwen4);
    if (!lease) return BackendStatus::fail("Unload the other backend before starting Qwen4 or switching models.");
    if (!impl_->setup_tokenizer(err)) {
        return BackendStatus::fail("setup_tokenizer failed: " + err);
    }

    if (cudaSetDevice(cfg.gpu_device) != cudaSuccess) {
        return BackendStatus::fail("cudaSetDevice failed for device " + std::to_string(cfg.gpu_device));
    }

    // Build LoadRequest for single GPU
    cudaDeviceProp prop{};
    if (cudaGetDeviceProperties(&prop, cfg.gpu_device) != cudaSuccess) {
        return BackendStatus::fail("cudaGetDeviceProperties failed");
    }
    size_t free_b = 0, total_b = 0;
    if (cudaMemGetInfo(&free_b, &total_b) != cudaSuccess) {
        return BackendStatus::fail("cudaMemGetInfo failed");
    }

    basalt::model::LoadRequest lreq;
    lreq.paths = {cfg.model_path};
    lreq.max_context = cfg.max_context;
    lreq.sessions = 1;
    const bool has_mmproj = !impl_->model_file.range("vision/mmproj").empty();
    lreq.vision = cfg.enable_vision && has_mmproj && impl_->image_pad_id >= 0;
    impl_->vision_enabled = lreq.vision;
    // Qwen 3.5 supports int8/fp16/nvfp4 KV (not fp8); map default fp8 -> int8 automatically.
    lreq.kv = ((is_qwen35 || qwen4) && (cfg.kv_format.empty() || cfg.kv_format == "fp8"))
                  ? std::string("int8")
                  : cfg.kv_format;
    lreq.kv_floor = cfg.kv_pool_full ? basalt::core::kKvFloorFull : 0;
    lreq.vram_reserve_mib = cfg.vram_reserve_mib;
    lreq.vram_reserve_given = true;
    lreq.spec = cfg.spec;
    lreq.draft = cfg.spec >= 2;

    basalt::model::GpuCards::Card card;
    card.device = cfg.gpu_device;
    card.index = cfg.gpu_device;
    card.free = static_cast<uint64_t>(free_b);
    card.label = "GPU " + std::to_string(cfg.gpu_device) + " (" + std::string(prop.name) + ")";
    card.info.token = std::to_string(cfg.gpu_device);
    card.info.smi = cfg.gpu_device;
    card.info.name = prop.name;
    card.info.cc_major = prop.major;
    card.info.cc_minor = prop.minor;
    card.info.vram = static_cast<uint64_t>(total_b);
    lreq.gpus.cards.push_back(card);
    lreq.gpus.mode = basalt::program::GpuMode::One;

    if (qwen4) {
        auto why = impl_->q4.start(*impl_->adapter, lreq, impl_->image_pad_id);
        if (!why.empty()) return BackendStatus::fail(why);
        impl_->context_capacity = impl_->q4.capacity();
    } else {
        const basalt::model::Result res = impl_->adapter->start(lreq, impl_->started);
        if (!res.ok() || impl_->started.sessions.empty()) {
            return BackendStatus::fail("adapter->start failed: " + res.message);
        }

        const basalt::model::Result prep = impl_->started.sessions[0]->prepare();
        if (!prep.ok()) {
            return BackendStatus::fail("session->prepare failed: " + prep.message);
        }

        impl_->context_capacity = impl_->started.model->context() > 0
                                      ? impl_->started.model->context()
                                      : cfg.max_context;
    }
    impl_->device_lease = std::move(lease);
    impl_->cfg = cfg;
    impl_->session_tokens.clear();
    impl_->checkpoints.clear();
    impl_->loaded = true;
    {
        std::lock_guard<std::mutex> tlk(impl_->telem_mu);
        impl_->telem = EngineTelemetry{};
        impl_->telem.loaded = true;
        impl_->telem.arch = arch;
        impl_->telem.gpu_name = prop.name;
        impl_->sensors.bind(cfg.gpu_device);
        impl_->telem.kv_format = lreq.kv;
        impl_->telem.context_capacity = impl_->context_capacity;
        impl_->telem.spec_window = qwen4 ? cfg.spec : impl_->started.sessions[0]->max_window();
    }
    if (qwen4) impl_->q4.invoke([&] { impl_->refresh_session_telemetry(impl_->q4.session()); });
    else impl_->refresh_session_telemetry(*impl_->started.sessions[0]);
    return BackendStatus::success();
}

void BasaltLocalBackend::unload_model() {
    std::lock_guard<std::mutex> lk(impl_->op_mu);
    impl_->q4.stop();
    if (!impl_->loaded) return;
    if (!impl_->started.sessions.empty()) {
        impl_->started.sessions[0]->end_serving();
    }
    impl_->started.sessions.clear();
    impl_->started.model.reset();
    impl_->model_file = basalt::core::ModelFile();
    impl_->adapter = nullptr;
    impl_->session_tokens.clear();
    impl_->checkpoints.clear();
    impl_->vision_enabled = false;
    impl_->loaded = false;
    {
        std::lock_guard<std::mutex> tlk(impl_->telem_mu);
        impl_->telem = EngineTelemetry{};
    }
    impl_->device_lease.reset();
}

bool BasaltLocalBackend::is_loaded() const {
    std::lock_guard<std::mutex> lk(impl_->op_mu);
    return impl_->loaded;
}

void BasaltLocalBackend::reset_session() {
    std::lock_guard<std::mutex> lk(impl_->op_mu);
    impl_->session_tokens.clear();
    impl_->checkpoints.clear();
    if (impl_->q4.active()) {
        impl_->q4.invoke([&] {
            auto& sess = impl_->q4.session();
            sess.prefill_from(0, false);
            sess.between_requests();
            impl_->refresh_session_telemetry(sess);
        });
    } else if (impl_->loaded && !impl_->started.sessions.empty()) {
        impl_->started.sessions[0]->prefill_from(0, false);
        impl_->started.sessions[0]->between_requests();
        impl_->refresh_session_telemetry(*impl_->started.sessions[0]);
    }
}

BackendCapabilities BasaltLocalBackend::get_capabilities() const {
    std::lock_guard<std::mutex> lk(impl_->op_mu);
    BackendCapabilities c;
    c.supports_prefix_cache = true;
    c.supports_grammar = true;
    c.supports_cancel_before_first_token = true;
    c.supports_thinking_channel = true;
    c.supports_vram_metrics = true;
    c.supports_vision = impl_->loaded && impl_->vision_enabled;
    return c;
}

int64_t BasaltLocalBackend::get_context_capacity() const {
    std::lock_guard<std::mutex> lk(impl_->op_mu);
    return impl_->context_capacity;
}

bool BasaltLocalBackend::encode_prompt_tokens(const std::vector<Message>& messages,
                                              const std::vector<ToolSchema>& tools,
                                              bool enable_thinking,
                                              std::vector<int32_t>& out_tokens,
                                              std::string& out_rendered,
                                              std::string& err) const {
    std::lock_guard<std::mutex> lk(impl_->op_mu);
    if (!impl_->loaded || !impl_->dialect) {
        err = "model not loaded";
        return false;
    }
    out_rendered = impl_->dialect->render_prompt(messages, tools, enable_thinking);
    out_tokens.clear();
    return impl_->tokenizer.encode(out_rendered, /*parse_special=*/true, {}, {}, out_tokens, err);
}

std::optional<int64_t> BasaltLocalBackend::count_tokens(const std::vector<Message>& messages,
                                                        const std::vector<ToolSchema>& tools,
                                                        bool enable_thinking) const {
    std::vector<int32_t> toks;
    std::string rendered, err;
    if (!encode_prompt_tokens(messages, tools, enable_thinking, toks, rendered, err)) {
        return std::nullopt;
    }
    return static_cast<int64_t>(toks.size());
}

void BasaltLocalBackend::cancel(RequestId request_id) {
    const int64_t now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                               Clock::now().time_since_epoch())
                               .count();
    impl_->cancel_time_ns.store(now_ns, std::memory_order_release);
    impl_->cancelled_req_id.store(request_id, std::memory_order_release);
}

std::optional<RequestMetrics> BasaltLocalBackend::last_metrics() const {
    std::lock_guard<std::mutex> lk(impl_->op_mu);
    return impl_->last_m;
}

std::optional<EngineTelemetry> BasaltLocalBackend::get_telemetry() const {
    std::lock_guard<std::mutex> tlk(impl_->telem_mu);
    EngineTelemetry out = impl_->telem;
    if (!out.loaded) return out;
    impl_->sensors.sample(out);
    if (impl_->sensors.memory(out) || out.arch == "qwen4exp") return out;
    int current = -1;
    if (cudaGetDevice(&current) != cudaSuccess || current != impl_->sensors.ordinal) return out;
    size_t free_b = 0, total_b = 0;
    if (cudaMemGetInfo(&free_b, &total_b) == cudaSuccess && total_b > 0) {
        out.vram_free_mib = static_cast<int64_t>(free_b / (1024ULL * 1024ULL));
        out.vram_total_mib = static_cast<int64_t>(total_b / (1024ULL * 1024ULL));
        out.vram_used_mib = out.vram_total_mib - out.vram_free_mib;
    }
    return out;
}

BackendStatus BasaltLocalBackend::generate_stream(RequestId request_id,
                                                  const std::vector<Message>& messages,
                                                  const std::vector<ToolSchema>& tools,
                                                  const SamplingParams& sampling,
                                                  StreamCallback on_event,
                                                  RequestMetrics* out_metrics) {
    std::lock_guard<std::mutex> lk(impl_->op_mu);
    return impl_->q4.invoke([&] {
        return generate_locked(request_id, messages, tools, sampling, std::move(on_event), out_metrics);
    });
}

BackendStatus BasaltLocalBackend::generate_locked(RequestId request_id,
                                                  const std::vector<Message>& messages,
                                                  const std::vector<ToolSchema>& tools,
                                                  const SamplingParams& sampling,
                                                  StreamCallback on_event,
                                                  RequestMetrics* out_metrics) {
    if (!impl_->loaded || (impl_->started.sessions.empty() && !impl_->q4.active())) {
        return BackendStatus::fail("model not loaded");
    }

    impl_->active_req_id.store(request_id, std::memory_order_release);
    // Do not clear cancelled_req_id if the caller already cancelled this request_id before entering
    if (impl_->cancelled_req_id.load(std::memory_order_acquire) != request_id) {
        impl_->cancel_time_ns.store(0, std::memory_order_release);
    }

    const auto t0 = Clock::now();
    RequestMetrics m;
    m.request_id = request_id;
    sample_vram(m.vram_used_mib, m.vram_free_min_mib);

    auto emit_terminal = [&](StreamEventKind kind, const std::string& reason, const std::string& err_msg = {}) {
        StreamEvent ev;
        ev.request_id = request_id;
        ev.kind = kind;
        ev.finish_reason = reason;
        ev.error_message = err_msg;
        if (on_event) on_event(ev);
    };

    // 1. Render and tokenize prompt (+ optional multimodal image encoding)
    std::vector<const ImageInput*> raw_images;
    for (const Message& msg : messages) {
        for (const ImageInput& img : msg.images) {
            if (!img.bytes.empty()) raw_images.push_back(&img);
        }
    }

    const std::string rendered = impl_->dialect->render_prompt(messages, tools, sampling.enable_thinking);
    std::vector<int32_t> prompt_tokens;
    std::string err;
    if (!impl_->tokenizer.encode(rendered, /*parse_special=*/true, {}, {}, prompt_tokens, err)) {
        emit_terminal(StreamEventKind::Error, "error", "tokenize failed: " + err);
        return BackendStatus::fail("tokenize failed: " + err);
    }
    if (prompt_tokens.empty()) {
        emit_terminal(StreamEventKind::Error, "error", "empty prompt");
        return BackendStatus::fail("empty prompt");
    }

    auto& sess = impl_->q4.active() ? impl_->q4.session() : *impl_->started.sessions[0];

    struct EncodedImageBlock {
        size_t start_pos = 0;
        basalt::model::ImageEncoding enc;
    };
    std::vector<EncodedImageBlock> image_blocks;
    if (!raw_images.empty()) {
        if (!impl_->vision_enabled || impl_->image_pad_id < 0) {
            const std::string why = impl_->model_file.range("vision/mmproj").empty()
                ? "This .basalt pack is text-only (missing vision/mmproj). Choose a vision pack such as Qwen3.5 or Qwen4."
                : !impl_->cfg.enable_vision ? "Vision is disabled for this model."
                : "This tokenizer has no image placeholder token.";
            emit_terminal(StreamEventKind::Error, "error", why);
            return BackendStatus::fail(why);
        }
        if (std::count(prompt_tokens.begin(), prompt_tokens.end(), impl_->image_pad_id) !=
            static_cast<ptrdiff_t>(raw_images.size())) {
            const std::string why = "Image markers do not match attached images.";
            emit_terminal(StreamEventKind::Error, "error", why);
            return BackendStatus::fail(why);
        }
        sess.images_begin({{0, true}});
        for (const ImageInput* img : raw_images) {
            EncodedImageBlock blk;
            const basalt::model::Result er = sess.encode_image(
                img->bytes.data(), img->bytes.size(), blk.enc.rows, blk.enc.n_rows, blk.enc.grid);
            if (!er.ok() || blk.enc.n_rows <= 0) {
                sess.images_done();
                emit_terminal(StreamEventKind::Error, "error", "encode_image failed: " + er.message);
                return BackendStatus::fail("encode_image failed: " + er.message);
            }
            image_blocks.push_back(std::move(blk));
        }
        sess.images_done();

        // Expand each single image_pad_id marker into enc.n_rows image_pad_id positions
        std::vector<int32_t> expanded;
        expanded.reserve(prompt_tokens.size() + image_blocks.size() * 256);
        size_t img_idx = 0;
        for (int32_t tok : prompt_tokens) {
            if (tok == impl_->image_pad_id && img_idx < image_blocks.size()) {
                image_blocks[img_idx].start_pos = expanded.size();
                expanded.insert(expanded.end(), static_cast<size_t>(image_blocks[img_idx].enc.n_rows), impl_->image_pad_id);
                ++img_idx;
            } else {
                expanded.push_back(tok);
            }
        }
        prompt_tokens = std::move(expanded);
    }

    if (static_cast<int64_t>(prompt_tokens.size()) + 1 >= impl_->context_capacity) {
        emit_terminal(StreamEventKind::Error, "error", "prompt exceeds context capacity");
        return BackendStatus::fail("prompt exceeds context capacity");
    }

    m.prompt_tokens = static_cast<int64_t>(prompt_tokens.size());

    // 2. Prefix reuse calculation (keep at least 1 token for the final decode_window that draws token 0)
    const bool has_running_state = sess.running_bytes() > 0;
    size_t reuse = 0;
    const size_t max_reuse = std::min(impl_->session_tokens.size(), prompt_tokens.size() - 1);
    if (!image_blocks.empty()) {
        // Multimodal turns prefill cleanly from 0 so image embeddings always land in exact positions
        reuse = 0;
    } else if (has_running_state) {
        // Hybrid recurrent/GDN models cannot rewind recurrent state arbitrarily; restore the longest saved checkpoint.
        reuse = impl_->try_restore_checkpoint(sess, prompt_tokens, prompt_tokens.size() - 1);
    } else {
        while (reuse < max_reuse && impl_->session_tokens[reuse] == prompt_tokens[reuse]) {
            ++reuse;
        }
    }
    m.reused_prompt_tokens = static_cast<int64_t>(reuse);

    sess.prefill_from(static_cast<int64_t>(reuse), !image_blocks.empty());

    // 3. Prefill chunks (supports cancel before first token via PrefillRequest::stop)
    int64_t pos = static_cast<int64_t>(reuse);
    const size_t n_pre = prompt_tokens.size() - 1;
    bool cancelled = impl_->is_cancelled(request_id);

    // For recurrent/GDN models, pick a turn-boundary checkpoint position right after the last `<|im_end|>\n`
    // (before the assistant generation header) so the next turn reuses 90-98% of the prompt prefix.
    size_t target_cp_pos = 0;
    if (has_running_state && impl_->im_end_id >= 0 && n_pre > reuse) {
        for (size_t i = n_pre; i > reuse; --i) {
            if (prompt_tokens[i - 1] == impl_->im_end_id) {
                target_cp_pos = std::min(i + 1, n_pre);
                break;
            }
        }
    }

    if (!cancelled && n_pre > reuse) {
        const auto t_pre0 = Clock::now();
        {
            std::lock_guard<std::mutex> tlk(impl_->telem_mu);
            impl_->telem.is_prefilling = true;
            impl_->telem.is_decoding = false;
        }
        // Chunk prefill into ~512-token slices (interleaving encoded image blocks at their exact positions)
        constexpr size_t kSlice = 512;
        size_t done = reuse;
        size_t next_img = 0;
        while (done < n_pre) {
            if (impl_->is_cancelled(request_id)) {
                cancelled = true;
                break;
            }
            if (next_img < image_blocks.size() && done == image_blocks[next_img].start_pos) {
                const auto& blk = image_blocks[next_img];
                basalt::model::PrefillCallbacks pcb;
                pcb.stop = [this, request_id]() { return impl_->is_cancelled(request_id); };
                const basalt::model::Result r =
                    sess.prefill_embeddings(blk.enc.rows.data(), blk.enc.n_rows, pos, blk.enc.grid, pcb);
                sample_vram(m.vram_used_mib, m.vram_free_min_mib);
                if (impl_->is_cancelled(request_id)) {
                    cancelled = true;
                    break;
                }
                if (!r.ok()) {
                    sess.end_prompt();
                    sess.between_requests();
                    impl_->session_tokens.clear();
                    {
                        std::lock_guard<std::mutex> tlk(impl_->telem_mu);
                        impl_->telem.is_prefilling = false;
                    }
                    emit_terminal(StreamEventKind::Error, "error", "prefill_embeddings failed: " + r.message);
                    return BackendStatus::fail("prefill_embeddings failed: " + r.message);
                }
                done += static_cast<size_t>(blk.enc.n_rows);
                pos += static_cast<int64_t>(blk.enc.n_rows);
                ++next_img;
                continue;
            }
            size_t slice_n = std::min(kSlice, n_pre - done);
            if (next_img < image_blocks.size() && done + slice_n > image_blocks[next_img].start_pos) {
                slice_n = image_blocks[next_img].start_pos - done;
            }
            if (target_cp_pos > done && done + slice_n > target_cp_pos) {
                slice_n = target_cp_pos - done;
            }
            basalt::model::PrefillRequest pr;
            pr.tokens = prompt_tokens.data() + done;
            pr.n_tokens = static_cast<int>(slice_n);
            pr.pos = pos;
            pr.rows_after = static_cast<int64_t>(prompt_tokens.size() - 1 - (done + slice_n));
            pr.total_tokens = static_cast<int>(n_pre - reuse);
            pr.more = (done + slice_n) < n_pre;
            pr.stop = [this, request_id]() { return impl_->is_cancelled(request_id); };

            const basalt::model::Result r = sess.prefill_chunk(pr);
            sample_vram(m.vram_used_mib, m.vram_free_min_mib);
            if (impl_->is_cancelled(request_id)) {
                cancelled = true;
                break;
            }
            if (!r.ok()) {
                const cudaError_t ce = cudaPeekAtLastError();
                std::string detail = "prefill_chunk failed: " + r.message;
                if (ce != cudaSuccess) {
                    detail += " [CUDA: ";
                    detail += cudaGetErrorName(ce);
                    detail += " - ";
                    detail += cudaGetErrorString(ce);
                    detail += "]";
                }
                sess.end_prompt();
                sess.between_requests();
                impl_->session_tokens.clear();
                {
                    std::lock_guard<std::mutex> tlk(impl_->telem_mu);
                    impl_->telem.is_prefilling = false;
                }
                emit_terminal(StreamEventKind::Error, "error", detail);
                return BackendStatus::fail(detail);
            }
            done += slice_n;
            pos += static_cast<int64_t>(slice_n);
            if (target_cp_pos != 0 && done == target_cp_pos) {
                impl_->save_checkpoint(sess, prompt_tokens, target_cp_pos);
            }
            const double pre_ms = elapsed_ms(t_pre0);
            if (pre_ms > 0.0) {
                std::lock_guard<std::mutex> tlk(impl_->telem_mu);
                impl_->telem.context_used = pos;
                impl_->telem.live_prefill_tps = static_cast<double>(done - reuse) * 1000.0 / pre_ms;
            }
        }
        sess.end_prompt();
        {
            std::lock_guard<std::mutex> tlk(impl_->telem_mu);
            impl_->telem.is_prefilling = false;
        }

        // Update session_tokens to what was actually committed during prefill
        impl_->session_tokens.assign(prompt_tokens.begin(), prompt_tokens.begin() + static_cast<ptrdiff_t>(done));
    }

    if (cancelled) {
        sess.between_requests();
        m.cancel_to_last_token_ms = 0.0;
        m.cancel_to_done_ms = impl_->ms_since_cancel();
        m.total_ms = elapsed_ms(t0);
        emit_terminal(StreamEventKind::Cancelled, "cancelled");
        impl_->last_m = m;
        if (out_metrics) *out_metrics = m;
        impl_->active_req_id.store(0, std::memory_order_release);
        return BackendStatus::success();
    }

    // 4. Sampling & optional grammar::Guard setup
    basalt::kernels::SamplerParams sp;
    sp.temperature = sampling.temperature;
    sp.top_p = sampling.top_p;
    sp.top_k = sampling.top_k;
    if (sampling.seed != 0) sp.seed = sampling.seed;

    std::unique_ptr<basalt::program::grammar::Guard> guard;
    std::string active_grammar_json;
    if (sampling.basalt_grammar_json.has_value() && !sampling.basalt_grammar_json->empty()) {
        active_grammar_json = *sampling.basalt_grammar_json;
    } else if (sampling.grammar_json_schema.has_value() && !sampling.grammar_json_schema->empty()) {
        active_grammar_json = "{\"kind\":\"json_schema\",\"schema\":" + *sampling.grammar_json_schema +
                              ",\"think\":" + (sampling.enable_thinking ? "true" : "false") + "}";
    }
    if (!active_grammar_json.empty()) {
        if (!impl_->pack_vocab.vocab) {
            sess.between_requests();
            emit_terminal(StreamEventKind::Error, "error", "grammar requested but PackVocab not loaded");
            return BackendStatus::fail("grammar requested but PackVocab not loaded");
        }
        guard = std::make_unique<basalt::program::grammar::Guard>(impl_->pack_vocab);
        std::vector<int64_t> prompt64(prompt_tokens.begin(), prompt_tokens.end());
        std::string gerr;
        if (!guard->begin(active_grammar_json, prompt64.data(), prompt64.size(), gerr)) {
            sess.between_requests();
            emit_terminal(StreamEventKind::Error, "error", "grammar::Guard::begin failed: " + gerr);
            return BackendStatus::fail("grammar::Guard::begin failed: " + gerr);
        }
        if (!guard->on()) {
            guard.reset();
        }
    }

    auto grammar_redraw_row = [&](int row, int32_t& tok) -> bool {
        if (!guard) return true;
        auto draw_fn = [&](const uint32_t* allow_mask, size_t /*n_words*/, int32_t& out_tok) -> bool {
            return sess.resample_row(row, allow_mask, nullptr, out_tok).ok();
        };
        auto logits_fn = [&](std::vector<float>& logits) -> bool {
            logits.resize(impl_->n_vocab);
            return sess.copy_logits(row, logits.data()).ok();
        };
        const auto rr = guard->redraw({}, draw_fn, logits_fn, tok);
        return rr == basalt::program::grammar::Redraw::drawn || rr == basalt::program::grammar::Redraw::fallback;
    };

    // 5. Decode last prompt token to draw first generated token
    int32_t next_tok = -1;
    {
        basalt::model::DecodeRequest dr;
        dr.tokens = prompt_tokens.data() + n_pre;
        dr.n_tokens = 1;
        dr.pos = pos;
        dr.next_token = &next_tok;
        dr.sampling = &sp;
        const basalt::model::Result r = sess.decode_window(dr);
        sample_vram(m.vram_used_mib, m.vram_free_min_mib);
        if (!r.ok()) {
            sess.between_requests();
            impl_->session_tokens.clear();
            emit_terminal(StreamEventKind::Error, "error", "initial decode_window failed: " + r.message);
            return BackendStatus::fail("initial decode_window failed: " + r.message);
        }
        if (guard && guard->scan(&next_tok, 1, 0) == 0) {
            if (!grammar_redraw_row(0, next_tok)) {
                next_tok = -1;
            }
        }
        if (impl_->q4.active()) {
            auto* slot = &sess;
            int one = 1;
            auto commit = sess.decode_kept(&slot, &one, 1);
            if (!commit.ok()) {
                sess.between_requests();
                impl_->session_tokens.clear();
                emit_terminal(StreamEventKind::Error, "error", commit.message);
                return BackendStatus::fail(commit.message);
            }
        }
        ++pos;
        impl_->session_tokens = prompt_tokens;
    }

    // 6. Token generation loop (supports both spec=0 single-token and spec>1 neural drafter windows)
    impl_->dialect->reset_parser(request_id, sampling.enable_thinking);
    std::vector<StreamEvent> events;
    std::string finish_reason = "length";
    const auto t_gen0 = Clock::now();
    std::optional<double> last_tok_after_cancel_ms;
    bool stop_hit = false;
    int64_t req_drafts_offered = 0;
    int64_t req_drafts_accepted = 0;
    int64_t req_draft_windows = 0;
    {
        std::lock_guard<std::mutex> tlk(impl_->telem_mu);
        impl_->telem.is_prefilling = false;
        impl_->telem.is_decoding = true;
        impl_->telem.drafts_offered = 0;
        impl_->telem.drafts_accepted = 0;
        impl_->telem.avg_draft_len = 0.0;
    }

    auto process_generated_token = [&](int32_t tok) -> bool {
        if (impl_->is_cancelled(request_id)) {
            cancelled = true;
            return false;
        }
        if (tok < 0 || impl_->stop_ids.count(tok) > 0) {
            finish_reason = "stop";
            stop_hit = true;
            return false;
        }
        if (m.generated_tokens >= sampling.max_tokens) {
            finish_reason = "length";
            stop_hit = true;
            return false;
        }

        ++m.generated_tokens;
        if (!m.ttft_first_generated_ms.has_value()) {
            m.ttft_first_generated_ms = elapsed_ms(t0);
        }

        const std::string& piece = impl_->tokenizer.token_bytes(tok);
        events.clear();
        impl_->dialect->feed(piece, events);

        bool callback_stop = false;
        for (const StreamEvent& ev : events) {
            if (ev.kind == StreamEventKind::ReasoningDelta) {
                ++m.reasoning_tokens;
            } else if (ev.kind == StreamEventKind::ContentDelta || ev.kind == StreamEventKind::ToolCallComplete) {
                ++m.visible_tokens;
                if (!m.ttft_first_visible_ms.has_value()) {
                    m.ttft_first_visible_ms = elapsed_ms(t0);
                }
            }
            if (on_event && !on_event(ev)) {
                cancel(request_id);
                callback_stop = true;
                break;
            }
        }
        if (impl_->is_cancelled(request_id) || callback_stop) {
            last_tok_after_cancel_ms = impl_->ms_since_cancel();
            cancelled = true;
            return false;
        }
        if (sampling.max_thinking_tokens > 0 && m.reasoning_tokens >= sampling.max_thinking_tokens && m.visible_tokens == 0) {
            finish_reason = "thinking_cap";
            stop_hit = true;
            return false;
        }
        return true;
    };

    const int cap = std::max(1, sess.max_window());
    std::vector<int32_t> drafts(static_cast<size_t>(std::max(1, cap - 1)));
    std::vector<float> conf(static_cast<size_t>(std::max(1, cap - 1)));
    std::vector<int32_t> window(static_cast<size_t>(cap));
    std::vector<int32_t> rows(static_cast<size_t>(cap));

    // Emit the first token drawn from the last prompt position
    if (sampling.max_tokens > 0) {
        process_generated_token(next_tok);
    }

    while (!cancelled && !stop_hit && m.generated_tokens < sampling.max_tokens) {
        if (pos + 1 >= impl_->context_capacity) {
            finish_reason = "length";
            break;
        }

        const int room = static_cast<int>(std::min<int64_t>(cap, impl_->context_capacity - pos));
        int n_draft = 0;
        if (room > 1 && cap > 1) {
            basalt::model::Result dres = sess.draft_begin(next_tok, pos, room - 1);
            if (dres.ok()) {
                dres = sess.draft_end(drafts.data(), conf.data(), room - 1, n_draft, {});
            }
            if (!dres.ok() && dres.status != basalt::model::Status::NotImplemented) {
                sess.between_requests();
                emit_terminal(StreamEventKind::Error, "error", "draft failed: " + dres.message);
                return BackendStatus::fail("draft failed: " + dres.message);
            }
            if (n_draft > room - 1) n_draft = room - 1;
            if (guard && n_draft > 0) {
                const auto ref = guard->refine_drafts(drafts.data(), n_draft, room - 1);
                n_draft = ref.n;
            }
        }

        const int T = 1 + n_draft;
        window[0] = next_tok;
        for (int i = 0; i < n_draft; ++i) {
            window[static_cast<size_t>(i + 1)] = drafts[static_cast<size_t>(i)];
        }

        basalt::model::DecodeRequest dr;
        dr.tokens = window.data();
        dr.n_tokens = T;
        dr.pos = pos;
        dr.output_remaining = sampling.max_tokens - m.generated_tokens;
        sp.counter = static_cast<uint64_t>(m.generated_tokens);
        dr.sampling = &sp;
        int tree_acc = -1;
        if (T > 1) {
            dr.row_tokens = rows.data();
            dr.tree_accepted = &tree_acc;
        } else {
            dr.next_token = rows.data();
        }

        const basalt::model::Result r = sess.decode_window(dr);
        sample_vram(m.vram_used_mib, m.vram_free_min_mib);
        if (!r.ok()) {
            sess.between_requests();
            emit_terminal(StreamEventKind::Error, "error", "decode_window failed: " + r.message);
            return BackendStatus::fail("decode_window failed: " + r.message);
        }

        int a = 0;
        if (T > 1) {
            if (tree_acc >= 0) {
                a = std::min(tree_acc, T - 1);
            } else {
                while (a < T - 1 && window[static_cast<size_t>(a + 1)] == rows[static_cast<size_t>(a)]) {
                    ++a;
                }
            }
        }

        if (guard) {
            const int bad = guard->scan(rows.data(), a + 1, 0);
            if (bad >= 0) {
                int32_t redrawn = -1;
                if (grammar_redraw_row(bad, redrawn)) {
                    rows[static_cast<size_t>(bad)] = redrawn;
                    a = bad;
                } else {
                    a = bad - 1;
                    stop_hit = true;
                    finish_reason = "stop";
                }
            }
        }

        int kept = 0;
        for (int i = 0; i <= a; ++i) {
            impl_->session_tokens.push_back(window[static_cast<size_t>(i)]);
            ++kept;
            if (!process_generated_token(rows[static_cast<size_t>(i)])) {
                break;
            }
        }

        if ((T > 1 || impl_->q4.active()) && kept > 0) {
            basalt::model::ModelSession* sptr = &sess;
            auto commit = sess.decode_kept(&sptr, &kept, 1);
            if (impl_->q4.active() && !commit.ok()) {
                sess.between_requests();
                impl_->session_tokens.clear();
                emit_terminal(StreamEventKind::Error, "error", commit.message);
                return BackendStatus::fail(commit.message);
            }
        }
        if (T > 1 && kept > 0) {
            req_drafts_offered += (T - 1);
            req_drafts_accepted += std::max(0, kept - 1);
            ++req_draft_windows;
        }
        pos += kept;
        if (kept > 0) {
            next_tok = rows[static_cast<size_t>(kept - 1)];
        }
        {
            const double cur_ms = elapsed_ms(t_gen0);
            std::lock_guard<std::mutex> tlk(impl_->telem_mu);
            impl_->telem.context_used = pos;
            if (m.generated_tokens > 0 && cur_ms > 0.0) {
                impl_->telem.live_decode_tps = static_cast<double>(m.generated_tokens) * 1000.0 / cur_ms;
            }
            impl_->telem.drafts_offered = req_drafts_offered;
            impl_->telem.drafts_accepted = req_drafts_accepted;
            if (req_draft_windows > 0) {
                impl_->telem.avg_draft_len = static_cast<double>(req_drafts_offered) / static_cast<double>(req_draft_windows);
            }
        }
    }

    if (guard) {
        m.grammar_misses = guard->misses();
        m.grammar_fallbacks = guard->fallbacks();
        m.grammar_drafts_pruned = guard->drafts_pruned();
    }

    if (!cancelled) {
        events.clear();
        impl_->dialect->finish(events);
        for (const StreamEvent& ev : events) {
            if (ev.kind == StreamEventKind::ContentDelta && !m.ttft_first_visible_ms.has_value()) {
                m.ttft_first_visible_ms = elapsed_ms(t0);
            }
            if (on_event) on_event(ev);
        }
    }

    sess.between_requests();

    const double gen_ms = elapsed_ms(t_gen0);
    m.total_ms = elapsed_ms(t0);
    if (m.generated_tokens > 0 && gen_ms > 0.0) {
        m.tokens_per_sec = static_cast<double>(m.generated_tokens) * 1000.0 / gen_ms;
    }

    {
        std::lock_guard<std::mutex> tlk(impl_->telem_mu);
        impl_->telem.is_prefilling = false;
        impl_->telem.is_decoding = false;
        if (m.tokens_per_sec.has_value()) impl_->telem.live_decode_tps = *m.tokens_per_sec;
    }
    impl_->refresh_session_telemetry(sess);

    if (cancelled) {
        m.cancel_to_last_token_ms = last_tok_after_cancel_ms.value_or(0.0);
        m.cancel_to_done_ms = impl_->ms_since_cancel();
        emit_terminal(StreamEventKind::Cancelled, "cancelled");
    } else {
        emit_terminal(StreamEventKind::Finished, finish_reason);
    }

    impl_->last_m = m;
    if (out_metrics) *out_metrics = m;
    impl_->active_req_id.store(0, std::memory_order_release);
    return BackendStatus::success();
}

}  // namespace helix
