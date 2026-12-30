#include "helix/permission_manager.hpp"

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
    std::error_code ec;
    std::filesystem::path candidate = rel_or_abs.empty()
                                          ? workspace_root_
                                          : std::filesystem::path(rel_or_abs);
    if (candidate.is_relative()) {
        candidate = workspace_root_ / candidate;
    }
    candidate = std::filesystem::weakly_canonical(candidate, ec);
    if (ec) {
        err = "cannot canonicalize path: " + ec.message();
        return false;
    }

    // Strict prefix check using lexically_relative (works across Windows drive letters too)
    const auto rel = candidate.lexically_relative(workspace_root_);
    if (rel.empty()) {
        // Different root/drive on Windows
        err = "path escapes workspace root";
        return false;
    }
    for (const auto& part : rel) {
        if (part == "..") {
            err = "path escapes workspace root";
            return false;
        }
    }
    out_path = candidate;
    return true;
}

PermissionResult PermissionManager::check_tool(const ParsedToolCall& call, const JsonValue& parsed_args) const {
    PermissionResult res;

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

    // Workspace-scoped file modification (requires snapshot in Phase 1B)
    if (call.name == "edit_block") {
        const JsonValue* pv = parsed_args.get("path");
        if (!pv || !pv->is_string()) {
            res.decision = PermissionDecision::Deny;
            res.reason = "missing path";
            return res;
        }
        std::string perr;
        if (!resolve_workspace_path(pv->s, res.resolved_path, perr)) {
            res.decision = PermissionDecision::Deny;
            res.reason = "write outside workspace is forbidden: " + perr;
            return res;
        }
        res.decision = PermissionDecision::Allow;
        res.reason = "workspace edit (snapshot required)";
        return res;
    }

    // Pre-approved HELIX actions from profile
    if (call.name == "helix_action") {
        const JsonValue* av = parsed_args.get("action");
        const std::string action = (av && av->is_string()) ? av->s : "";
        const auto& allowed = profile_.allowed_helix_actions;
        if (std::find(allowed.begin(), allowed.end(), action) != allowed.end()) {
            res.decision = PermissionDecision::Allow;
            res.reason = "profile-approved helix_action";
        } else {
            res.decision = PermissionDecision::RequireApproval;
            res.reason = "helix_action '" + action + "' is not pre-approved in profile " + profile_.name;
        }
        return res;
    }

    // Arbitrary shell execution always requires explicit user approval
    if (call.name == "run_cmd") {
        res.decision = PermissionDecision::RequireApproval;
        res.reason = "arbitrary shell execution requires user approval";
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
