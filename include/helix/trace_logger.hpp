#pragma once

#include "helix/llm_backend.hpp"

#include <cstdint>
#include <filesystem>
#include <string>

namespace helix {

struct TraceRecord {
    std::string schema_version = "helix_trace_v1";
    std::string profile;
    std::string user_prompt;
    std::string final_text;
    std::string stop_reason;
    std::string loop_reason;
    int steps = 0;
    int tool_calls = 0;
    uint64_t tx_id = 0;
    RequestMetrics metrics;
};

/// Appends versioned JSONL session traces for offline benchmark evaluation and Unsloth SFT/DPO training.
class TraceLogger {
public:
    explicit TraceLogger(std::filesystem::path trace_file);

    bool log_turn(const TraceRecord& rec, std::string& err) const;
    const std::filesystem::path& path() const { return trace_file_; }

private:
    std::filesystem::path trace_file_;
};

}  // namespace helix
