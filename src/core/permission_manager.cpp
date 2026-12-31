#include <helix/connectors.hpp>
#include "helix/git_tools.hpp"
#include "helix/guardrails.hpp"
#include "helix/permission_manager.hpp"

#include "helix/shell_tools.hpp"
#include "helix/web_tools.hpp"
#include <algorithm>

namespace helix {

ProfileConfig get_builtin_profile(const std::string& name) {
    if (name == "CoD1-GSC") {
        return ProfileConfig{
            "CoD1-GSC",
            "You are the HELIX CoD1 (2003 v1.5) GSC & engine assistant.\n"
            "Rules:\n"
            "1. Never guess file paths, symbols, or line numbers; use tools to inspect the workspace.\n"
            "2. Prefer search_code and targeted read_lines (<=200 lines) or mode='outline'.\n"
            "3. Keep answers concise, technical, and grounded in inspected files.",
            {"build", "test", "check"},
        };
    }
    if (name == "General") {
        return ProfileConfig{
            "General",
            "You are a concise local C++20 coding assistant.\n"
            "Rules:\n"
            "1. Always verify file paths and symbols with tools before citing them.\n"
            "2. Use search_code and bounded read_lines instead of dumping whole files.\n"
            "3. Keep responses short and actionable.",
            {"build", "test", "check"},
        };
    }
    // Default: HELIX-Engine
    return ProfileConfig{
        "HELIX-Engine",
        "You are the HELIX-Engine local C++20/Vulkan coding assistant.\n"
        "Rules:\n"
        "1. Never fabricate file paths, symbols, or line numbers; inspect with tools first.\n"
        "2. Use list_dir / search_code to locate symbols, then read_lines (<=200 lines or mode='outline').\n"
        "3. Respect deterministic GPU/Vulkan lifetimes, clean C++20 boundaries, and keep replies concise.",
        {"build", "test", "check"},
    };
}

PermissionManager::PermissionManager(std::filesystem::path workspace_root, ProfileConfig profile)
    : profile_(std::move(profile)) {
    std::error_code ec;
    auto canon = std::filesystem::weakly_canonical(workspace_root, ec);
    workspace_root_ = ec ? std::filesystem::absolute(workspace_root) : canon;
}

bool PermissionManager::resolve_workspace_path(const std::string& rel_or_abs,
                                               std::filesystem::path& out_path,
                                               std::string& err) const {
    err = "Guardrails: path outside workspace or temporary storage, or unsafe link.";
    if (rel_or_abs.find('\0') != std::string::npos) return false;
    std::filesystem::path candidate;
    try {
        candidate = std::filesystem::path(std::u8string_view(
            reinterpret_cast<const char8_t*>(rel_or_abs.data()), rel_or_abs.size()));
    } catch (const std::filesystem::filesystem_error&) { return false; }
    const bool relative = candidate.is_relative();
    if (relative) {
        if (candidate.has_root_path()) return false;
        candidate = workspace_root_ / candidate;
    }
    if (!guardrails::within(workspace_root_, candidate) &&
        (relative || !guardrails::within(guardrails::temp(), candidate))) return false;
    err.clear();
    out_path = candidate;
    return true;
}

PermissionResult PermissionManager::check_tool(const ParsedToolCall& call, const JsonValue& parsed_args) const {
    PermissionResult res;

    if (call.name=="ssh" || call.name=="ftp" || call.name=="blender" || call.name=="comfyui")
        return connectors::preview(workspace_root_,call);

    // Workspace-scoped read-only tools
    if (call.name == "read_lines" || call.name == "search_code" || call.name == "list_dir") {
        std::string p;
        if (const JsonValue* pv = parsed_args.get("path"); pv && pv->is_string()) {
            p = pv->s;
        }
        std::string perr;
        if (!resolve_workspace_path(p, res.resolved_path, perr)) {
            res.decision = PermissionDecision::Deny;
            res.reason = perr;
            return res;
        }
        res.decision = PermissionDecision::Allow;
        res.reason = "workspace read-only";
        return res;
    }

    // Read-only Git inspection of the selected repository (TOOL-03).
    if (call.name == "git_inspect") {
        std::string p;
        if (const JsonValue* pv = parsed_args.get("path"); pv && pv->is_string()) {
            p = pv->s;
        }
        std::string perr;
        if (!resolve_workspace_path(p, res.resolved_path, perr)) {
            res.decision = PermissionDecision::Deny;
            res.reason = perr;
            return res;
        }
        res.decision = PermissionDecision::Allow;
        res.reason = "read-only Git inspection";
        return res;
    }

    // Local Git change to the selected repository (TOOL-04). The preview shows
    // the exact target and resulting change; approval gates the write, and
    // execute() re-validates everything before touching the index or refs.
    if (call.name == "git_change") {
        const auto pv = GitChangeTools::preview(workspace_root_, parsed_args);
        if (!pv.ok) {
            res.decision = PermissionDecision::Deny;
            res.reason = pv.error;
            return res;
        }
        res.decision = PermissionDecision::RequireApproval;
        res.reason = pv.text +
                     "\nLocal only: no network, no push, no history rewrite, no forced ref updates.\n";
        return res;
    }

    // Workspace-scoped file modification (requires snapshot in Phase 1B)
    if (call.name == "download_file") {
        auto url = parsed_args.get("url"), path = parsed_args.get("path");
        std::error_code ec;
        res.reason = "Expected direct public HTTPS and a new workspace file";
        if (!url || !path || !WebTools::valid_url(url->s) ||
            !resolve_workspace_path(path->s, res.resolved_path, res.reason) ||
            !guardrails::within(workspace_root_, res.resolved_path) ||
            !guardrails::writable(workspace_root_, res.resolved_path) ||
            std::filesystem::exists(res.resolved_path, ec) || ec) return res;
        res.decision = PermissionDecision::RequireApproval;
        res.reason = "Network: one direct public HTTPS download, up to 64 MiB. No redirects or execution.\n" + url->s + "\n" + path->s;
        return res;
    }
    if (call.name == "edit_block") {
        const JsonValue* pv = parsed_args.get("path");
        if (!pv || !pv->is_string()) {
            res.decision = PermissionDecision::Deny;
            res.reason = "missing path";
            return res;
        }
        std::string perr;
        if (!resolve_workspace_path(pv->s, res.resolved_path, perr) ||
            !guardrails::writable(workspace_root_, res.resolved_path)) {
            res.decision = PermissionDecision::Deny;
            res.reason = perr.empty() ? "Guardrails: read-only path" : perr;
            return res;
        }
        res.decision = PermissionDecision::Allow;
        res.reason = "workspace edit (snapshot required)";
        return res;
    }

    if (call.name == "run_cmd" || call.name == "helix_action") {
        res.decision = PermissionDecision::Deny;
        const bool build = call.name == "helix_action";
        res.reason = ShellTools::invalid(call.name, parsed_args);
        if (!res.reason.empty()) return res;
        if (!ShellTools::available(workspace_root_, build)) {
            res.reason = "Guardrails: isolated tool unavailable for this workspace";
            return res;
        }
        auto operation = parsed_args.get(build ? "action" : "cmd")->s;
        if (build) {
            const auto& allowed = profile_.allowed_helix_actions;
            if (std::find(allowed.begin(), allowed.end(), operation) == allowed.end()) {
                res.reason = "Build action disabled by profile";
                return res;
            }
            if (auto target = parsed_args.get("target")) operation += " " + target->s;
        }
        auto timeout = parsed_args.get("timeout_s");
        operation += "\n\nTime limit up to " + std::to_string(build ? 180 : timeout ? timeout->i : 60) + " seconds";
        const auto root = workspace_root_.u8string();
        res.decision = PermissionDecision::RequireApproval;
        res.reason = "Temporary AppContainer copy, no network. Project code may run. Changes discarded.\n" +
            std::string(root.begin(), root.end()) + "\n\n" + (build ? "CMake Release / " : "cmd.exe /d /s /c ") + operation;
        return res;
    }

    // Read-only network tool: HTTPS to search providers, no filesystem access.
    if (call.name == "web_search") {
        res.decision = PermissionDecision::Allow;
        res.reason = "public HTTPS search";
        return res;
    }

    res.decision = PermissionDecision::Deny;
    res.reason = "unknown tool '" + call.name + "'";
    return res;
}

PermissionResult PermissionManager::check_cloud_consent(const std::string& preview_summary) const {
    return PermissionResult{
        PermissionDecision::RequireApproval,
        "cloud forwarding requires explicit user consent (" + preview_summary + ")",
        {},
    };
}

}  // namespace helix
