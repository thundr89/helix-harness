#include "helix/model_dialect.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace helix {

namespace {

constexpr std::string_view kBos = "<bos>";
constexpr std::string_view kTurnOpen = "<|turn>";
constexpr std::string_view kTurnClose = "<turn|>";
constexpr std::string_view kThinkFlag = "<|think|>";
constexpr std::string_view kChannelThought = "<|channel>thought\n";
constexpr std::string_view kChannelClose = "<channel|>";
constexpr std::string_view kToolCallOpen = "<|tool_call>";
constexpr std::string_view kToolCallClose = "<tool_call|>";
constexpr std::string_view kToolDeclOpen = "<|tool>";
constexpr std::string_view kToolDeclClose = "<tool|>";
constexpr std::string_view kToolRespOpen = "<|tool_response>";
constexpr std::string_view kToolRespClose = "<tool_response|>";
constexpr std::string_view kQuote = "<|\"|>";

// Longest suffix of `buf` that is a proper prefix of any marker in `markers`.
size_t hold_back(std::string_view buf, std::initializer_list<std::string_view> markers) {
    size_t keep = 0;
    for (std::string_view m : markers) {
        const size_t max_len = std::min(buf.size(), m.size() - 1);
        for (size_t len = max_len; len > keep; --len) {
            if (buf.substr(buf.size() - len) == m.substr(0, len)) {
                keep = len;
                break;
            }
        }
    }
    return keep;
}

std::string json_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out;
}

// Convert Gemma 4's bare-key + <|"|> string format inside `{...}` to standard JSON.
std::string gemma4_args_to_json(std::string_view raw) {
    std::string out;
    out.reserve(raw.size() + 16);
    size_t i = 0;
    const size_t n = raw.size();

    auto skip_ws = [&]() {
        while (i < n && std::isspace(static_cast<unsigned char>(raw[i]))) ++i;
    };

    while (i < n) {
        // <|"|> ... <|"|> -> JSON string
        if (raw.substr(i).starts_with(kQuote)) {
            i += kQuote.size();
            const size_t end = raw.find(kQuote, i);
            if (end == std::string_view::npos) {
                out.push_back('"');
                out += json_escape(raw.substr(i));
                out.push_back('"');
                break;
            }
            out.push_back('"');
            out += json_escape(raw.substr(i, end - i));
            out.push_back('"');
            i = end + kQuote.size();
            continue;
        }
        // Standard JSON string
        if (raw[i] == '"') {
            out.push_back('"');
            ++i;
            while (i < n) {
                const char c = raw[i++];
                out.push_back(c);
                if (c == '\\' && i < n) {
                    out.push_back(raw[i++]);
                } else if (c == '"') {
                    break;
                }
            }
            continue;
        }
        // Structural characters
        if (raw[i] == '{' || raw[i] == ',' || raw[i] == '}' || raw[i] == '[' || raw[i] == ']' || raw[i] == ':') {
            const char ch = raw[i++];
            out.push_back(ch);
            if (ch == '{' || ch == ',') {
                skip_ws();
                // Check if a bare identifier key follows (not ", not <|\"|>, not })
                if (i < n && raw[i] != '"' && !raw.substr(i).starts_with(kQuote) && raw[i] != '}' && raw[i] != ']') {
                    const size_t start = i;
                    size_t j = i;
                    while (j < n && raw[j] != ':' && raw[j] != ',' && raw[j] != '}' && raw[j] != '{' && raw[j] != '[' && raw[j] != ']') {
                        ++j;
                    }
                    if (j < n && raw[j] == ':') {
                        std::string_view key = raw.substr(start, j - start);
                        while (!key.empty() && std::isspace(static_cast<unsigned char>(key.back()))) key.remove_suffix(1);
                        out.push_back('"');
                        out += json_escape(key);
                        out.push_back('"');
                        i = j;
                    }
                }
            }
            continue;
        }
        out.push_back(raw[i++]);
    }
    return out;
}

}  // namespace

std::string Gemma4Dialect::render_prompt(const std::vector<Message>& messages,
                                         const std::vector<ToolSchema>& tools,
                                         bool enable_thinking) const {
    std::string out;
    out.reserve(2048);
    out += kBos;

    // Collect leading system messages into one system turn (matches Gemma 4 chat template)
    size_t idx = 0;
    std::string sys_text;
    while (idx < messages.size() && messages[idx].role == Role::System) {
        if (!sys_text.empty()) sys_text += "\n\n";
        sys_text += messages[idx].content;
        ++idx;
    }

    if (enable_thinking || !sys_text.empty() || !tools.empty()) {
        out += kTurnOpen;
        out += "system\n";
        if (enable_thinking) {
            out += kThinkFlag;
            out += "\n";
        }
        if (!sys_text.empty()) {
            out += sys_text;
        }
        if (!tools.empty()) {
            if (!sys_text.empty()) out += "\n";
            for (const ToolSchema& t : tools) {
                out += kToolDeclOpen;
                out += "declaration:";
                out += t.name;
                out += "{description:";
                out += kQuote;
                out += t.description;
                out += kQuote;
                if (!t.parameters_json_schema.empty()) {
                    out += ",parameters:";
                    out += t.parameters_json_schema;
                }
                out += "}";
                out += kToolDeclClose;
            }
        }
        out += kTurnClose;
        out += "\n";
    }

    for (; idx < messages.size(); ++idx) {
        const Message& m = messages[idx];
        if (m.role == Role::User) {
            out += kTurnOpen;
            out += "user\n";
            for (size_t img_i = 0; img_i < m.images.size(); ++img_i) {
                out += "<|image><|image|><image|>";
            }
            out += m.content;
            out += kTurnClose;
            out += "\n";
        } else if (m.role == Role::Assistant) {
            out += kTurnOpen;
            out += "model\n";
            out += m.content;
            for (const ParsedToolCall& tc : m.tool_calls) {
                out += kToolCallOpen;
                out += "call:";
                out += tc.name;
                out += tc.arguments_json;
                out += kToolCallClose;
            }
            out += kTurnClose;
            out += "\n";
        } else if (m.role == Role::Tool) {
            out += kToolRespOpen;
            out += "response:";
            out += m.tool_name;
            out += "{result:";
            out += kQuote;
            out += m.content;
            out += kQuote;
            out += "}";
            out += kToolRespClose;
        } else if (m.role == Role::System) {
            out += kTurnOpen;
            out += "system\n";
            out += m.content;
            out += kTurnClose;
            out += "\n";
        }
    }

    // Open assistant generation turn
    out += kTurnOpen;
    out += "model\n";
    if (!enable_thinking) {
        out += kChannelThought;
        out += kChannelClose;
    }
    return out;
}

void Gemma4Dialect::reset_parser(RequestId request_id, bool /*start_in_thought*/) {
    request_id_ = request_id;
    state_ = State::Idle;
    pending_.clear();
    tool_buf_.clear();
    tool_seq_ = 0;
}

void Gemma4Dialect::emit_text(StreamEventKind kind, std::string text, std::vector<StreamEvent>& out) {
    if (text.empty()) return;
    StreamEvent ev;
    ev.request_id = request_id_;
    ev.kind = kind;
    ev.text = std::move(text);
    out.push_back(std::move(ev));
}

void Gemma4Dialect::parse_and_emit_tool_call(const std::string& raw, std::vector<StreamEvent>& out) {
    // Expected: call:NAME{...}
    std::string_view sv(raw);
    if (sv.starts_with("call:")) sv.remove_prefix(5);
    const size_t brace = sv.find('{');
    if (brace == std::string_view::npos) {
        emit_text(StreamEventKind::ContentDelta, std::string(kToolCallOpen) + raw + std::string(kToolCallClose), out);
        return;
    }
    ParsedToolCall tc;
    tc.call_id = "call_" + std::to_string(request_id_) + "_" + std::to_string(++tool_seq_);
    tc.name = std::string(sv.substr(0, brace));
    tc.arguments_json = gemma4_args_to_json(sv.substr(brace));

    StreamEvent ev;
    ev.request_id = request_id_;
    ev.kind = StreamEventKind::ToolCallComplete;
    ev.tool_call = std::move(tc);
    out.push_back(std::move(ev));
}

void Gemma4Dialect::feed(std::string_view chunk, std::vector<StreamEvent>& out_events) {
    pending_.append(chunk);

    while (!pending_.empty()) {
        if (state_ == State::Idle) {
            if (pending_.starts_with(kChannelThought)) {
                pending_.erase(0, kChannelThought.size());
                state_ = State::InThought;
                continue;
            }
            if (pending_.starts_with(kToolCallOpen)) {
                pending_.erase(0, kToolCallOpen.size());
                tool_buf_.clear();
                state_ = State::InToolCall;
                continue;
            }
            // Could pending_ still be a prefix of <|channel>thought\n or <|tool_call>?
            if (kChannelThought.starts_with(pending_) || kToolCallOpen.starts_with(pending_)) {
                break;
            }
            state_ = State::InContent;
            continue;
        }

        if (state_ == State::InThought) {
            const size_t close_pos = pending_.find(kChannelClose);
            if (close_pos != std::string::npos) {
                emit_text(StreamEventKind::ReasoningDelta, pending_.substr(0, close_pos), out_events);
                pending_.erase(0, close_pos + kChannelClose.size());
                state_ = State::InContent;
                continue;
            }
            const size_t keep = hold_back(pending_, {kChannelClose});
            const size_t emit_len = pending_.size() - keep;
            if (emit_len > 0) {
                emit_text(StreamEventKind::ReasoningDelta, pending_.substr(0, emit_len), out_events);
                pending_.erase(0, emit_len);
            }
            break;
        }

        if (state_ == State::InContent) {
            const size_t tc_pos = pending_.find(kToolCallOpen);
            const size_t th_pos = pending_.find(kChannelThought);
            const size_t next_pos = std::min(tc_pos, th_pos);
            if (next_pos != std::string::npos) {
                if (next_pos > 0) {
                    emit_text(StreamEventKind::ContentDelta, pending_.substr(0, next_pos), out_events);
                }
                if (next_pos == tc_pos) {
                    pending_.erase(0, next_pos + kToolCallOpen.size());
                    tool_buf_.clear();
                    state_ = State::InToolCall;
                } else {
                    pending_.erase(0, next_pos + kChannelThought.size());
                    state_ = State::InThought;
                }
                continue;
            }
            const size_t keep = hold_back(pending_, {kToolCallOpen, kChannelThought});
            const size_t emit_len = pending_.size() - keep;
            if (emit_len > 0) {
                emit_text(StreamEventKind::ContentDelta, pending_.substr(0, emit_len), out_events);
                pending_.erase(0, emit_len);
            }
            break;
        }

        if (state_ == State::InToolCall) {
            const size_t end_pos = pending_.find(kToolCallClose);
            if (end_pos != std::string::npos) {
                tool_buf_.append(pending_, 0, end_pos);
                pending_.erase(0, end_pos + kToolCallClose.size());
                parse_and_emit_tool_call(tool_buf_, out_events);
                tool_buf_.clear();
                state_ = State::InContent;
                continue;
            }
            const size_t keep = hold_back(pending_, {kToolCallClose});
            const size_t take_len = pending_.size() - keep;
            if (take_len > 0) {
                tool_buf_.append(pending_, 0, take_len);
                pending_.erase(0, take_len);
            }
            break;
        }
    }
}

void Gemma4Dialect::finish(std::vector<StreamEvent>& out_events) {
    if (!pending_.empty()) {
        if (state_ == State::InThought) {
            emit_text(StreamEventKind::ReasoningDelta, std::move(pending_), out_events);
        } else if (state_ == State::InContent || state_ == State::Idle) {
            emit_text(StreamEventKind::ContentDelta, std::move(pending_), out_events);
        }
        // An unfinished tool call is intentionally NOT emitted as ToolCallComplete.
        pending_.clear();
    }
    tool_buf_.clear();
    state_ = State::Idle;
}

}  // namespace helix
