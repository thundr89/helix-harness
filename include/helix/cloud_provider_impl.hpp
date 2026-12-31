#pragma once

#include "llm_backend.hpp"
#include "cloud_client.hpp"

namespace helix {

/// OpenAI-compatible API client (Azure or OpenAI with compatible endpoint)
class OpenAIApiClient : public ICloudProvider {
public:
    struct Config {
        std::string provider = "openai";  // "azure", "openai"
        std::string base_url;             // e.g., "https://api.openai.com/v1" or Azure endpoint
        std::string api_key;
        std::string model_id;             // Optional: explicit model (empty for auto-detect)
        int64_t max_context = 32768;
        bool enable_vision = true;
    };

    /// Initialize with endpoint configuration
    BackendStatus initialize(const Config& cfg) override;

    /// Get capabilities of a specific model
    std::optional<CloudModelCapabilities> get_model_capabilities(
        const std::string& model_id
    ) const override;

    /// Generate streaming response (handles both regular and SSE streaming)
    BackendStatus generate_stream(RequestId request_id,
                                   const std::vector<Message>& messages,
                                   const std::vector<ToolSchema>& tools,
                                   const SamplingParams& sampling,
                                   StreamCallback on_event,
                                   RequestMetrics* out_metrics = nullptr) override;

    void cancel(RequestId request_id) override {
        // Azure/OpenAI support cancellation via semantic model signals or HTTP abort
        if (impl_.is_generating && request_id == impl_.pending_request.id) {
            impl_.pending_request.cancel();  // Abort via future/abort_controller
        }
    }

    /// Probe endpoint availability
    BackendStatus probe_endpoint(const std::string& base_url,
                                  const std::string& api_key) override;

private:
    struct Impl {
        Config config;
        bool initialized = false;
        bool loaded = false;      // Model "loaded" is just model ID cached
        std::vector<Message> messages_cache;  // Session cache for context
        bool thinking_enabled = true;
        
        /// Pending request state
        struct PendingRequest {
            RequestId id = 0;
            std::function<void(int status)> callback;
            std::future<void> future;
            bool cancelled = false;
            int64_t stream_start_ms = 0;   // For first-token latency
            void cancel() {
                cancelled = true;
                if (future.valid()) {
                    future.wait_for(std::chrono::milliseconds(0));
                    future.reset();
                }
            }
        } pending_request;
    } impl_;

    /// Build OpenAI-compatible request body
    std::string build_body(
        const std::vector<Message>& messages,
        const SamplingParams& sampling
    ) const;

    /// Parse SSE stream into Helix events
    void parse_stream(
        RequestId request_id,
        const std::string& stream_data,
        StreamCallback on_event
    );

    /// Extract first-token latency from metrics
    void record_first_token(RequestMetrics& metrics);

    /// Build OpenAI headers (Authorization, etc.)
    std::vector<std::pair<const char*, const char*>> build_headers() const;

    bool is_initialized() const { return impl_.initialized; }
};

} // namespace helix
