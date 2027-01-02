#include "helix/basalt_c_abi.h"
#include "helix/basalt_local_backend.hpp"

#include <nlohmann/json.hpp>

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

struct HelixBasaltHandle {
    helix::BasaltLocalBackend backend;
};

namespace {
using json = nlohmann::json;

char* dup_string(const std::string& s) {
    char* out = static_cast<char*>(std::malloc(s.size() + 1));
    if (!out) return nullptr;
    std::memcpy(out, s.data(), s.size());
    out[s.size()] = '\0';
    return out;
}

void set_out_string(char** out, const std::string& s) {
    if (!out) return;
    *out = dup_string(s);
}

std::vector<uint8_t> decode_b64(const std::string& in) {
    static constexpr int8_t T[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1
    };
    std::vector<uint8_t> out;
    out.reserve((in.size() * 3) / 4);
    int val = 0, valb = -8;
    for (unsigned char c : in) {
        if (T[c] == -1) {
            if (c == '=') break;
            continue;
        }
        val = (val << 6) + T[c];
        valb += 6;
        if (valb >= 0) {
            out.push_back(static_cast<uint8_t>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return out;
}

std::vector<helix::Message> parse_messages(const json& arr) {
    std::vector<helix::Message> out;
    if (!arr.is_array()) return out;
    out.reserve(arr.size());
    for (const auto& m : arr) {
        helix::Message msg;
        msg.role = static_cast<helix::Role>(m.value("role", 1));
        msg.content = m.value("content", "");
        msg.tool_call_id = m.value("tool_call_id", "");
        msg.tool_name = m.value("tool_name", "");
        msg.reasoning = m.value("reasoning", "");
        if (m.contains("tool_calls") && m["tool_calls"].is_array()) {
            for (const auto& tc : m["tool_calls"]) {
                msg.tool_calls.push_back({tc.value("call_id", ""), tc.value("name", ""),
                                          tc.value("arguments_json", "")});
            }
        }
        if (m.contains("images") && m["images"].is_array()) {
            for (const auto& im : m["images"]) {
                helix::ImageInput img;
                img.name = im.value("name", "");
                img.bytes = decode_b64(im.value("bytes_b64", ""));
                msg.images.push_back(std::move(img));
            }
        }
        out.push_back(std::move(msg));
    }
    return out;
}

std::vector<helix::ToolSchema> parse_tools(const json& arr) {
    std::vector<helix::ToolSchema> out;
    if (!arr.is_array()) return out;
    out.reserve(arr.size());
    for (const auto& t : arr) {
        out.push_back({t.value("name", ""), t.value("description", ""),
                       t.value("parameters_json_schema", "")});
    }
    return out;
}

helix::SamplingParams parse_sampling(const json& j) {
    helix::SamplingParams s;
    s.max_tokens = j.value("max_tokens", s.max_tokens);
    s.temperature = j.value("temperature", s.temperature);
    s.top_p = j.value("top_p", s.top_p);
    s.top_k = j.value("top_k", s.top_k);
    s.repeat_penalty = j.value("repeat_penalty", s.repeat_penalty);
    s.seed = j.value("seed", s.seed);
    s.enable_thinking = j.value("enable_thinking", s.enable_thinking);
    s.max_thinking_tokens = j.value("max_thinking_tokens", s.max_thinking_tokens);
    if (j.contains("grammar_json_schema") && j["grammar_json_schema"].is_string()) {
        s.grammar_json_schema = j["grammar_json_schema"].get<std::string>();
    }
    if (j.contains("basalt_grammar_json") && j["basalt_grammar_json"].is_string()) {
        s.basalt_grammar_json = j["basalt_grammar_json"].get<std::string>();
    }
    return s;
}

json serialize_metrics(const helix::RequestMetrics& m) {
    json j;
    j["request_id"] = m.request_id;
    j["prompt_tokens"] = m.prompt_tokens;
    j["reused_prompt_tokens"] = m.reused_prompt_tokens;
    j["generated_tokens"] = m.generated_tokens;
    j["reasoning_tokens"] = m.reasoning_tokens;
    j["visible_tokens"] = m.visible_tokens;
    if (m.ttft_first_generated_ms) j["ttft_first_generated_ms"] = *m.ttft_first_generated_ms;
    if (m.ttft_first_visible_ms) j["ttft_first_visible_ms"] = *m.ttft_first_visible_ms;
    if (m.total_ms) j["total_ms"] = *m.total_ms;
    if (m.tokens_per_sec) j["tokens_per_sec"] = *m.tokens_per_sec;
    if (m.cancel_to_last_token_ms) j["cancel_to_last_token_ms"] = *m.cancel_to_last_token_ms;
    if (m.cancel_to_done_ms) j["cancel_to_done_ms"] = *m.cancel_to_done_ms;
    if (m.vram_used_mib) j["vram_used_mib"] = *m.vram_used_mib;
    if (m.vram_free_min_mib) j["vram_free_min_mib"] = *m.vram_free_min_mib;
    j["grammar_misses"] = m.grammar_misses;
    j["grammar_fallbacks"] = m.grammar_fallbacks;
    j["grammar_drafts_pruned"] = m.grammar_drafts_pruned;
    return j;
}

json serialize_telemetry(const helix::EngineTelemetry& t) {
    json j;
    j["loaded"] = t.loaded;
    j["is_prefilling"] = t.is_prefilling;
    j["is_decoding"] = t.is_decoding;
    j["arch"] = t.arch;
    j["gpu_name"] = t.gpu_name;
    if (t.power_mw) j["power_mw"] = *t.power_mw;
    if (t.temperature_c) j["temperature_c"] = *t.temperature_c;
    if (t.utilization_pct) j["utilization_pct"] = *t.utilization_pct;
    if (t.sm_mhz) j["sm_mhz"] = *t.sm_mhz;
    j["kv_format"] = t.kv_format;
    j["kv_pool_line"] = t.kv_pool_line;
    j["context_capacity"] = t.context_capacity;
    j["context_used"] = t.context_used;
    j["vram_used_mib"] = t.vram_used_mib;
    j["vram_free_mib"] = t.vram_free_mib;
    j["vram_total_mib"] = t.vram_total_mib;
    j["kv_vram_mib"] = t.kv_vram_mib;
    j["kv_unmapped_mib"] = t.kv_unmapped_mib;
    j["spec_window"] = t.spec_window;
    j["drafts_offered"] = t.drafts_offered;
    j["drafts_accepted"] = t.drafts_accepted;
    j["avg_draft_len"] = t.avg_draft_len;
    j["live_decode_tps"] = t.live_decode_tps;
    j["live_prefill_tps"] = t.live_prefill_tps;
    j["map_total_bytes"] = t.map_total_bytes;
    j["map_is_experts"] = t.map_is_experts;
    j["map_homes"] = t.map_homes;
    return j;
}

json serialize_event(const helix::StreamEvent& ev) {
    json j;
    j["request_id"] = ev.request_id;
    j["kind"] = static_cast<int>(ev.kind);
    j["text"] = ev.text;
    j["finish_reason"] = ev.finish_reason;
    j["error_message"] = ev.error_message;
    if (ev.tool_call) {
        j["tool_call"] = {
            {"call_id", ev.tool_call->call_id},
            {"name", ev.tool_call->name},
            {"arguments_json", ev.tool_call->arguments_json},
        };
    }
    return j;
}
}  // namespace

extern "C" {

int helix_basalt_abi_version(void) {
    return HELIX_BASALT_ABI_VERSION;
}

void helix_basalt_free_string(char* str) {
    std::free(str);
}

HelixBasaltHandle* helix_basalt_create(void) {
    try {
        return new HelixBasaltHandle();
    } catch (...) {
        return nullptr;
    }
}

void helix_basalt_destroy(HelixBasaltHandle* handle) {
    delete handle;
}

int helix_basalt_load_model(HelixBasaltHandle* handle, const char* config_json, char** out_error) {
    if (!handle || !config_json) {
        set_out_string(out_error, "invalid arguments");
        return 0;
    }
    try {
        const auto j = json::parse(config_json);
        helix::ModelConfig cfg;
        cfg.model_path = j.value("model_path", "");
        cfg.max_context = j.value("max_context", cfg.max_context);
        cfg.kv_format = j.value("kv_format", cfg.kv_format);
        cfg.kv_pool_full = j.value("kv_pool_full", cfg.kv_pool_full);
        cfg.spec = j.value("spec", cfg.spec);
        cfg.vram_reserve_mib = j.value("vram_reserve_mib", cfg.vram_reserve_mib);
        cfg.gpu_device = j.value("gpu_device", cfg.gpu_device);
        cfg.enable_vision = j.value("enable_vision", cfg.enable_vision);
        cfg.reserve_cpu_ranker_ram = j.value("reserve_cpu_ranker_ram", cfg.reserve_cpu_ranker_ram);
        const auto st = handle->backend.load_model(cfg);
        if (!st.ok) set_out_string(out_error, st.error);
        return st.ok ? 1 : 0;
    } catch (const std::exception& e) {
        set_out_string(out_error, e.what());
        return 0;
    } catch (...) {
        set_out_string(out_error, "unknown exception in load_model");
        return 0;
    }
}

void helix_basalt_unload_model(HelixBasaltHandle* handle) {
    if (handle) handle->backend.unload_model();
}

int helix_basalt_is_loaded(const HelixBasaltHandle* handle) {
    return (handle && handle->backend.is_loaded()) ? 1 : 0;
}

void helix_basalt_reset_session(HelixBasaltHandle* handle) {
    if (handle) handle->backend.reset_session();
}

char* helix_basalt_get_capabilities_json(const HelixBasaltHandle* handle) {
    if (!handle) return nullptr;
    try {
        const auto c = handle->backend.get_capabilities();
        json j{
            {"supports_prefix_cache", c.supports_prefix_cache},
            {"supports_grammar", c.supports_grammar},
            {"supports_cancel_before_first_token", c.supports_cancel_before_first_token},
            {"supports_thinking_channel", c.supports_thinking_channel},
            {"supports_vram_metrics", c.supports_vram_metrics},
            {"supports_vision", c.supports_vision},
        };
        return dup_string(j.dump());
    } catch (...) {
        return nullptr;
    }
}

int64_t helix_basalt_get_context_capacity(const HelixBasaltHandle* handle) {
    return handle ? handle->backend.get_context_capacity() : 0;
}

int helix_basalt_count_tokens(const HelixBasaltHandle* handle, const char* request_json, int64_t* out_tokens) {
    if (!handle || !request_json || !out_tokens) return 0;
    try {
        const auto j = json::parse(request_json);
        const auto msgs = parse_messages(j.value("messages", json::array()));
        const auto tools = parse_tools(j.value("tools", json::array()));
        const bool thinking = j.value("enable_thinking", true);
        const auto tok = handle->backend.count_tokens(msgs, tools, thinking);
        if (!tok) return 0;
        *out_tokens = *tok;
        return 1;
    } catch (...) {
        return 0;
    }
}

int helix_basalt_generate_stream(HelixBasaltHandle* handle,
                                 uint64_t request_id,
                                 const char* request_json,
                                 HelixBasaltEventCallback on_event,
                                 void* user_data,
                                 char** out_metrics_json,
                                 char** out_error) {
    if (!handle || !request_json) {
        set_out_string(out_error, "invalid arguments");
        return 0;
    }
    try {
        const auto j = json::parse(request_json);
        const auto msgs = parse_messages(j.value("messages", json::array()));
        const auto tools = parse_tools(j.value("tools", json::array()));
        const auto sampling = parse_sampling(j.value("sampling", json::object()));
        helix::RequestMetrics metrics;
        const auto st = handle->backend.generate_stream(
            request_id, msgs, tools, sampling,
            [&](const helix::StreamEvent& ev) -> bool {
                if (!on_event) return true;
                const auto dumped = serialize_event(ev).dump(-1, ' ', false, json::error_handler_t::replace);
                return on_event(dumped.c_str(), user_data) != 0;
            },
            out_metrics_json ? &metrics : nullptr);
        if (out_metrics_json) set_out_string(out_metrics_json, serialize_metrics(metrics).dump());
        if (!st.ok) set_out_string(out_error, st.error);
        return st.ok ? 1 : 0;
    } catch (const std::exception& e) {
        set_out_string(out_error, e.what());
        return 0;
    } catch (...) {
        set_out_string(out_error, "unknown exception in generate_stream");
        return 0;
    }
}

void helix_basalt_cancel(HelixBasaltHandle* handle, uint64_t request_id) {
    if (handle) handle->backend.cancel(request_id);
}

char* helix_basalt_last_metrics_json(const HelixBasaltHandle* handle) {
    if (!handle) return nullptr;
    try {
        const auto m = handle->backend.last_metrics();
        if (!m) return nullptr;
        return dup_string(serialize_metrics(*m).dump());
    } catch (...) {
        return nullptr;
    }
}

char* helix_basalt_get_telemetry_json(const HelixBasaltHandle* handle) {
    if (!handle) return nullptr;
    try {
        const auto t = handle->backend.get_telemetry();
        if (!t) return nullptr;
        return dup_string(serialize_telemetry(*t).dump());
    } catch (...) {
        return nullptr;
    }
}

int helix_basalt_encode_prompt_tokens(const HelixBasaltHandle* handle,
                                      const char* request_json,
                                      char** out_result_json,
                                      char** out_error) {
    if (!handle || !request_json || !out_result_json) {
        set_out_string(out_error, "invalid arguments");
        return 0;
    }
    try {
        const auto j = json::parse(request_json);
        const auto msgs = parse_messages(j.value("messages", json::array()));
        const auto tools = parse_tools(j.value("tools", json::array()));
        const bool thinking = j.value("enable_thinking", true);
        std::vector<int32_t> tokens;
        std::string rendered, err;
        if (!handle->backend.encode_prompt_tokens(msgs, tools, thinking, tokens, rendered, err)) {
            set_out_string(out_error, err);
            return 0;
        }
        json out{{"tokens", tokens}, {"rendered", rendered}};
        set_out_string(out_result_json, out.dump(-1, ' ', false, json::error_handler_t::replace));
        return 1;
    } catch (const std::exception& e) {
        set_out_string(out_error, e.what());
        return 0;
    } catch (...) {
        set_out_string(out_error, "unknown exception in encode_prompt_tokens");
        return 0;
    }
}

}  // extern "C"
