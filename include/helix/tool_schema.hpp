#pragma once

#include "helix/llm_backend.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace helix {

struct JsonValue {
    enum class Type { Null, Bool, Int, Double, String, Array, Object };
    Type type = Type::Null;
    bool b = false;
    int64_t i = 0;
    double d = 0.0;
    std::string s;
    std::vector<JsonValue> arr;
    std::map<std::string, JsonValue> obj;

    bool is_null() const { return type == Type::Null; }
    bool is_bool() const { return type == Type::Bool; }
    bool is_int() const { return type == Type::Int; }
    bool is_string() const { return type == Type::String; }
    bool is_object() const { return type == Type::Object; }

    const JsonValue* get(const std::string& key) const {
        if (type != Type::Object) return nullptr;
        auto it = obj.find(key);
        return it == obj.end() ? nullptr : &it->second;
    }
};

/// Strict JSON parser: rejects truncated JSON, trailing tokens, invalid escapes, and duplicate object keys.
bool parse_json_strict(std::string_view text, JsonValue& out, std::string& err);

enum class ParamType {
    String,
    Integer,
    Boolean,
};

struct ParamSpec {
    std::string name;
    ParamType type = ParamType::String;
    bool required = false;
    bool non_empty = false;
    std::optional<int64_t> min_val;
    std::optional<int64_t> max_val;
    std::vector<std::string> enum_values;
    std::string description;
};

struct ToolSpec {
    std::string name;
    std::string description;
    int output_token_limit = 1000;
    std::vector<ParamSpec> params;

    /// Generates the JSON Schema object for `parameters`.
    std::string to_parameters_json_schema() const;

    /// Converts to the compact ToolSchema passed to ILlmBackend.
    ToolSchema to_tool_schema() const;
};

/// Returns the 6 core HELIX tools with their Phase 0C / v2 design token limits.
std::vector<ToolSpec> builtin_helix_tools();

/// Builds the Basalt Guard grammar JSON object for a tool list.
/// `tool_choice`: "auto", "required", "none", or a specific tool name.
std::string build_basalt_tools_grammar_json(const std::vector<ToolSpec>& specs,
                                            const std::string& tool_choice,
                                            bool enable_thinking);

struct ValidationResult {
    bool ok = false;
    std::string error;
    JsonValue parsed_args;
    const ToolSpec* matched_spec = nullptr;
};

class SchemaValidator {
public:
    explicit SchemaValidator(std::vector<ToolSpec> specs);

    ValidationResult validate(const ParsedToolCall& call) const;
    const std::vector<ToolSpec>& specs() const { return specs_; }
    std::vector<ToolSchema> tool_schemas() const;

private:
    std::vector<ToolSpec> specs_;
};

}  // namespace helix
