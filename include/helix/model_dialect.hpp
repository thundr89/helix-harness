#pragma once

#include "helix/llm_backend.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace helix {

/// Model-family dialect: renders chat prompts matching the model's exact template
/// and incrementally parses streaming text into ReasoningDelta / ContentDelta / ToolCallComplete.
class IModelDialect {
public:
    virtual ~IModelDialect() = default;

    virtual std::string_view name() const = 0;

    /// Render the full prompt string (with special tokens) for tokenization.
    virtual std::string render_prompt(const std::vector<Message>& messages,
                                      const std::vector<ToolSchema>& tools,
                                      bool enable_thinking) const = 0;

    /// Reset streaming parser state before a new request.
    /// `start_in_thought` is true when the rendered prompt already opened a thinking block (e.g. Qwen 3.5 `<think>\n`).
    virtual void reset_parser(RequestId request_id, bool start_in_thought = false) = 0;

    /// Feed newly decoded UTF-8 text piece; emits 0..N events into `out_events`.
    virtual void feed(std::string_view chunk, std::vector<StreamEvent>& out_events) = 0;

    /// Flush any buffered tail at end-of-stream.
    virtual void finish(std::vector<StreamEvent>& out_events) = 0;
};

/// Gemma 4 dialect (`<|turn>`, `<|channel>thought\n...<channel|>`, `<|tool_call>call:NAME{...}<tool_call|>`).
class Gemma4Dialect final : public IModelDialect {
public:
    std::string_view name() const override { return "gemma4"; }

    std::string render_prompt(const std::vector<Message>& messages,
                              const std::vector<ToolSchema>& tools,
                              bool enable_thinking) const override;

    void reset_parser(RequestId request_id, bool start_in_thought = false) override;
    void feed(std::string_view chunk, std::vector<StreamEvent>& out_events) override;
    void finish(std::vector<StreamEvent>& out_events) override;

private:
    enum class State {
        Idle,
        InThought,
        InContent,
        InToolCall,
    };

    RequestId request_id_ = 0;
    State state_ = State::Idle;
    std::string pending_;
    std::string tool_buf_;
    uint64_t tool_seq_ = 0;

    void emit_text(StreamEventKind kind, std::string text, std::vector<StreamEvent>& out);
    void parse_and_emit_tool_call(const std::string& raw, std::vector<StreamEvent>& out);
};

/// Qwen 3.5 dialect (`<|im_start|>`, `<|im_end|>`, `<think>\n...\n</think>`, `<tool_call>\n<function=NAME>...`).
class Qwen35Dialect final : public IModelDialect {
public:
    explicit Qwen35Dialect(bool qwen4 = false) : qwen4_(qwen4) {}
    std::string_view name() const override { return qwen4_ ? "qwen4" : "qwen35"; }
private:
    bool qwen4_;
public:

    std::string render_prompt(const std::vector<Message>& messages,
                              const std::vector<ToolSchema>& tools,
                              bool enable_thinking) const override;

    void reset_parser(RequestId request_id, bool start_in_thought = false) override;
    void feed(std::string_view chunk, std::vector<StreamEvent>& out_events) override;
    void finish(std::vector<StreamEvent>& out_events) override;

private:
    enum class State {
        Idle,
        InThought,
        InContent,
        InToolCall,
    };

    RequestId request_id_ = 0;
    State state_ = State::Idle;
    bool strip_leading_nl_ = false;
    std::string pending_;
    std::string tool_buf_;
    uint64_t tool_seq_ = 0;

    void emit_text(StreamEventKind kind, std::string text, std::vector<StreamEvent>& out);
    void parse_and_emit_tool_call(const std::string& raw, std::vector<StreamEvent>& out);
};

}  // namespace helix
