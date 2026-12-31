#pragma once

#include "helix/llm_backend.hpp"
#include "helix/cloud_provider_impl.hpp"
#include <memory>

namespace helix {

/// Azure OpenAI / OpenAI-compatible API backend (API-01)
/// Uses HTTP requests to external endpoints, supports streaming responses.
class AzureOpenAIBackend : public ILlmBackend {
public:
    /// Initialize with cloud provider configuration
    BackendStatus initialize(const std::string& provider_type, 
                             const CloudProviderConfig& cfg,
                             const CloudPrivacyConfig& privacy_cfg = {});

    // Lifecycle (for compatibility with local backend interface)
    BackendStatus load_model(const ModelConfig&) override;  // No-op for cloud - just caches model ID
    void unload_model() override;  // Clears cached config
    bool is_loaded() const override { return !impl_.config.base_url.empty(); }
    void reset_session() override;

    // Capabilities (cloud provider can report these per-model)
    BackendCapabilities get_capabilities() const override { return impl_.capabilities; }
    int64_t get_context_capacity() const override { 
        return impl_.config.max_context;  // Use configured context size
    }
    std::optional<int64_t> count_tokens(
        const std::vector<Message>& messages,
        const std::vector<ToolSchema>& tools,
        bool enable_thinking
    ) const override {
        return std::nullopt;  // Cloud providers estimate token usage from response
    }

    // Generation (HTTP-based streaming with privacy controls)
    BackendStatus generate_stream(RequestId request_id,
                                   const std::vector<Message>& messages,
                                   const std::vector<ToolSchema>& tools,
                                   const SamplingParams& sampling,
                                   StreamCallback on_event,
                                   RequestMetrics* out_metrics = nullptr,
                                   const CloudPrivacyConfig& privacy_cfg = {}) override;

    void cancel(RequestId request_id) override {
        if (impl_.pending_request && impl_->cancelled.load(std::memory_order_acquire)) {
            // Cancel via HTTP abort or semantic cancellation
            auto& req = impl_->request_state[0];  // Azure typically doesn't need per-request state
            req.cancel();
        }
    }

    std::optional<RequestMetrics> last_metrics() const override { return impl_.metrics; }

    // Optional live engine telemetry (N/A for cloud, returns nullopt)
    std::optional<EngineTelemetry> get_telemetry() const override { return std::nullopt; }

private:
    struct Impl {
        CloudProviderConfig config;              // Base URL, model ID, API key, etc.
        CloudPrivacyConfig privacy_cfg;           // Privacy controls configuration
        BackendCapabilities capabilities = {};   // Cached from endpoint or defaults
        bool is_initialized = false;
        
        // Request state for cancellation tracking
        struct RequestState {
            RequestId id = 0;
            bool active = false;                  // In-flight request flag
            int64_t stream_start_ms = 0;          // For TTFT measurement
            bool cancelled = false;               // Cancellation signal
        } request_state;
        
        std::optional<RequestMetrics> metrics;    // Last completed request
        
        mutable std::mutex mu;                    // Protects shared state
    } impl_;

    /// Build OpenAI-compatible request body from messages and sampling params
    std::string build_request_body(
        const std::vector<Message>& messages,
        const SamplingParams& sampling
    ) const;

    /// Parse SSE stream into Helix events (handles data: prefix and completion)
    void parse_sse_stream(const std::string& chunk, StreamCallback on_event);

    /// Build HTTP headers for authentication and content negotiation
    std::vector<std::pair<const char*, const char*>> build_headers(
        const CloudPrivacyConfig& privacy_cfg
    ) const;

    // Helper to send streaming HTTP request (WinHTTP implementation)
    BackendStatus send_http_stream(
        RequestId request_id,
        const std::string& url,
        const std::vector<std::pair<const char*, const char*>>& headers,
        const std::string& body,
        StreamCallback on_event,
        const CloudPrivacyConfig& privacy_cfg
    );

    // Helper to complete metrics when stream ends
    void on_stream_complete(RequestId id);
};

/// Factory function for creating Azure backend instance with optional privacy controls
std::unique_ptr<ILlmBackend> create_azure_backend(
    const CloudProviderConfig& cfg,
    const CloudPrivacyConfig& privacy_cfg = {}
);

} // namespace helix