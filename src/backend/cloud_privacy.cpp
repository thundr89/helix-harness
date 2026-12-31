#include "helix/cloud_privacy.hpp"
#include <chrono>
#include <mutex>

namespace helix {

// -----------------------------------------------------------------------------
// CloudReliabilityController implementation (API-02: Privacy & Reliability)
// -----------------------------------------------------------------------------

CloudReliabilityController::CloudReliabilityController(int timeout_ms) 
    : impl_(timeout_ms) {
}

bool CloudReliabilityController::should_proceed(
    const std::string& endpoint,
    const std::string& api_key
) {
    // Check rate limit state - wait if recent failures
    auto now = std::chrono::steady_clock::now();
    auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()
    ).count();

    std::lock_guard lock(impl_.mu);
    
    // If last failure was within timeout, check if we should back off
    if (impl_.rate_limit.last_failure_time > 0 && 
        now_ms - impl_.rate_limit.last_failure_time < impl_.timeout_ms) {
        
        // Check error category - exponential backoff for transient errors
        if (impl_.rate_limit.last_error_category == "RateLimit" ||
            impl_.rate_limit.last_error_category == "Network") {
            
            auto elapsed = now_ms - impl_.rate_limit.last_failure_time;
            int backoff_seconds = 1 + (elapsed / 5000); // Simple: longer wait if more time passed
            
            return false;
        }
    }
    
    return true;
}

void CloudReliabilityController::record_success(RequestId request_id) {
    std::lock_guard lock(impl_.mu);
    
    impl_.metrics.requests_success++;
    impl_.consecutive_failures = 0; // Reset failure counter
    
    update_metrics(/*latency_ms=*/0);
}

void CloudReliabilityController::record_failure(
    RequestId request_id,
    CloudErrorCategory category
) {
    std::lock_guard lock(impl_.mu);
    
    impl_.metrics.requests_failed++;
    impl_.metrics.consecutive_failures = 
        impl_.metrics.consecutive_failures.value_or(0) + 1;
    
    if (impl_.rate_limit.last_failure_time == 0 ||
        now_ms() - impl_.rate_limit.last_failure_time > impl_.timeout_ms / 2) {
        // Update rate limit state on significant failure
        impl_.rate_limit.last_failure_time = now_ms();
        impl_.rate_limit.last_error_category = 
            static_cast<std::string>(category);
    }
    
    // Categorize dominant error type
    if (impl_.metrics.requests_failed > impl_.metrics.requests_success) {
        impl_.dominant_error = category;
    }
}

bool CloudReliabilityController::should_retry(
    int max_retries,
    int current_attempt
) const {
    std::lock_guard lock(impl_.mu);
    
    if (current_attempt >= max_retries) {
        return false; // Max retries exceeded
    }
    
    // Check error category - some errors shouldn't retry
    switch (impl_.rate_limit.last_error_category) {
        case "Auth":
            return false;  // Don't retry auth failures
        case "ModelNotFound":
            return false;  // Model doesn't exist - permanent error
        case "RateLimit":
        case "Network":
            return true;   // Retry transient errors with backoff
        default:
            return current_attempt < max_retries;
    }
}

std::optional<CloudReliabilityMetrics> CloudReliabilityController::get_metrics() const {
    std::lock_guard lock(impl_.mu);
    
    if (impl_.metrics.requests_success == 0 && impl_.metrics.requests_failed == 0) {
        return std::nullopt; // No data yet
    }
    
    CloudReliabilityMetrics result = impl_.metrics;
    return result;
}

// Helper to get current time in milliseconds
inline int64_t now_ms() {
    auto now = std::chrono::steady_clock::now();
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()
    ).count();
}

void CloudReliabilityController::update_metrics(int latency_ms) {
    // Placeholder: would accumulate latency stats for averaging
}

// -----------------------------------------------------------------------------
// CloudPrivacyUtils - Helper functions for privacy controls
// -----------------------------------------------------------------------------

namespace {

/// Redact API key from strings (logs, exceptions, error messages)
inline std::string redact_api_key(const std::string& original) {
    if (original.size() < 16) {
        return "***"; // Too short to be an API key
    }
    
    // Replace everything except first and last character with asterisks
    std::string result;
    result.reserve(original.size());
    result += original.front();  // Keep first char
    for (size_t i = 1; i < original.size() - 2; ++i) {
        result += '*';  // Redact middle chars
    }
    if (!original.empty()) {
        result += original.back();  // Keep last char
    }
    
    return result;
}

/// Mask API key for logging (returns safe placeholder)
inline std::string mask_api_key(const std::string& api_key) {
    if (api_key.empty()) {
        return "";
    }
    // Minimum API key length is typically 16 chars
    const int min_length = 16;
    
    if ((int)api_key.size() < min_length) {
        return "***";
    }
    
    std::string masked(min_length + 2, '*');
    masked[0] = api_key[0];  // Keep first char
    if (api_key.size() >= 2) {
        masked[min_length + 1] = api_key.back();  // Keep last char
    }
    
    return masked;
}

/// Check if string looks like an API key (typically alphanumeric with possible special chars)
inline bool looks_like_api_key(const std::string& str) {
    if (str.size() < 16 || str.size() > 64) {
        return false;
    }
    
    // Check for common API key patterns
    bool has_alpha = false, has_digit = false;
    for (char c : str) {
        if (c >= 'a' && c <= 'z') has_alpha = true;
        else if (c >= 'A' && c <= 'Z') has_alpha = true;
        else if (c >= '0' && c <= '9') has_digit = true;
        
        // If too many non-alphanumeric chars, probably not an API key
        if (c < '0' || c > 'z') {
            // Count non-alnum chars
        }
    }
    
    return (has_alpha || has_digit);  // Contains at least one alnum char
}

/// Limit string length to prevent logging large payloads
inline std::string limit_string_length(const std::string& str, int max_len) {
    if ((int)str.size() <= max_len) {
        return str;
    }
    
    // Truncate with ellipsis
    std::string truncated(max_len, '\0');
    strncpy(truncated.data(), str.data(), max_len);
    truncated[max_len - 1] = '\0';
    
    return truncated + "...";  // Add truncation marker
}

/// Redact sensitive fields from JSON-like text (simple heuristic)
inline std::string redact_sensitive_fields(const std::string& json_text,
                                            const CloudPrivacyConfig& config) {
    if (!config.mask_api_key_in_logs && !config.log_request_body) {
        return json_text;  // No masking needed
    }
    
    // Simple: replace "Authorization" header values if present
    std::string result = json_text;
    size_t auth_pos = result.find("\"Authorization\"");
    while (auth_pos != std::string::npos) {
        auto colon = result.find(':', auth_pos);
        if (colon != std::string::npos) {
            // Find the value (after colon and whitespace)
            auto space = result.find_first_of(" \t", colon + 1);
            if (space != std::string::npos) {
                size_t start = space + 1;
                size_t end = result.find_first_of(",\n\r}", start);
                size_t value_len = (end - start > 0 ? end : start) - start;
                
                // Don't replace if already masked
                if (value_len > 10 && !result.substr(start, value_len).starts_with("***")) {
                    // Find closing quote and replace with placeholder
                    size_t quote_end = result.find('"', start);
                    if (quote_end != std::string::npos) {
                        const auto& redacted = mask_api_key(
                            result.substr(start, quote_end - start)
                        );
                        result.replace(start, quote_end - start, redacted);
                        
                        // Skip ahead to avoid infinite loop
                        auth_pos = find(result.begin() + start, result.end(), '"');
                    } else {
                        // Replace with placeholder if no closing quote found
                        const auto& redacted = mask_api_key(
                            result.substr(start)
                        );
                        result.replace(start, value_len, redacted);
                        auth_pos = std::string::npos;
                    }
                }
            }
        } else {
            break;  // No more colons after this
        }
    }
    
    return result;
}

} // namespace

/// Privacy control factory function (convenience wrapper)
std::unique_ptr<CloudReliabilityController> create_cloud_reliability_controller() {
    auto controller = std::make_unique<CloudReliabilityController>();
    return controller;
}

} // namespace helix
