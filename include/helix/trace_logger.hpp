#pragma once

#include "helix/llm_backend.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace helix {

struct TraceRecord {
    std::string schema_version = "helix_trace_v1";
    std::string profile;
    std::string user_prompt;
    std::string final_text;
    std::string stop_reason;
    std::string loop_reason;
    std::string finish_reason;
    bool thinking_enabled = false, thinking_fallback = false;
    int64_t total_generated = 0;
    int steps = 0;
    int tool_calls = 0;
    std::vector<std::string> tool_events;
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
