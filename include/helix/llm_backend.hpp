#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace helix {

using RequestId = uint64_t;

enum class Role {
    System,
    User,
    Assistant,
    Tool,
};

struct ParsedToolCall {
    std::string call_id;
    std::string name;
    std::string arguments_json;
};

struct ImageInput {
    std::string name;
    std::vector<uint8_t> bytes;
};

struct Message {
    Role role = Role::User;
    std::string content;
    std::string tool_call_id;              // optional, for Role::Tool
    std::string tool_name;                 // optional, for Role::Tool
    std::vector<ParsedToolCall> tool_calls; // optional, for Role::Assistant
    std::string reasoning;                 // optional, for Role::Assistant (multi-step thinking)
    std::vector<ImageInput> images;        // optional, for Role::User multimodal input
};

struct ToolSchema {
    std::string name;
    std::string description;
    std::string parameters_json_schema;
};

struct ModelConfig {
    std::string model_path;
    int64_t max_context = 32768;
    std::string kv_format = "fp8";
    bool kv_pool_full = true;
    int spec = 0;                  // 0 = no drafter, >0 = draft window (e.g. 7)
    int vram_reserve_mib = 1024;
    int gpu_device = 0;
    bool enable_vision = true;
    bool reserve_cpu_ranker_ram = false;
};

struct SamplingParams {
    int max_tokens = 512;
    float temperature = 0.2f;
    float top_p = 0.95f;
    int top_k = 40;
    float repeat_penalty = 1.0f;
    uint64_t seed = 0;             // 0 = non-deterministic / default
    bool enable_thinking = true;
    int max_thinking_tokens = 1500;
    std::optional<std::string> grammar_json_schema;
    /// Optional raw grammar JSON object (e.g. from build_basalt_tools_grammar_json).
    std::optional<std::string> basalt_grammar_json;
};

struct BackendCapabilities {
    bool supports_prefix_cache = false;
    bool supports_grammar = false;
    bool supports_cancel_before_first_token = false;
    bool supports_thinking_channel = false;
    bool supports_vram_metrics = false;
    bool supports_vision = false;
};

enum class StreamEventKind {
    ReasoningDelta,
    ContentDelta,
    ToolCallComplete,
    Finished,
    Cancelled,
    Error,
};

struct StreamEvent {
    RequestId request_id = 0;
    StreamEventKind kind = StreamEventKind::ContentDelta;
    std::string text;
    std::optional<ParsedToolCall> tool_call;
    std::string finish_reason;     // "stop", "length", "cancelled", "error"
    std::string error_message;
};

struct RequestMetrics {
    RequestId request_id = 0;
    int64_t prompt_tokens = 0;
    int64_t reused_prompt_tokens = 0;
    int64_t generated_tokens = 0;
    int64_t reasoning_tokens = 0;
    int64_t visible_tokens = 0;

    std::optional<double> ttft_first_generated_ms;
    std::optional<double> ttft_first_visible_ms;
    std::optional<double> total_ms;
    std::optional<double> tokens_per_sec;

    std::optional<double> prefill_tokens_per_sec;

    // Cancel timing (only populated when cancelled)
    std::optional<double> cancel_to_last_token_ms;
    std::optional<double> cancel_to_done_ms;

    // Hardware telemetry (std::nullopt when backend cannot report)
    std::optional<int64_t> vram_used_mib;
    std::optional<int64_t> vram_free_min_mib;

    // Grammar telemetry
    int64_t grammar_misses = 0;
    int64_t grammar_fallbacks = 0;
    int64_t grammar_drafts_pruned = 0;
};

/// Live engine snapshot for the native Basalt monitor drawer (thread-safe to poll during generation).
struct EngineTelemetry {
    bool loaded = false;
    bool is_prefilling = false;
    bool is_decoding = false;
    std::string arch;
    std::string gpu_name;
    std::optional<unsigned> power_mw, temperature_c, utilization_pct, sm_mhz;
    std::string kv_format;
    std::string kv_pool_line;
    int64_t context_capacity = 0;
    int64_t context_used = 0;
    int64_t vram_used_mib = 0;
    int64_t vram_free_mib = 0;
    int64_t vram_total_mib = 0;
    int64_t kv_vram_mib = 0;
    int64_t kv_unmapped_mib = 0;
    int spec_window = 0;
    int64_t drafts_offered = 0;
    int64_t drafts_accepted = 0;
    double avg_draft_len = 0.0;
    double live_decode_tps = 0.0;
    double live_prefill_tps = 0.0;
    int64_t map_total_bytes = 0;
    // Optional aggregate cache capacity for engines without a per-weight placement map.
    int64_t expert_slots = 0, expert_count = 0, expert_cache_mib = 0;
    bool map_is_experts = false;
    std::vector<uint8_t> map_homes;  // 0=GPU/VRAM, 1=Peer, 2=RAM, 3=File
};

struct BackendStatus {
    bool ok = true;
    std::string error;
    static BackendStatus success() { return {true, {}}; }
    static BackendStatus fail(std::string msg) { return {false, std::move(msg)}; }
};

/// Callback invoked for every stream event.
/// Returning false requests immediate cancellation of the active request.
using StreamCallback = std::function<bool(const StreamEvent&)>;

/// Clean C++20 abstraction over local (Basalt in-process) and optional cloud backends.
class ILlmBackend {
public:
    virtual ~ILlmBackend() = default;

    // Lifecycle
    virtual BackendStatus load_model(const ModelConfig& cfg) = 0;
    virtual void unload_model() = 0;
    virtual bool is_loaded() const = 0;
    virtual void reset_session() = 0;

    // Capabilities & capacity
    virtual BackendCapabilities get_capabilities() const = 0;
    virtual int64_t get_context_capacity() const = 0;
    virtual std::optional<int64_t> count_tokens(const std::vector<Message>& messages,
                                                const std::vector<ToolSchema>& tools,
                                                bool enable_thinking) const = 0;

    // Generation & cancellation (cancel may be called from another thread even before first token)
    virtual BackendStatus generate_stream(RequestId request_id,
                                          const std::vector<Message>& messages,
                                          const std::vector<ToolSchema>& tools,
                                          const SamplingParams& sampling,
                                          StreamCallback on_event,
                                          RequestMetrics* out_metrics = nullptr) = 0;

    virtual void cancel(RequestId request_id) = 0;

    // Latest metrics snapshot
    virtual std::optional<RequestMetrics> last_metrics() const = 0;

    /// Optional live engine telemetry snapshot (safe to poll from UI thread).
    virtual std::optional<EngineTelemetry> get_telemetry() const { return std::nullopt; }
};

}  // namespace helix
