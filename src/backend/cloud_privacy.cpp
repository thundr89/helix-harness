#include <helix/cloud_privacy.hpp>
#include <nlohmann/json.hpp>
#include <regex>

namespace helix {
bool allowed_endpoint(const std::string &url) {
    // No userinfo, query strings, fragments, redirects or plaintext LAN destinations.
    static const std::regex valid(
        R"(^(https://[a-zA-Z0-9.-]+|http://127\.0\.0\.1)(:[0-9]{1,5})?(/[a-zA-Z0-9._~-]+)*/chat/completions$)");
    return url.size() < 1024 && std::regex_match(url, valid);
}

std::string safe_headers(const std::string &json) {
    auto headers = nlohmann::json::parse(json, nullptr, false);
    if (!headers.is_object()) return "[redacted]";
    // Discard all values, even for unfamiliar provider-specific credential names.
    for (auto &value : headers) value = "***";
    return headers.dump();
}
}
