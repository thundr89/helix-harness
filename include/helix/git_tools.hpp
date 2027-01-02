#pragma once

#include "helix/read_tools.hpp"  // ToolOutput
#include "helix/tool_schema.hpp"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <string>

namespace helix {

/// Which Git backend serves an inspection. Auto prefers the internal libgit2
/// backend and falls back to a hardened external git.exe when the workspace
/// cannot be opened in-process (or libgit2 reports it unavailable).
enum class GitBackend { Auto, Internal, External };

/// TOOL-03: read-only inspection of the selected repository (status, diff,
/// staged diff, log, show, blame and branch listing). Interactive prompts,
/// pagers, external diff helpers, textconv and fsmonitor are disabled for
/// every external call; both backends render the same canonical text.
class GitTools {
public:
    explicit GitTools(std::filesystem::path workspace_root, std::filesystem::path log_dir = {});

    ToolOutput execute(const ParsedToolCall& call,
                       const JsonValue& parsed_args,
                       int output_token_limit,
                       const std::atomic<bool>* cancel = nullptr,
                       std::chrono::steady_clock::time_point deadline =
                           std::chrono::steady_clock::time_point::max(),
                       GitBackend backend = GitBackend::Auto,
                       bool enable_triage = true) const;

    /// Direct operation entry point shared by execute() and the tests.
    /// `path` is workspace-relative (UTF-8, '/'), `rev` defaults to HEAD
    /// (blame ignores it: libgit2 has no rev-aware blame, so blame always
    /// inspects HEAD on both backends), `limit` bounds log/branches
    /// (<=0 means the default 30), `start_line` filters blame hunks
    /// (<=0 means no filter).
    ToolOutput inspect(const std::string& operation,
                       const std::string& path,
                       const std::string& rev,
                       int limit,
                       int start_line,
                       GitBackend backend,
                       const std::atomic<bool>* cancel = nullptr,
                       std::chrono::steady_clock::time_point deadline =
                           std::chrono::steady_clock::time_point::max()) const;

    /// True when a hardened git.exe was found under Program Files.
    static bool external_available();

private:
    std::filesystem::path workspace_root_;
    std::filesystem::path log_dir_;
};

/// Approval preview for one git_change request: the exact target and the
/// change it will make. Empty `error` with ok=false means the request is
/// invalid; `text` is what the approval dialog shows.
struct ChangePreview {
    bool ok = false;
    std::string text;
    std::string error;
};

/// TOOL-04: the write side of the selected repository - stage, unstage,
/// commit and branch creation. Writes run in-process through libgit2 only;
/// git.exe is never used for mutations, there is no network path (no push,
/// fetch or pull), and refs are only ever created, never moved or deleted
/// (force and history rewriting stay behind the separately gated shell).
/// Every operation requires approval; ChangePreview builds the exact
/// target-and-changes description for the approval dialog.
class GitChangeTools {
public:
    explicit GitChangeTools(std::filesystem::path workspace_root);

    ToolOutput execute(const ParsedToolCall& call,
                       const JsonValue& parsed_args,
                       int output_token_limit,
                       const std::atomic<bool>* cancel = nullptr,
                       std::chrono::steady_clock::time_point deadline =
                           std::chrono::steady_clock::time_point::max()) const;

    /// Validates one request and renders the approval preview (exact target
    /// and resulting change). Read-only: never mutates the repository.
    static ChangePreview preview(const std::filesystem::path& workspace_root,
                                 const JsonValue& parsed_args);

private:
    std::filesystem::path workspace_root_;
};

}  // namespace helix
