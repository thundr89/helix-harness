#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace helix {

/// Privacy configuration for cloud provider usage
struct CloudPrivacyConfig {
    bool mask_api_key_in_logs = true;          // Redact API key from logs/exceptions
    std::string redacted_api_key = "***";      // Replacement text for masked keys
    
    bool include_model_input = false;          // Whether to send full prompt (default: false, truncate)
    int max_tokens_to_send = 1024;             // Max tokens to include if including input
    
    bool include_tool_schemas_in_input = true; // Whether tool schemas are sent in input
    
    bool log_request_body = false;             // Debug mode: log full request body (DANGEROUS)
    
    std::vector<std::string> allowed_networks; // Allowed network paths (empty = all, per-region config)
};

/// Error categories for cloud API responses
enum class CloudErrorCategory {
    Network,         // Connection failure, timeout, DNS error
    Auth,            // Invalid or missing API key
    RateLimit,       // 429 Too Many Requests
    ModelNotFound,   // Model ID doesn't exist at endpoint
    InvalidRequest,  // Malformed request (e.g., invalid messages array)
    Unknown,         // Generic error
};

/// Cloud reliability metrics for performance monitoring
struct CloudReliabilityMetrics {
    int64_t requests_success = 0;     // Successful completions
    int64_t requests_failed = 0;      // Failed requests
    int64_t requests_timed_out = 0;   // Request exceeded timeout
    
    std::optional<double> avg_latency_ms;        // Average latency over sample window
    std::optional<int> consecutive_failures = 0; // Failures since last success
    CloudErrorCategory dominant_error = CloudErrorCategory::Unknown;
};

/// Reliability control for cloud provider usage (API-02)
class CloudReliabilityController {
public:
    explicit CloudReliabilityController(int timeout_ms = 30000);

    /// Check if request should proceed based on rate limit state
    bool should_proceed(const std::string& endpoint, const std::string& api_key);

    /// Record a successful completion
    void record_success(RequestId request_id);

    /// Record a failure
    void record_failure(RequestId request_id, CloudErrorCategory category);

    /// Check if we should retry (exponential backoff)
    bool should_retry(int max_retries, int current_attempt) const;

    /// Get metrics snapshot
    std::optional<CloudReliabilityMetrics> get_metrics() const;

private:
    struct Impl {
        CloudPrivacyConfig config;
        int timeout_ms;
        CloudReliabilityMetrics metrics;
        
        // Rate limiting state
        struct RateLimitState {
            int64_t last_failure_time = 0;      // When last failure occurred
            std::string last_error_category;    // Category of last error
        } rate_limit;

        mutable std::mutex mu;
    } impl_;

    void update_metrics(int latency_ms);
};

/// Factory for creating cloud reliability controller
std::unique_ptr<CloudReliabilityController> create_cloud_reliability_controller();

} // namespace helix
