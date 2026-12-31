#pragma once

#include "helix/read_tools.hpp"  // ToolOutput
#include "helix/tool_schema.hpp"
#include <atomic>
#include <chrono>

namespace helix {

/// Public web queries only. No local files or conversation context are sent.
class WebTools {
public:
    static bool valid_url(const std::string& url);
    ToolOutput download(const std::string& url, const std::filesystem::path& workspace,
                        const std::filesystem::path& target, const std::atomic<bool>& cancel,
                        std::chrono::steady_clock::time_point deadline) const;
    ToolOutput execute(const ParsedToolCall& call,
                       const JsonValue& parsed_args,
                       int output_token_limit,
                       const std::atomic<bool>* cancel = nullptr,
                       std::chrono::steady_clock::time_point deadline =
                           std::chrono::steady_clock::time_point::max()) const;
};

}  // namespace helix
