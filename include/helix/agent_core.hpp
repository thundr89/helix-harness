#pragma once

#include "helix/edit_tools.hpp"
#include "helix/git_tools.hpp"
#include "helix/llm_backend.hpp"
#include "helix/loop_guard.hpp"
#include "helix/permission_manager.hpp"
#include "helix/read_tools.hpp"
#include "helix/shell_tools.hpp"
#include "helix/snapshot_manager.hpp"
#include "helix/tool_schema.hpp"
#include "helix/trace_logger.hpp"
#include "helix/web_tools.hpp"

#include <atomic>
#include <set>
#include <functional>
#include <string>
#include <vector>

namespace helix {

struct ExecutionBudget {
    int max_steps = 8;
    bool local_read_only = false;
    double max_wall_seconds = 120.0;
    int64_t max_total_tokens = 24000;
    bool cpu_ranker = false;
    bool build_triage = true;
    bool change_review = true;
    bool git_triage = true;
};

struct AgentCallbacks {
    std::function<void(const std::vector<Message>&, const std::vector<ToolSchema>&, const SamplingParams&)> on_context;
    std::function<void(const std::string&)> on_retry;
    std::function<void(const std::string&)> on_reasoning_delta;
    std::function<void(const std::string&)> on_content_delta;
    std::function<void(const ParsedToolCall&)> on_tool_call;
    std::function<void(const ParsedToolCall&, const ToolOutput&)> on_tool_result;
    std::function<void(int step, const RequestMetrics&)> on_step_metrics;
    /// Invoked when LoopGuard interrupts a stream or tool loop.
    std::function<void(const std::string& reason)> on_loop_detected;
    /// Invoked when PermissionManager returns RequireApproval; return true to approve.
    std::function<bool(const ParsedToolCall&, const PermissionResult&)> on_approval_request;
    std::function<void(const std::string&)> on_ranking;
    /// Unified status callback for local subagents (e.g. "CPU ranker", "Build triage", "Change review").
    std::function<void(const std::string& agent, const std::string& status)> on_subagent;
};

struct AgentTurnResult {
    bool ok = false;
    std::string final_text;
    std::string stop_reason;  // "done", "loop_guard", "budget_steps", "budget_time", "budget_tokens", "cancelled", "error"
    std::string loop_reason;
    std::string error;
    int steps_taken = 0;
    int tool_calls_executed = 0;
    int64_t total_generated_tokens = 0;
    TransactionId tx_id = 0;
    RequestMetrics last_metrics;
    std::string finish_reason;
    bool thinking_fallback = false;
};

class AgentCore {
public:
    AgentCore(ILlmBackend& backend,
              std::filesystem::path workspace_root,
              ProfileConfig profile);

    /// Resets conversation history and backend KV session (keeps profile & tools).
    void reset();
    void prefer_powershell(bool enabled);
    bool using_powershell() const { return ps_active_; }
    // Restore only visible chat turns. Never replay actions or pending approvals.
    void restore_chat(const std::vector<Message>& previous);

    /// Switch active profile (resets session so prefix cache stays consistent).
    void set_profile(ProfileConfig profile);

    /// Runs one user turn (may execute multiple tool steps within `budget`).
    AgentTurnResult run_user_turn(const std::string& user_text,
                                  const SamplingParams& base_sampling,
                                  const ExecutionBudget& budget,
                                  const AgentCallbacks& cb,
                                  std::vector<ImageInput> user_images = {});

    /// Thread-safe cancellation of any in-flight generation.
    void cancel_active();

    /// Conflict-aware rollback of the most recent edit transaction.
    bool undo_last_turn(RollbackReport& report, std::string& err);

    /// Base prompt token cost (system prompt + all tool schemas + a tiny user probe).
    std::optional<int64_t> measure_base_overhead(bool enable_thinking) const;

    const ProfileConfig& profile() const { return perm_.profile(); }
    const std::vector<Message>& history() const { return messages_; }
    SnapshotManager& snapshots() { return snapshots_; }
    const TraceLogger& trace_logger() const { return trace_logger_; }

private:
    ILlmBackend& backend_;
    SchemaValidator validator_;
    PermissionManager perm_;
    SnapshotManager snapshots_;
    ReadTools read_tools_;
    GitTools git_tools_;
    GitChangeTools git_change_;
    WebTools web_tools_;
    EditTools edit_tools_;
    LoopGuard loop_guard_;
    TraceLogger trace_logger_;
    std::vector<ToolSchema> tool_schemas_;
    std::vector<Message> messages_;
    std::set<std::string> missing_programs_;
    bool ps_active_ = false, ps_probed_ = false, ps_preferred_ = false;
    std::string shell_note_;
    std::atomic<RequestId> next_req_id_{1};
    std::atomic<RequestId> active_req_id_{0};
    std::atomic<bool> cancel_requested_{false};
};

}  // namespace helix
