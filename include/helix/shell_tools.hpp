#pragma once
#include "helix/read_tools.hpp"
#include <atomic>
#include <chrono>
#include <filesystem>
#include <string>

namespace helix {
struct ShellExecResult {
    bool launched = false, timed_out = false, cancelled = false;
    int exit_code = -1;
    std::string raw_output, error_signature, missing_program, triage_status;
    ToolOutput tool_output;
};

class ShellTools {
  public:
    using Clock = std::chrono::steady_clock;
    explicit ShellTools(std::filesystem::path workspace) : root_(std::move(workspace)) {}
    static bool probe_powershell(const std::atomic<bool>& cancel);
    static std::string program(const JsonValue& args);
    static bool available(const std::filesystem::path &workspace, bool build);
    // Validation is shared by the approval gate and the process launcher.
    static std::string invalid(const std::string &tool, const JsonValue &args);
    ShellExecResult execute(const std::string &tool, const JsonValue &args, int token_limit,
                            const std::atomic<bool> &cancel,
                            Clock::time_point deadline = Clock::time_point::max(), bool powershell = false,
                            bool enable_triage = true, bool enable_cpu_ranker = false) const;

  private:
    std::filesystem::path root_;
};
} // namespace helix
