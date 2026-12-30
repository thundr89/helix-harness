#include "helix/loop_guard.hpp"

#include <algorithm>

namespace helix {

void LoopGuard::reset_turn() {
    stream_window_.clear();
    tool_state_counts_.clear();
    file_hash_history_.clear();
    last_cmd_error_.clear();
    consecutive_cmd_errors_ = 0;
}

void LoopGuard::reset_stream() {
    stream_window_.clear();
}

LoopVerdict LoopGuard::feed_stream_text(std::string_view text) {
    if (text.empty()) return {};
    stream_window_.append(text);
    constexpr size_t kMaxWindow = 1200;
    if (stream_window_.size() > kMaxWindow) {
        stream_window_.erase(0, stream_window_.size() - kMaxWindow);
    }

    // Check if the trailing 36-byte block appears >= 3 times inside the rolling window
    constexpr size_t kBlock = 36;
    if (stream_window_.size() < kBlock * 3) return {};

    const std::string_view tail(stream_window_.data() + stream_window_.size() - kBlock, kBlock);
    // Ignore pure whitespace/punctuation blocks
    bool has_alnum = false;
    for (unsigned char c : tail) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
            has_alnum = true;
            break;
        }
    }
    if (!has_alnum) return {};

    int count = 0;
    size_t pos = 0;
    while (true) {
        const size_t hit = stream_window_.find(tail, pos);
        if (hit == std::string::npos) break;
        ++count;
        if (count >= 3) {
            return {true, "stream_repetition_loop"};
        }
        pos = hit + kBlock;
    }
    return {};
}

LoopVerdict LoopGuard::check_and_record_tool(const std::string& tool_name,
                                             const std::string& canonical_args,
                                             const std::string& state_hash) {
    const std::string key = tool_name + "|" + canonical_args + "|" + state_hash;
    const int n = ++tool_state_counts_[key];
    if (n >= 2) {
        return {true, "identical_tool_call_unchanged_state (" + tool_name + ")"};
    }
    return {};
}

LoopVerdict LoopGuard::record_file_hash(const std::filesystem::path& path, const std::string& new_hash) {
    const std::string key = path.generic_string();
    auto& hist = file_hash_history_[key];
    if (hist.size() >= 2) {
        // A -> B -> A oscillation: new_hash matches an earlier hash while previous hash differed
        const std::string& prev = hist.back();
        if (prev != new_hash) {
            for (size_t i = 0; i + 1 < hist.size(); ++i) {
                if (hist[i] == new_hash) {
                    hist.push_back(new_hash);
                    return {true, "file_state_oscillation_ABA (" + key + ")"};
                }
            }
        }
    }
    hist.push_back(new_hash);
    return {};
}

LoopVerdict LoopGuard::record_cmd_error(const std::string& error_signature) {
    if (error_signature.empty()) return {};
    if (error_signature == last_cmd_error_) {
        ++consecutive_cmd_errors_;
        if (consecutive_cmd_errors_ >= 2) {
            return {true, "repeated_build_or_cmd_error"};
        }
    } else {
        last_cmd_error_ = error_signature;
        consecutive_cmd_errors_ = 1;
    }
    return {};
}

void LoopGuard::clear_cmd_error() {
    last_cmd_error_.clear();
    consecutive_cmd_errors_ = 0;
}

}  // namespace helix
