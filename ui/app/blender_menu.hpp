#pragma once

#include "ui/menu_base.hpp"
#include <string>
#include <vector>
#include <optional>

namespace helix::ui_app {

/// APP-01: Blender integration menu for creative application tools
/// Provides scene inspection, preview rendering, and approval-based write operations
class BlenderMenu : public MenuBase {
public:
    static BlenderMenu create();

    void draw(const ToolRequest& request, const ToolResponse& response) const override;
    bool confirm_cleanup(const ToolRequest& request) const override;
    std::string status_message(const ToolRequest& request, const ToolResponse& response) const override;

private:
    bool blender_enabled = false;  // Whether Blender integration is enabled (APP-01 requires approval for writes)
    bool approval_granted = false;  // User-granted approval for pending write operations
};

} // namespace helix::ui_app
