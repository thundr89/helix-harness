#pragma once

#include "helix/read_tools.hpp"
#include "helix/tool_schema.hpp"

#include <filesystem>
#include <string>

namespace helix {

struct ShellExecResult {
    bool launched = false;
    bool timed_out = false;
    int exit_code = -1;
    std::string raw_output;
    std::string error_signature;  // normalized first error line when exit_code != 0
    ToolOutput tool_output;
};

class ShellTools {
public:
    ShellTools(std::filesystem::path workspace_root, std::filesystem::path log_dir);

    ShellExecResult execute_run_cmd(const std::string& call_id,
                                    const JsonValue& parsed_args,
                                    int output_token_limit) const;

    ShellExecResult execute_helix_action(const std::string& call_id,
                                         const JsonValue& parsed_args,
                                         int output_token_limit) const;

private:
    std::filesystem::path workspace_root_;
    std::filesystem::path log_dir_;

    ShellExecResult run_process(const std::string& call_id,
                                const std::string& cmd,
                                int timeout_s,
                                int output_token_limit) const;
};

}  // namespace helix
