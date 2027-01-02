#pragma once

#include "helix/permission_manager.hpp"
#include "helix/tool_schema.hpp"

#include <filesystem>
#include <functional>
#include <vector>
#include <string>

namespace helix {

struct ToolOutput {
    bool ok = false;
    std::string content;        // bounded output returned to the model
    bool truncated = false;
    std::string full_log_path;  // populated when truncated
    std::string edit_report{};  // user-facing diff, never inserted into model tool context
    std::string review_status{}; // subagent status for UI/log, never inserted into model tool context
};

using SearchRanker = std::function<void(std::vector<std::string>&)>;

class ReadTools {
public:
    ReadTools(std::filesystem::path workspace_root, std::filesystem::path log_dir);

    ToolOutput execute(const ParsedToolCall& call,
                       const JsonValue& parsed_args,
                       const std::filesystem::path& resolved_path,
                       int output_token_limit, const SearchRanker& rank = {}) const;

private:
    std::filesystem::path workspace_root_;
    std::filesystem::path log_dir_;

    ToolOutput run_read_lines(const std::filesystem::path& file_path,
                              const JsonValue& args,
                              const std::string& call_id,
                              int token_limit) const;

    ToolOutput run_search_code(const std::filesystem::path& search_root,
                               const JsonValue& args,
                               const std::string& call_id,
                               int token_limit, const SearchRanker& rank) const;

    ToolOutput run_list_dir(const std::filesystem::path& dir_root,
                            const JsonValue& args,
                            const std::string& call_id,
                            int token_limit) const;

    ToolOutput apply_budget(const std::string& raw,
                            const std::string& call_id,
                            int token_limit) const;
};

}  // namespace helix
