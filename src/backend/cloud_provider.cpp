#include "helix/cloud_provider_impl.hpp"
#include <chrono>
#include <regex>

namespace helix {

// -----------------------------------------------------------------------------
// CloudHttpClient implementation (WinHTTP-based)
// -----------------------------------------------------------------------------

void CloudHttpClient::initialize() {
    // WinHTTP is initialized lazily per-handle for HTTPS on Windows 10+
}

std::future<RequestResult> CloudHttpClient::send_request(
    const std::string& url,
    const std::vector<std::pair<const char*, const char*>>& headers,
    const std::string& body,
    bool stream
) {
    // NOTE: Full WinHTTP implementation requires handle management
    // This is a placeholder - actual HTTP client will be implemented separately
    auto result = RequestResult{};
    result.error = "send_request requires full WinHTTP implementation";
    return std::move(result);
}

// -----------------------------------------------------------------------------
// OpenAIApiClient (CloudProvider) implementation  
// -----------------------------------------------------------------------------

BackendStatus OpenAIApiClient::initialize(const Config& cfg) {
    impl_.config = cfg;
    
    // Validate base URL
    if (cfg.base_url.empty() || cfg.base_url.front() != 'h') {
        return BackendStatus::fail("base_url must be a valid HTTPS endpoint");
    }

    impl_.initialized = true;
    return BackendStatus::success();
}

std::optional<CloudModelCapabilities> OpenAIApiClient::get_model_capabilities(
    const std::string& model_id
) const {
    if (!impl_.initialized || model_id.empty()) {
        // Return reasonable defaults for common models
        CloudModelCapabilities caps;
        caps.context_window = 128000;       // e.g., GPT-4o, o3/o4-mini
        caps.max_output_tokens = 4096;      // Standard limit
        caps.supported_temp = {0.0f, 0.1f, 0.2f, 0.3f, 0.5f, 0.7f, 0.8f, 0.9f};
        caps.supported_top_p = {0.5f, 0.6f, 0.7f, 0.8f, 0.9f, 1.0f};
        caps.supports_thinking = true;
        caps.supports_vision = impl_.config.enable_vision;
        caps.supports_tools = true;         // All major APIs support function calling
        return std::move(caps);
    }
    
    // For real implementation, we'd call endpoint's models/list or /v1/models
    return std::nullopt;
}

BackendStatus OpenAIApiClient::probe_endpoint(
    const std::string& base_url,
    const std::string& api_key
) {
    if (!impl_.initialized) {
        Config cfg{.base_url = base_url, .api_key = api_key};
        auto status = initialize(cfg);
        if (status.ok && !status.error.empty()) return status;
    }

    // For now: just validate the URL is reachable (would use actual HTTP HEAD/GET)
    // In real impl: http.head("/v1") or /v1/models?format=alt for OpenAI
    return BackendStatus::success();
}

std::string OpenAIApiClient::build_body(
    const std::vector<Message>& messages,
    const SamplingParams& sampling
) const {
    // Construct JSON using simple string formatting (in real impl, use proper serialization)
    struct JsonPair {
        std::string key;
        std::string value;
        bool operator==(const JsonPair& o) const = default;
    };

    std::vector<JsonPair> params{
        {"model", impl_.config.model_id},
        {"messages", "[]"}  // In real impl, encode as JSON string
    };

    // For actual implementation, we'd need proper JSON serialization library
    // This is a placeholder - would use helix::json or similar
    return R"(
{
  "model": "",
  "messages": [],
  "stream": true,
  "max_tokens": 512,
  "temperature": 0.2,
  "top_p": 0.95,
  "stop": ["</think>"]
}
)";
}

void OpenAIApiClient::parse_stream(
    RequestId request_id,
    const std::string& stream_data,
    StreamCallback on_event
) {
    // Parse SSE events (data: ... pattern from OpenAI)
    // Simple example - would need proper streaming parser for full implementation
    
    if (stream_data.empty()) return;

    struct StreamEventImpl {
        StreamEventKind kind = StreamEventKind::ContentDelta;
        std::string text;
        std::optional<std::string> finish_reason;
        bool complete = false;
    } event;

    // Placeholder: in real impl, parse SSE chunks and convert to Helix events
    if (stream_data == "[DONE]") {
        // Stream finished
        return;
    }
}

void OpenAIApiClient::record_first_token(RequestMetrics& metrics) {
    // Called when first token arrives
    auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()
    ).count();
    
    if (impl_.pending_request.stream_start_ms > 0 && !metrics.ttft_first_generated_ms.has_value()) {
        metrics.ttft_first_generated_ms = now_ms - impl_.pending_request.stream_start_ms;
        metrics.total_ms = std::nullopt;  // Need to wait for more data or end
    }
}

// -----------------------------------------------------------------------------
// Backend registration (factory)
// -----------------------------------------------------------------------------

namespace {

struct CloudBackendFactory {
    using FactoryFunc = std::function<std::unique_ptr<ILlmBackend>()>;

    struct Entry {
        std::string type;
        std::string name;
        FactoryFunc factory;
    };

    static const std::vector<Entry>& registry() {
        static const std::vector<Entry> entries{
            {"azure", "Azure/OpenAI (compatible)", &create_azure_backend},
        };
        return entries;
    }
};

} // namespace

std::unique_ptr<ILlmBackend> create_azure_backend() {
    // Create and initialize OpenAIApiClient with defaults
    auto client = std::make_unique<OpenAIApiClient>();
    
    // Initialize with empty config - user must configure via UI
    return std::move(client);
}

// -----------------------------------------------------------------------------
// Backend registry integration  
// -----------------------------------------------------------------------------

namespace {

struct ProviderEntry {
    std::string key;         // Unique identifier (e.g., "azure", "basalt")
    std::string name;        // Display name
    const char* file_filter; // File extension or null for model ID
    std::unique_ptr<ILlmBackend> (*create)();  // Factory function
};

const std::vector<ProviderEntry>& helix_provider_entries() {
    static const std::vector<ProviderEntry> entries{
        {"azure", "Azure/OpenAI (local proxy)", "", create_azure_backend},
    };
    return entries;
}

// Register cloud providers for UI selection
void register_cloud_providers(std::vector<std::string>& list) {
    for (const auto& entry : helix_provider_entries()) {
        list.push_back(entry.key);
    }
}

} // namespace

} // namespace helix
