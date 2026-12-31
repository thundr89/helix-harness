#include "helix/model_dialect.hpp"
#include "helix/tool_schema.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <initializer_list>
#include <string>
#include <string_view>

namespace helix {

namespace {

constexpr std::string_view kImStart = "<|im_start|>";
constexpr std::string_view kImEnd = "<|im_end|>";
constexpr std::string_view kThinkOpen = "<think>";
constexpr std::string_view kThinkClose = "</think>";
constexpr std::string_view kToolCallOpen = "<tool_call>";
constexpr std::string_view kToolCallClose = "</tool_call>";
constexpr std::string_view kFuncOpen = "<function=";
constexpr std::string_view kFuncClose = "</function>";
constexpr std::string_view kParamOpen = "<parameter=";
constexpr std::string_view kParamClose = "</parameter>";

std::string_view trim_sv(std::string_view sv) {
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1);
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) sv.remove_suffix(1);
    return sv;
}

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

bool is_json_number(std::string_view s) {
    if (s.empty()) return false;
    size_t i = 0;
    if (s[i] == '-') {
        ++i;
        if (i >= s.size()) return false;
    }
    if (s[i] == '0') {
        ++i;
    } else if (s[i] >= '1' && s[i] <= '9') {
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
    } else {
        return false;
    }
    if (i < s.size() && s[i] == '.') {
        ++i;
        if (i >= s.size() || s[i] < '0' || s[i] > '9') return false;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
    }
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
        ++i;
        if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
        if (i >= s.size() || s[i] < '0' || s[i] > '9') return false;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
    }
    return i == s.size();
}

std::string encode_param_value_as_json(std::string_view raw) {
    // Strip a single leading and trailing newline added by Qwen's XML parameter format.
    if (!raw.empty() && raw.front() == '\n') raw.remove_prefix(1);
    if (!raw.empty() && raw.back() == '\n') raw.remove_suffix(1);
    if (!raw.empty() && raw.back() == '\r') raw.remove_suffix(1);

    const std::string_view trimmed = trim_sv(raw);
    if (trimmed == "true" || trimmed == "false" || trimmed == "null" || is_json_number(trimmed)) {
        return std::string(trimmed);
    }
    if (trimmed.size() >= 2 &&
        ((trimmed.front() == '{' && trimmed.back() == '}') ||
         (trimmed.front() == '[' && trimmed.back() == ']'))) {
        return std::string(trimmed);
    }
    return "\"" + json_escape(raw) + "\"";
}

}  // namespace

std::string Qwen35Dialect::render_prompt(const std::vector<Message>& messages,
                                         const std::vector<ToolSchema>& tools,
                                         bool enable_thinking) const {
    std::string out;
    out.reserve(2048);

    // Collect leading system message(s) (matching Qwen 3.5 chat_template.jinja)
    size_t idx = 0;
    std::string sys_text;
    while (idx < messages.size() && messages[idx].role == Role::System) {
        const std::string_view t = trim_sv(messages[idx].content);
        if (!t.empty()) {
            if (!sys_text.empty()) sys_text += "\n\n";
            sys_text.append(t);
        }
        ++idx;
    }

    // Qwen4 effort and schemas share the first system turn. Client instructions
    // are a separate turn. The XML call body and streaming parser are shared.
    if (qwen4_) {
        out += "<|im_start|>system\nReasoning effort is set to ";
        out += enable_thinking ? "low." : "off.";
        if (!tools.empty()) {
            out += "\n\n# Tools\n\nYou may call one or more functions to assist with the user query.\n\n"
                   "You are provided with function signatures within <tools></tools> XML tags:\n<tools>\n";
            for (const auto& t : tools) {
                out += "{\"type\":\"function\",\"function\":{\"name\":\"" + json_escape(t.name) +
                       "\",\"description\":\"" + json_escape(t.description) + "\",\"parameters\":" +
                       (t.parameters_json_schema.empty() ? "{}" : t.parameters_json_schema) + "}}\n";
            }
            out += "</tools>\n\nIf you choose to call a function, use exactly this format:\n"
                   "<tool_call>\n<function={function-name}>\n<parameter={parameter-name}>\n"
                   "{parameter-value}\n</parameter>\n</function>\n</tool_call>";
        }
        out += "<|im_end|>\n";
        if (!sys_text.empty()) out += "<|im_start|>system\n" + sys_text + "<|im_end|>\n";
    } else if (!tools.empty()) {
        out += kImStart;
        out += "system\n";
        out += "# Tools\n\nYou have access to the following functions:\n\n<tools>";
        for (const ToolSchema& t : tools) {
            out += "\n{\"type\": \"function\", \"function\": {\"name\": \"";
            out += json_escape(t.name);
            out += "\", \"description\": \"";
            out += json_escape(t.description);
            out += "\"";
            if (!t.parameters_json_schema.empty()) {
                out += ", \"parameters\": ";
                out += t.parameters_json_schema;
            }
            out += "}}";
        }
        out += "\n</tools>";
        out += "\n\nIf you choose to call a function ONLY reply in the following format with NO suffix:\n\n"
               "<tool_call>\n"
               "<function=example_function_name>\n"
               "<parameter=example_parameter_1>\n"
               "value_1\n"
               "</parameter>\n"
               "<parameter=example_parameter_2>\n"
               "This is the value for the second parameter\n"
               "that can span\n"
               "multiple lines\n"
               "</parameter>\n"
               "</function>\n"
               "</tool_call>\n\n"
               "<IMPORTANT>\n"
               "Reminder:\n"
               "- Function calls MUST follow the specified format: an inner <function=...></function> block must be nested within <tool_call></tool_call> XML tags\n"
               "- Required parameters MUST be specified\n"
               "- You may provide optional reasoning for your function call in natural language BEFORE the function call, but NOT after\n"
               "- If there is no function call available, answer the question like normal with your current knowledge and do not tell the user about function calls\n"
               "</IMPORTANT>";
        if (!sys_text.empty()) {
            out += "\n\n";
            out += sys_text;
        }
        out += kImEnd;
        out += "\n";
    } else if (!sys_text.empty()) {
        out += kImStart;
        out += "system\n";
        out += sys_text;
        out += kImEnd;
        out += "\n";
    }

    // Find last_query_index (last user message that is not a <tool_response>)
    size_t last_query_index = messages.empty() ? 0 : messages.size() - 1;
    for (size_t i = messages.size(); i > 0; --i) {
        const size_t pos = i - 1;
        if (messages[pos].role == Role::User) {
            const std::string_view c = trim_sv(messages[pos].content);
            if (!(c.starts_with("<tool_response>") && c.ends_with("</tool_response>"))) {
                last_query_index = pos;
                break;
            }
        }
    }

    for (size_t i = idx; i < messages.size(); ++i) {
        const Message& m = messages[i];
        const std::string_view content = trim_sv(m.content);
        if (m.role == Role::User) {
            out += kImStart;
            out += "user\n";
            for (size_t img_i = 0; img_i < m.images.size(); ++img_i) {
                out += "<|vision_start|><|image_pad|><|vision_end|>";
            }
            out.append(content);
            out += kImEnd;
            out += "\n";
        } else if (m.role == Role::Assistant) {
            std::string_view body = content;
            std::string_view reasoning = trim_sv(m.reasoning);
            if (reasoning.empty()) {
                const size_t tc = body.find(kThinkClose);
                if (tc != std::string_view::npos) {
                    std::string_view before = body.substr(0, tc);
                    while (!before.empty() && before.back() == '\n') before.remove_suffix(1);
                    const size_t to = before.rfind(kThinkOpen);
                    if (to != std::string_view::npos) {
                        before.remove_prefix(to + kThinkOpen.size());
                    }
                    while (!before.empty() && before.front() == '\n') before.remove_prefix(1);
                    reasoning = trim_sv(before);
                    body.remove_prefix(tc + kThinkClose.size());
                    while (!body.empty() && body.front() == '\n') body.remove_prefix(1);
                }
            }
            out += kImStart;
            out += "assistant\n";
            if (qwen4_) {
                out += "<think>";
                out.append(reasoning);
                out += "</think>";
                out.append(body);
            } else if (i > last_query_index) {
                out += "<think>\n";
                out.append(reasoning);
                out += "\n</think>\n\n";
                out.append(body);
            } else {
                out.append(body);
            }
            for (size_t tci = 0; tci < m.tool_calls.size(); ++tci) {
                const ParsedToolCall& call = m.tool_calls[tci];
                if (qwen4_) {
                    out += "<tool_call>\n<function=";
                } else if (tci == 0) {
                    if (!trim_sv(body).empty()) {
                        out += "\n\n<tool_call>\n<function=";
                    } else {
                        out += "<tool_call>\n<function=";
                    }
                } else {
                    out += "\n<tool_call>\n<function=";
                }
                out += call.name;
                out += ">\n";
                JsonValue parsed;
                std::string jerr;
                if (!call.arguments_json.empty() && parse_json_strict(call.arguments_json, parsed, jerr) &&
                    parsed.type == JsonValue::Type::Object) {
                    for (const auto& [k, v] : parsed.obj) {
                        out += "<parameter=";
                        out += k;
                        out += ">\n";
                        if (v.type == JsonValue::Type::String) {
                            out += v.s;
                        } else if (v.type == JsonValue::Type::Int) {
                            out += std::to_string(v.i);
                        } else if (v.type == JsonValue::Type::Double) {
                            out += std::to_string(v.d);
                        } else if (v.type == JsonValue::Type::Bool) {
                            out += v.b ? "true" : "false";
                        } else if (v.type == JsonValue::Type::Null) {
                            out += "null";
                        }
                        out += "\n</parameter>\n";
                    }
                }
                out += "</function>\n</tool_call>";
            }
            out += kImEnd;
            out += "\n";
        } else if (m.role == Role::Tool) {
            if (qwen4_) {
                out += "<|im_start|>tool\n";
                out.append(content);
                out += "\n<|im_end|>\n";
                continue;
            }
            const bool prev_is_tool = (i > idx) && (messages[i - 1].role == Role::Tool);
            const bool next_is_tool = (i + 1 < messages.size()) && (messages[i + 1].role == Role::Tool);
            if (!prev_is_tool) {
                out += kImStart;
                out += "user";
            }
            out += "\n<tool_response>\n";
            out.append(content);
            out += "\n</tool_response>";
            if (!next_is_tool) {
                out += kImEnd;
                out += "\n";
            }
        } else if (m.role == Role::System) {
            out += kImStart;
            out += "system\n";
            out.append(content);
            out += kImEnd;
            out += "\n";
        }
    }

    // Open assistant generation turn (exact Qwen 3.5 chat_template.jinja)
    out += kImStart;
    out += "assistant\n";
    if (qwen4_) {
        out += enable_thinking ? "<think>" : "<think></think>";
    } else if (enable_thinking) {
        out += "<think>\n";
    } else {
        out += "<think>\n\n</think>\n\n";
    }
    return out;
}

void Qwen35Dialect::reset_parser(RequestId request_id, bool start_in_thought) {
    request_id_ = request_id;
    state_ = start_in_thought ? State::InThought : State::Idle;
    strip_leading_nl_ = false;
    pending_.clear();
    tool_buf_.clear();
    tool_seq_ = 0;
}

void Qwen35Dialect::emit_text(StreamEventKind kind, std::string text, std::vector<StreamEvent>& out) {
    if (text.empty()) return;
    StreamEvent ev;
    ev.request_id = request_id_;
    ev.kind = kind;
    ev.text = std::move(text);
    out.push_back(std::move(ev));
}

void Qwen35Dialect::parse_and_emit_tool_call(const std::string& raw, std::vector<StreamEvent>& out) {
    // Expected: \n<function=NAME>\n<parameter=K>\nV\n</parameter>\n</function>\n
    const std::string_view sv(raw);
    const size_t fn_pos = sv.find(kFuncOpen);
    if (fn_pos == std::string_view::npos) {
        emit_text(StreamEventKind::ContentDelta,
                  std::string(kToolCallOpen) + raw + std::string(kToolCallClose), out);
        return;
    }
    const size_t fn_name_start = fn_pos + kFuncOpen.size();
    const size_t fn_gt = sv.find('>', fn_name_start);
    if (fn_gt == std::string_view::npos) {
        emit_text(StreamEventKind::ContentDelta,
                  std::string(kToolCallOpen) + raw + std::string(kToolCallClose), out);
        return;
    }
    const std::string_view fn_name = trim_sv(sv.substr(fn_name_start, fn_gt - fn_name_start));
    size_t body_end = sv.rfind(kFuncClose);
    if (body_end == std::string_view::npos || body_end < fn_gt + 1) {
        body_end = sv.size();
    }
    const std::string_view body = sv.substr(fn_gt + 1, body_end - (fn_gt + 1));

    std::string args_json = "{";
    bool first = true;
    size_t pos = 0;
    while (pos < body.size()) {
        const size_t p_open = body.find(kParamOpen, pos);
        if (p_open == std::string_view::npos) break;
        const size_t p_name_start = p_open + kParamOpen.size();
        const size_t p_gt = body.find('>', p_name_start);
        if (p_gt == std::string_view::npos) break;
        const std::string_view p_name = trim_sv(body.substr(p_name_start, p_gt - p_name_start));
        const size_t val_start = p_gt + 1;
        const size_t p_close = body.find(kParamClose, val_start);
        const size_t val_end = (p_close == std::string_view::npos) ? body.size() : p_close;
        const std::string_view p_val = body.substr(val_start, val_end - val_start);

        if (!first) args_json += ",";
        first = false;
        args_json += "\"";
        args_json += json_escape(p_name);
        args_json += "\":";
        args_json += encode_param_value_as_json(p_val);

        if (p_close == std::string_view::npos) break;
        pos = p_close + kParamClose.size();
    }
    args_json += "}";

    ParsedToolCall tc;
    tc.call_id = "call_" + std::to_string(request_id_) + "_" + std::to_string(++tool_seq_);
    tc.name = std::string(fn_name);
    tc.arguments_json = std::move(args_json);

    StreamEvent ev;
    ev.request_id = request_id_;
    ev.kind = StreamEventKind::ToolCallComplete;
    ev.tool_call = std::move(tc);
    out.push_back(std::move(ev));
}

void Qwen35Dialect::feed(std::string_view chunk, std::vector<StreamEvent>& out_events) {
    pending_.append(chunk);

    while (!pending_.empty()) {
        if (state_ == State::Idle) {
            if (strip_leading_nl_) {
                while (!pending_.empty() && (pending_.front() == '\n' || pending_.front() == '\r')) {
                    pending_.erase(0, 1);
                }
                if (pending_.empty()) break;
                strip_leading_nl_ = false;
            }
            if (pending_.starts_with(kThinkOpen)) {
                pending_.erase(0, kThinkOpen.size());
                if (!pending_.empty() && pending_.front() == '\n') pending_.erase(0, 1);
                state_ = State::InThought;
                continue;
            }
            if (pending_.starts_with(kToolCallOpen)) {
                pending_.erase(0, kToolCallOpen.size());
                tool_buf_.clear();
                state_ = State::InToolCall;
                continue;
            }
            if (kThinkOpen.starts_with(pending_) || kToolCallOpen.starts_with(pending_)) {
                break;
            }
            state_ = State::InContent;
            continue;
        }

        if (state_ == State::InThought) {
            const size_t close_pos = pending_.find(kThinkClose);
            const size_t tc_pos = pending_.find(kToolCallOpen);
            if (close_pos != std::string::npos && (tc_pos == std::string::npos || close_pos < tc_pos)) {
                emit_text(StreamEventKind::ReasoningDelta, pending_.substr(0, close_pos), out_events);
                pending_.erase(0, close_pos + kThinkClose.size());
                state_ = State::Idle;
                strip_leading_nl_ = true;
                continue;
            }
            if (tc_pos != std::string::npos) {
                emit_text(StreamEventKind::ReasoningDelta, pending_.substr(0, tc_pos), out_events);
                pending_.erase(0, tc_pos + kToolCallOpen.size());
                tool_buf_.clear();
                state_ = State::InToolCall;
                continue;
            }
            const size_t keep = hold_back(pending_, {kThinkClose, kToolCallOpen});
            const size_t emit_len = pending_.size() - keep;
            if (emit_len > 0) {
                emit_text(StreamEventKind::ReasoningDelta, pending_.substr(0, emit_len), out_events);
                pending_.erase(0, emit_len);
            }
            break;
        }

        if (state_ == State::InContent) {
            const size_t tc_pos = pending_.find(kToolCallOpen);
            if (tc_pos != std::string::npos) {
                emit_text(StreamEventKind::ContentDelta, pending_.substr(0, tc_pos), out_events);
                pending_.erase(0, tc_pos + kToolCallOpen.size());
                tool_buf_.clear();
                state_ = State::InToolCall;
                continue;
            }
            const size_t keep = hold_back(pending_, {kToolCallOpen});
            const size_t emit_len = pending_.size() - keep;
            if (emit_len > 0) {
                emit_text(StreamEventKind::ContentDelta, pending_.substr(0, emit_len), out_events);
                pending_.erase(0, emit_len);
            }
            break;
        }

        if (state_ == State::InToolCall) {
            const size_t close_pos = pending_.find(kToolCallClose);
            if (close_pos != std::string::npos) {
                tool_buf_.append(pending_.substr(0, close_pos));
                pending_.erase(0, close_pos + kToolCallClose.size());
                parse_and_emit_tool_call(tool_buf_, out_events);
                tool_buf_.clear();
                state_ = State::Idle;
                strip_leading_nl_ = true;
                continue;
            }
            const size_t keep = hold_back(pending_, {kToolCallClose});
            const size_t move_len = pending_.size() - keep;
            if (move_len > 0) {
                tool_buf_.append(pending_.substr(0, move_len));
                pending_.erase(0, move_len);
            }
            break;
        }
    }
}

void Qwen35Dialect::finish(std::vector<StreamEvent>& out_events) {
    if (state_ == State::InToolCall) {
        tool_buf_.append(pending_);
        pending_.clear();
        if (!tool_buf_.empty()) {
            emit_text(StreamEventKind::ContentDelta, std::string(kToolCallOpen) + tool_buf_, out_events);
            tool_buf_.clear();
        }
    } else if (!pending_.empty()) {
        if (state_ == State::InThought) {
            emit_text(StreamEventKind::ReasoningDelta, std::move(pending_), out_events);
        } else {
            emit_text(StreamEventKind::ContentDelta, std::move(pending_), out_events);
        }
        pending_.clear();
    }
    state_ = State::Idle;
}

}  // namespace helix
