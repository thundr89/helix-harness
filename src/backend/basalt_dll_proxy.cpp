// Thin host-side proxy for helix_backend_basalt.dll.
// Keeps Helix.exe, CLIs, and tests completely free of CUDA/Basalt static linkage
// while preserving the exact helix::BasaltLocalBackend C++ interface.

#define NOMINMAX

#include "helix/basalt_c_abi.h"
#include "helix/basalt_local_backend.hpp"

#include <nlohmann/json.hpp>

#ifdef _WIN32
#include <windows.h>
#endif

#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace helix {
namespace {
using json = nlohmann::json;
namespace fs = std::filesystem;

std::string encode_b64(const std::vector<uint8_t>& in) {
    static constexpr char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((in.size() + 2) / 3) * 4);
    int val = 0, valb = -6;
    for (uint8_t c : in) {
        val = (val << 8) + c;
        valb += 8;
        while (valb >= 0) {
            out.push_back(B64[(val >> valb) & 0x3F]);
            valb -= 6;
        }
    }
    if (valb > -6) out.push_back(B64[((val << 8) >> (valb + 8)) & 0x3F]);
    while (out.size() % 4) out.push_back('=');
    return out;
}

json serialize_messages(const std::vector<Message>& messages) {
    json arr = json::array();
    for (const auto& m : messages) {
        json jm{
            {"role", static_cast<int>(m.role)},
            {"content", m.content},
            {"tool_call_id", m.tool_call_id},
            {"tool_name", m.tool_name},
            {"reasoning", m.reasoning},
        };
        if (!m.tool_calls.empty()) {
            json tcs = json::array();
            for (const auto& tc : m.tool_calls) {
                tcs.push_back({{"call_id", tc.call_id}, {"name", tc.name}, {"arguments_json", tc.arguments_json}});
            }
            jm["tool_calls"] = std::move(tcs);
        }
        if (!m.images.empty()) {
            json imgs = json::array();
            for (const auto& im : m.images) {
                imgs.push_back({{"name", im.name}, {"bytes_b64", encode_b64(im.bytes)}});
            }
            jm["images"] = std::move(imgs);
        }
        arr.push_back(std::move(jm));
    }
    return arr;
}

json serialize_tools(const std::vector<ToolSchema>& tools) {
    json arr = json::array();
    for (const auto& t : tools) {
        arr.push_back({
            {"name", t.name},
            {"description", t.description},
            {"parameters_json_schema", t.parameters_json_schema},
        });
    }
    return arr;
}

json serialize_sampling(const SamplingParams& s) {
    json j{
        {"max_tokens", s.max_tokens},
        {"temperature", s.temperature},
        {"top_p", s.top_p},
        {"top_k", s.top_k},
        {"repeat_penalty", s.repeat_penalty},
        {"seed", s.seed},
        {"enable_thinking", s.enable_thinking},
        {"max_thinking_tokens", s.max_thinking_tokens},
    };
    if (s.grammar_json_schema) j["grammar_json_schema"] = *s.grammar_json_schema;
    if (s.basalt_grammar_json) j["basalt_grammar_json"] = *s.basalt_grammar_json;
    return j;
}

RequestMetrics parse_metrics(const json& j) {
    RequestMetrics m;
    m.request_id = j.value("request_id", uint64_t{0});
    m.prompt_tokens = j.value("prompt_tokens", int64_t{0});
    m.reused_prompt_tokens = j.value("reused_prompt_tokens", int64_t{0});
    m.generated_tokens = j.value("generated_tokens", int64_t{0});
    m.reasoning_tokens = j.value("reasoning_tokens", int64_t{0});
    m.visible_tokens = j.value("visible_tokens", int64_t{0});
    if (j.contains("ttft_first_generated_ms")) m.ttft_first_generated_ms = j["ttft_first_generated_ms"].get<double>();
    if (j.contains("ttft_first_visible_ms")) m.ttft_first_visible_ms = j["ttft_first_visible_ms"].get<double>();
    if (j.contains("total_ms")) m.total_ms = j["total_ms"].get<double>();
    if (j.contains("tokens_per_sec")) m.tokens_per_sec = j["tokens_per_sec"].get<double>();
    if (j.contains("cancel_to_last_token_ms")) m.cancel_to_last_token_ms = j["cancel_to_last_token_ms"].get<double>();
    if (j.contains("cancel_to_done_ms")) m.cancel_to_done_ms = j["cancel_to_done_ms"].get<double>();
    if (j.contains("vram_used_mib")) m.vram_used_mib = j["vram_used_mib"].get<int64_t>();
    if (j.contains("vram_free_min_mib")) m.vram_free_min_mib = j["vram_free_min_mib"].get<int64_t>();
    m.grammar_misses = j.value("grammar_misses", int64_t{0});
    m.grammar_fallbacks = j.value("grammar_fallbacks", int64_t{0});
    m.grammar_drafts_pruned = j.value("grammar_drafts_pruned", int64_t{0});
    return m;
}

EngineTelemetry parse_telemetry(const json& j) {
    EngineTelemetry t;
    t.loaded = j.value("loaded", false);
    t.is_prefilling = j.value("is_prefilling", false);
    t.is_decoding = j.value("is_decoding", false);
    t.arch = j.value("arch", "");
    t.gpu_name = j.value("gpu_name", "");
    if (j.contains("power_mw")) t.power_mw = j["power_mw"].get<unsigned>();
    if (j.contains("temperature_c")) t.temperature_c = j["temperature_c"].get<unsigned>();
    if (j.contains("utilization_pct")) t.utilization_pct = j["utilization_pct"].get<unsigned>();
    if (j.contains("sm_mhz")) t.sm_mhz = j["sm_mhz"].get<unsigned>();
    t.kv_format = j.value("kv_format", "");
    t.kv_pool_line = j.value("kv_pool_line", "");
    t.context_capacity = j.value("context_capacity", int64_t{0});
    t.context_used = j.value("context_used", int64_t{0});
    t.vram_used_mib = j.value("vram_used_mib", int64_t{0});
    t.vram_free_mib = j.value("vram_free_mib", int64_t{0});
    t.vram_total_mib = j.value("vram_total_mib", int64_t{0});
    t.kv_vram_mib = j.value("kv_vram_mib", int64_t{0});
    t.kv_unmapped_mib = j.value("kv_unmapped_mib", int64_t{0});
    t.spec_window = j.value("spec_window", 0);
    t.drafts_offered = j.value("drafts_offered", int64_t{0});
    t.drafts_accepted = j.value("drafts_accepted", int64_t{0});
    t.avg_draft_len = j.value("avg_draft_len", 0.0);
    t.live_decode_tps = j.value("live_decode_tps", 0.0);
    t.live_prefill_tps = j.value("live_prefill_tps", 0.0);
    t.map_total_bytes = j.value("map_total_bytes", int64_t{0});
    t.map_is_experts = j.value("map_is_experts", false);
    if (j.contains("map_homes") && j["map_homes"].is_array()) {
        t.map_homes = j["map_homes"].get<std::vector<uint8_t>>();
    }
    return t;
}

struct BasaltDllApi {
    bool loaded = false;
    std::string error;

    int (*abi_version)(void) = nullptr;
    void (*free_string)(char*) = nullptr;
    HelixBasaltHandle* (*create)(void) = nullptr;
    void (*destroy)(HelixBasaltHandle*) = nullptr;
    int (*load_model)(HelixBasaltHandle*, const char*, char**) = nullptr;
    void (*unload_model)(HelixBasaltHandle*) = nullptr;
    int (*is_loaded)(const HelixBasaltHandle*) = nullptr;
    void (*reset_session)(HelixBasaltHandle*) = nullptr;
    char* (*get_capabilities_json)(const HelixBasaltHandle*) = nullptr;
    int64_t (*get_context_capacity)(const HelixBasaltHandle*) = nullptr;
    int (*count_tokens)(const HelixBasaltHandle*, const char*, int64_t*) = nullptr;
    int (*generate_stream)(HelixBasaltHandle*, uint64_t, const char*, HelixBasaltEventCallback, void*, char**, char**) = nullptr;
    void (*cancel)(HelixBasaltHandle*, uint64_t) = nullptr;
    char* (*last_metrics_json)(const HelixBasaltHandle*) = nullptr;
    char* (*get_telemetry_json)(const HelixBasaltHandle*) = nullptr;
    int (*encode_prompt_tokens)(const HelixBasaltHandle*, const char*, char**, char**) = nullptr;

    std::string take_string(char* p) const {
        if (!p) return {};
        std::string s(p);
        if (free_string) free_string(p);
        return s;
    }
};

const BasaltDllApi& basalt_api() {
    static std::mutex gate;
    static BasaltDllApi api;
    std::lock_guard lock(gate);
    if (api.loaded) return api;
    api.error.clear();

#ifdef _WIN32
    wchar_t exe_buf[32768];
    const auto len = GetModuleFileNameW(nullptr, exe_buf, DWORD(std::size(exe_buf)));
    if (!len || len >= std::size(exe_buf)) {
        api.error = "Cannot locate HELIX executable path.";
        return api;
    }
    const fs::path exe_dir = fs::path(exe_buf).parent_path();
    const fs::path candidates[] = {
        exe_dir / "helix_backend_basalt.dll",
        exe_dir.parent_path() / exe_dir.filename() / "helix_backend_basalt.dll",
        exe_dir.parent_path().parent_path() / exe_dir.filename() / "helix_backend_basalt.dll",
    };
    fs::path dll_path;
    for (const auto& c : candidates) {
        std::error_code ec;
        if (fs::is_regular_file(c, ec)) {
            dll_path = c;
            break;
        }
    }
    if (dll_path.empty()) {
        api.error = "helix_backend_basalt.dll not found beside executable (" + exe_dir.generic_string() + ").";
        return api;
    }

    HMODULE mod = LoadLibraryExW(dll_path.c_str(), nullptr,
                                 LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!mod) mod = LoadLibraryW(dll_path.c_str());
    if (!mod) {
        api.error = "Failed to load helix_backend_basalt.dll (Windows error " + std::to_string(GetLastError()) + ").";
        return api;
    }

    auto sym = [&](auto& fn, const char* name) -> bool {
        fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(GetProcAddress(mod, name));
        if (!fn) {
            api.error = std::string("Missing symbol in helix_backend_basalt.dll: ") + name;
            return false;
        }
        return true;
    };

    if (!sym(api.abi_version, "helix_basalt_abi_version") ||
        !sym(api.free_string, "helix_basalt_free_string") ||
        !sym(api.create, "helix_basalt_create") ||
        !sym(api.destroy, "helix_basalt_destroy") ||
        !sym(api.load_model, "helix_basalt_load_model") ||
        !sym(api.unload_model, "helix_basalt_unload_model") ||
        !sym(api.is_loaded, "helix_basalt_is_loaded") ||
        !sym(api.reset_session, "helix_basalt_reset_session") ||
        !sym(api.get_capabilities_json, "helix_basalt_get_capabilities_json") ||
        !sym(api.get_context_capacity, "helix_basalt_get_context_capacity") ||
        !sym(api.count_tokens, "helix_basalt_count_tokens") ||
        !sym(api.generate_stream, "helix_basalt_generate_stream") ||
        !sym(api.cancel, "helix_basalt_cancel") ||
        !sym(api.last_metrics_json, "helix_basalt_last_metrics_json") ||
        !sym(api.get_telemetry_json, "helix_basalt_get_telemetry_json") ||
        !sym(api.encode_prompt_tokens, "helix_basalt_encode_prompt_tokens")) {
        FreeLibrary(mod);
        return api;
    }

    if (api.abi_version() != HELIX_BASALT_ABI_VERSION) {
        api.error = "Incompatible helix_backend_basalt.dll ABI version (" +
                    std::to_string(api.abi_version()) + ", expected " +
                    std::to_string(HELIX_BASALT_ABI_VERSION) + ").";
        FreeLibrary(mod);
        return api;
    }
    // Intentionally keep the DLL resident for the process lifetime (CUDA context safety).
    api.loaded = true;
#else
    api.error = "Basalt DLL proxy is only supported on Windows.";
#endif
    return api;
}

}  // namespace

struct BasaltLocalBackend::Impl {
    const BasaltDllApi* api = nullptr;
    HelixBasaltHandle* handle = nullptr;

    bool ensure_ready(std::string& err) {
        if (handle) return true;
        api = &basalt_api();
        if (!api->loaded) {
            err = api->error;
            return false;
        }
        handle = api->create();
        if (!handle) {
            err = "helix_basalt_create() failed.";
            return false;
        }
        return true;
    }

    ~Impl() {
        if (api && api->loaded && handle) {
            api->destroy(handle);
            handle = nullptr;
        }
    }
};

BasaltLocalBackend::BasaltLocalBackend() : impl_(std::make_unique<Impl>()) {}

BasaltLocalBackend::~BasaltLocalBackend() = default;

BackendStatus BasaltLocalBackend::load_model(const ModelConfig& cfg) {
    std::string err;
    if (!impl_->ensure_ready(err)) return BackendStatus::fail(std::move(err));
    json j{
        {"model_path", cfg.model_path},
        {"max_context", cfg.max_context},
        {"kv_format", cfg.kv_format},
        {"kv_pool_full", cfg.kv_pool_full},
        {"spec", cfg.spec},
        {"vram_reserve_mib", cfg.vram_reserve_mib},
        {"gpu_device", cfg.gpu_device},
        {"enable_vision", cfg.enable_vision},
        {"reserve_cpu_ranker_ram", cfg.reserve_cpu_ranker_ram},
    };
    char* raw_err = nullptr;
    const int ok = impl_->api->load_model(impl_->handle, j.dump().c_str(), &raw_err);
    std::string msg = impl_->api->take_string(raw_err);
    return ok ? BackendStatus::success() : BackendStatus::fail(msg.empty() ? "load_model failed" : std::move(msg));
}

void BasaltLocalBackend::unload_model() {
    if (impl_->api && impl_->handle) impl_->api->unload_model(impl_->handle);
}

bool BasaltLocalBackend::is_loaded() const {
    return impl_->api && impl_->handle && impl_->api->is_loaded(impl_->handle) != 0;
}

void BasaltLocalBackend::reset_session() {
    if (impl_->api && impl_->handle) impl_->api->reset_session(impl_->handle);
}

BackendCapabilities BasaltLocalBackend::get_capabilities() const {
    BackendCapabilities c;
    if (!impl_->api || !impl_->handle) return c;
    const std::string raw = impl_->api->take_string(impl_->api->get_capabilities_json(impl_->handle));
    if (raw.empty()) return c;
    try {
        const auto j = json::parse(raw);
        c.supports_prefix_cache = j.value("supports_prefix_cache", false);
        c.supports_grammar = j.value("supports_grammar", false);
        c.supports_cancel_before_first_token = j.value("supports_cancel_before_first_token", false);
        c.supports_thinking_channel = j.value("supports_thinking_channel", false);
        c.supports_vram_metrics = j.value("supports_vram_metrics", false);
        c.supports_vision = j.value("supports_vision", false);
    } catch (...) {
    }
    return c;
}

int64_t BasaltLocalBackend::get_context_capacity() const {
    return (impl_->api && impl_->handle) ? impl_->api->get_context_capacity(impl_->handle) : 0;
}

std::optional<int64_t> BasaltLocalBackend::count_tokens(const std::vector<Message>& messages,
                                                        const std::vector<ToolSchema>& tools,
                                                        bool enable_thinking) const {
    if (!impl_->api || !impl_->handle) return std::nullopt;
    json j{
        {"messages", serialize_messages(messages)},
        {"tools", serialize_tools(tools)},
        {"enable_thinking", enable_thinking},
    };
    int64_t count = 0;
    if (impl_->api->count_tokens(impl_->handle, j.dump(-1, ' ', false, json::error_handler_t::replace).c_str(), &count)) {
        return count;
    }
    return std::nullopt;
}

BackendStatus BasaltLocalBackend::generate_stream(RequestId request_id,
                                                  const std::vector<Message>& messages,
                                                  const std::vector<ToolSchema>& tools,
                                                  const SamplingParams& sampling,
                                                  StreamCallback on_event,
                                                  RequestMetrics* out_metrics) {
    std::string err;
    if (!impl_->ensure_ready(err)) return BackendStatus::fail(std::move(err));
    json j{
        {"messages", serialize_messages(messages)},
        {"tools", serialize_tools(tools)},
        {"sampling", serialize_sampling(sampling)},
    };

    struct Ctx {
        StreamCallback* cb;
    } ctx{&on_event};

    auto tramp = [](const char* ev_json, void* ud) -> int {
        auto* c = static_cast<Ctx*>(ud);
        if (!c || !c->cb || !(*c->cb) || !ev_json) return 1;
        try {
            const auto ej = json::parse(ev_json);
            StreamEvent ev;
            ev.request_id = ej.value("request_id", uint64_t{0});
            ev.kind = static_cast<StreamEventKind>(ej.value("kind", 1));
            ev.text = ej.value("text", "");
            ev.finish_reason = ej.value("finish_reason", "");
            ev.error_message = ej.value("error_message", "");
            if (ej.contains("tool_call") && ej["tool_call"].is_object()) {
                const auto& tc = ej["tool_call"];
                ev.tool_call = ParsedToolCall{tc.value("call_id", ""), tc.value("name", ""),
                                              tc.value("arguments_json", "")};
            }
            return (*c->cb)(ev) ? 1 : 0;
        } catch (...) {
            return 1;
        }
    };

    char* raw_metrics = nullptr;
    char* raw_err = nullptr;
    const int ok = impl_->api->generate_stream(
        impl_->handle, request_id,
        j.dump(-1, ' ', false, json::error_handler_t::replace).c_str(),
        tramp, &ctx,
        out_metrics ? &raw_metrics : nullptr,
        &raw_err);

    if (out_metrics && raw_metrics) {
        const std::string ms = impl_->api->take_string(raw_metrics);
        try {
            *out_metrics = parse_metrics(json::parse(ms));
        } catch (...) {
        }
    } else if (raw_metrics) {
        impl_->api->free_string(raw_metrics);
    }
    std::string msg = impl_->api->take_string(raw_err);
    return ok ? BackendStatus::success() : BackendStatus::fail(msg.empty() ? "generate_stream failed" : std::move(msg));
}

void BasaltLocalBackend::cancel(RequestId request_id) {
    if (impl_->api && impl_->handle) impl_->api->cancel(impl_->handle, request_id);
}

std::optional<RequestMetrics> BasaltLocalBackend::last_metrics() const {
    if (!impl_->api || !impl_->handle) return std::nullopt;
    const std::string raw = impl_->api->take_string(impl_->api->last_metrics_json(impl_->handle));
    if (raw.empty()) return std::nullopt;
    try {
        return parse_metrics(json::parse(raw));
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<EngineTelemetry> BasaltLocalBackend::get_telemetry() const {
    if (!impl_->api || !impl_->handle) return std::nullopt;
    const std::string raw = impl_->api->take_string(impl_->api->get_telemetry_json(impl_->handle));
    if (raw.empty()) return std::nullopt;
    try {
        return parse_telemetry(json::parse(raw));
    } catch (...) {
        return std::nullopt;
    }
}

bool BasaltLocalBackend::encode_prompt_tokens(const std::vector<Message>& messages,
                                              const std::vector<ToolSchema>& tools,
                                              bool enable_thinking,
                                              std::vector<int32_t>& out_tokens,
                                              std::string& out_rendered,
                                              std::string& err) const {
    if (!impl_->api || !impl_->handle) {
        err = "Basalt backend not loaded";
        return false;
    }
    json j{
        {"messages", serialize_messages(messages)},
        {"tools", serialize_tools(tools)},
        {"enable_thinking", enable_thinking},
    };
    char* raw_res = nullptr;
    char* raw_err = nullptr;
    const int ok = impl_->api->encode_prompt_tokens(
        impl_->handle,
        j.dump(-1, ' ', false, json::error_handler_t::replace).c_str(),
        &raw_res, &raw_err);
    const std::string res_str = impl_->api->take_string(raw_res);
    const std::string err_str = impl_->api->take_string(raw_err);
    if (!ok) {
        err = err_str.empty() ? "encode_prompt_tokens failed" : err_str;
        return false;
    }
    try {
        const auto rj = json::parse(res_str);
        out_tokens = rj.value("tokens", std::vector<int32_t>{});
        out_rendered = rj.value("rendered", "");
        return true;
    } catch (const std::exception& e) {
        err = e.what();
        return false;
    }
}

}  // namespace helix
