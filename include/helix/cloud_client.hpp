#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace helix {

/// Lightweight HTTP client for cloud API calls (WinHTTP-based)
class CloudHttpClient {
public:
    explicit CloudHttpClient() = default;

    /// Initialize the client (for WinHTTP, just a placeholder here)
    void initialize();

    /// Send an HTTP request with streaming response support
    struct RequestResult {
        std::string url;
        int status_code = 0;
        bool has_body = false;
        std::vector<uint8_t> body;          // Raw bytes (may be partial in stream mode)
        std::optional<std::string> error;   // Error from endpoint or client-side
    };

    /// Send request synchronously (non-blocking, returns immediately with future)
    struct FutureRequest {
        CloudHttpClient* self;
        int request_id;
        RequestResult result;  // Populated via callback or on completion
    };

    /// Prepare and send a request
    std::future<RequestResult> send_request(
        const std::string& url,
        const std::vector<std::pair<const char*, const char*>>& headers,
        const std::string& body,
        bool stream = false  // If true, returns partial content (OpenAI streaming)
    );

private:
    WinHTTP_DATA_TYPE handle_ = 0;  // Not exposed - managed internally
};

/// Cloud API endpoint interface (abstraction for different APIs)
class CloudEndpoint {
public:
    virtual ~CloudEndpoint() = default;

    /// Build full URL for a request
    std::string build_url(const std::string& base, const std::string& path) const;

    /// Set authentication (API key header or other auth mechanism)
    void set_auth(const std::string& scheme, const std::string& credentials);

    /// Get current endpoint type name
    virtual const char* type() const = 0;

protected:
    struct Impl {
        std::string base_url;
        std::string auth_scheme;   // "bearer", "api_key"
        std::string credentials;   // API key or token
        int timeout_ms = 30000;    // Default: 30s per call
    };
    Impl impl_;
};

} // namespace helix
