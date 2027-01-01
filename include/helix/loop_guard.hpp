#pragma once

#include <filesystem>
#include <cstdint>
#include <optional>
#include <utility>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace helix {

struct LoopVerdict {
    bool triggered = false;
    std::string reason;
};

/// State-aware anti-loop guard:
/// 1. Real-time streaming repetition detector (triggers immediate cancel).
/// 2. State-aware identical tool-call detector (tracks target file SHA-256 hash so read -> edit -> re-read is allowed).
/// 3. File state oscillation detector (A -> B -> A hash cycle).
/// 4. Repeated build/command error detector.
class LoopGuard {
public:
    void reset_turn();
    void reset_stream();

    /// Feeds newly streamed reasoning/content text; triggers if a >=36-byte phrase repeats >=3 times in a rolling window.
    LoopVerdict feed_stream_text(std::string_view text);

    /// Checks whether calling `tool_name` with `canonical_args` while target file has `state_hash` is a loop.
    LoopVerdict check_and_record_tool(const std::string& tool_name,
                                      const std::string& canonical_args,
                                      const std::string& state_hash);

    using LineRange = std::pair<int64_t, int64_t>;
    bool file_read_limit_reached(const std::filesystem::path& path, const std::string& state_hash,
                                 std::optional<LineRange> range = std::nullopt);
    void clear_file_reads();

    /// Records a file's new SHA-256 hash after an edit; triggers on A -> B -> A oscillation.
    LoopVerdict record_file_hash(const std::filesystem::path& path, const std::string& new_hash);

    /// Records a normalized build/shell error signature; triggers if the same error repeats 2x consecutively.
    LoopVerdict record_cmd_error(const std::string& error_signature);
    void clear_cmd_error();

private:
    std::string stream_window_;
    std::unordered_map<std::string, int> tool_state_counts_;
    std::unordered_map<std::string, std::vector<std::string>> file_hash_history_;
    std::filesystem::path last_read_path_;
    std::string last_read_hash_;
    std::vector<LineRange> recent_read_ranges_;
    bool recovery_range_used_ = false;
    int consecutive_file_reads_ = 0;
    std::string last_cmd_error_;
    int consecutive_cmd_errors_ = 0;
};

}  // namespace helix
