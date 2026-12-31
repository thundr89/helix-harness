#pragma once

#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>
#include "llm_backend.hpp"
#include "helix/net_proxy.hpp"  // For HTTP client abstraction

namespace helix {

/// Cloud provider options for configuration (temperature, top_p, etc.)
struct CloudProviderConfig {
    std::string api_key;           // Optional if endpoint supports default key
    std::string base_url;          // Full or partial URL (e.g., "https://api.example.com")
    std::string model_id;          // Explicit model identifier (or empty for auto-discovery)
    int64_t max_context = 32768;   // Max context size in tokens
    bool enable_vision = true;     // Support multimodal inputs
    std::string region;            // Optional region (e.g., "eastus", "westeurope")
    std::string tenant_id;         // Azure-specific: subscription/resource group
};

/// Capability reporter for cloud providers (reporting capabilities per model)
struct CloudModelCapabilities {
    int context_window = 0;        // Token context size
    int max_output_tokens = 0;     // Max tokens in response
    std::vector<float> supported_temp; // Supported temperature values
    std::vector<float> supported_top_p; // Supported top_p values
    bool supports_thinking = false; // Supports reasoning/thinking channel
    bool supports_vision = false;   // Supports image inputs
    bool supports_tools = false;    // Supports function calling/tools
};

/// Base cloud provider interface (to be implemented by Azure, OpenAI, etc.)
class ICloudProvider {
public:
    virtual ~ICloudProvider() = default;

    /// Initialize the provider with credentials and endpoint
    virtual BackendStatus initialize(const CloudProviderConfig& cfg) = 0;

    /// Get capabilities of a specific model (or best-effort estimate if unknown)
    virtual std::optional<CloudModelCapabilities> get_model_capabilities(
        const std::string& model_id
    ) const { return std::nullopt; }

    /// Generate streaming response via HTTP API
    virtual BackendStatus generate_stream(RequestId request_id,
                                           const std::vector<Message>& messages,
                                           const std::vector<ToolSchema>& tools,
                                           const SamplingParams& sampling,
                                           StreamCallback on_event,
                                           RequestMetrics* out_metrics = nullptr) = 0;

    /// Cancel a streaming request (may use semantic model cancellation or HTTP abort)
    virtual void cancel(RequestId request_id) = 0;

    /// Optional: detect if an endpoint is available without making a full request
    virtual BackendStatus probe_endpoint(const std::string& base_url,
                                          const std::string& api_key) {
        return BackendStatus::fail("probe not implemented");
    }
};

/// Factory for creating cloud provider instances based on type
class CloudProviderFactory {
public:
    static std::unique_ptr<ICloudProvider> create(const std::string& type);

    /// Check if a factory can handle this type
    static bool is_supported_type(const std::string& type);

    /// Get list of supported provider types
    static std::vector<std::string> supported_types();
};

/// Azure OpenAI / OpenAI cloud backend implementation
class AzureOpenAIBackend : public ILlmBackend {
public:
    /// Constructor (initializes internal state)
    explicit AzureOpenAIBackend();

    // Lifecycle
    BackendStatus load_model(const ModelConfig& cfg) override;
    void unload_model() override;
    bool is_loaded() const override;
    void reset_session() override;

    // Capabilities & capacity
    BackendCapabilities get_capabilities() const override;
    int64_t get_context_capacity() const override;
    std::optional<int64_t> count_tokens(
        const std::vector<Message>& messages,
        const std::vector<ToolSchema>& tools,
        bool enable_thinking
    ) const override;

    // Generation & cancellation
    BackendStatus generate_stream(RequestId request_id,
                                   const std::vector<Message>& messages,
                                   const std::vector<ToolSchema>& tools,
                                   const SamplingParams& sampling,
                                   StreamCallback on_event,
                                   RequestMetrics* out_metrics = nullptr) override;

    void cancel(RequestId request_id) override;
    std::optional<RequestMetrics> last_metrics() const override;

    /// Optional live engine telemetry (N/A for cloud, returns empty)
    std::optional<EngineTelemetry> get_telemetry() const override { return std::nullopt; }

private:
    /// Internal state management
    struct Impl {
        std::string provider_type = "azure";
        CloudProviderConfig config;          // Endpoint, API key, model ID
        BackendCapabilities capabilities;     // Cached capabilities
        std::vector<CloudModelCapabilities> known_models;  // Model-specific caps
        bool is_initialized = false;

        /// In-flight request (for cancellation)
        struct RequestState {
            RequestId id = 0;
            std::future<void> futures[4];     // Task group for cancellation
            bool active = false;
        } request_state;
    };

    Impl impl_;  // PIM: policy of ignoring interface ownership

    /// Helper to build HTTP request payload
    BackendStatus build_request(
        const std::vector<Message>& messages,
        const SamplingParams& sampling
    ) const;

    /// Parse OpenAI-style response stream into Helix events
    void parse_stream_response(
        RequestId request_id,
        const std::string& raw_stream,
        StreamCallback on_event
    );

    /// Build OpenAI-compatible HTTP headers
    std::vector<std::pair<const char*, const char*>> build_headers() const;
};

/// Factory function for cloud provider (convenience wrapper)
std::unique_ptr<ILlmBackend> create_azure_backend();

} // namespace helix
