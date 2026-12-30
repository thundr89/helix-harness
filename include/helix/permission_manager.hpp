#pragma once

#include "helix/tool_schema.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace helix {

enum class PermissionDecision {
    Allow,
    RequireApproval,
    Deny,
};

struct PermissionResult {
    PermissionDecision decision = PermissionDecision::Deny;
    std::string reason;
    std::filesystem::path resolved_path;
};

struct ProfileConfig {
    std::string name;
    std::string system_prompt;
    std::vector<std::string> allowed_helix_actions;
};

/// Returns one of the built-in profiles ("HELIX-Engine", "CoD1-GSC", "General").
ProfileConfig get_builtin_profile(const std::string& name);

class PermissionManager {
public:
    PermissionManager(std::filesystem::path workspace_root, ProfileConfig profile);

    /// Validates that `rel_or_abs` stays in the workspace or explicitly names a temporary path.
    bool resolve_workspace_path(const std::string& rel_or_abs,
                                std::filesystem::path& out_path,
                                std::string& err) const;

    /// Evaluates a schema-validated tool call against the v2 permission matrix.
    PermissionResult check_tool(const ParsedToolCall& call, const JsonValue& parsed_args) const;

    /// Cloud forwarding always requires explicit user consent with payload preview.
    PermissionResult check_cloud_consent(const std::string& preview_summary) const;

    const std::filesystem::path& workspace_root() const { return workspace_root_; }
    const ProfileConfig& profile() const { return profile_; }

private:
    std::filesystem::path workspace_root_;
    ProfileConfig profile_;
};

}  // namespace helix
