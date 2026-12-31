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

    // Recurring path names or identifiers in different sentences are not a loop.
    // Require three adjacent identical spans, allowing for token boundaries.
    const std::string_view text_window(stream_window_);
    for (size_t span = 36; span <= text_window.size() / 3; ++span) {
        const auto tail = text_window.substr(text_window.size() - span);
        if (tail != text_window.substr(text_window.size() - 2 * span, span) ||
            tail != text_window.substr(text_window.size() - 3 * span, span)) continue;
        if (std::any_of(tail.begin(), tail.end(), [](unsigned char ch) {
                return ch >= 128 || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                       (ch >= '0' && ch <= '9');
            })) return {true, "stream_repetition_loop"};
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
