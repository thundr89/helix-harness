#pragma once

#include "ui/menu_base.hpp"
#include <string>
#include <vector>
#include <optional>

namespace helix::ui_app {

/// APP-02: ComfyUI integration menu for creative application tools
/// Provides workflow management, node discovery, job monitoring UI
class ComfyUIMenu : public MenuBase {
public:
    static ComfyUIMenu create();

    void draw(const ToolRequest& request, const ToolResponse& response) const override;
    bool confirm_cleanup(const ToolRequest& request) const override;
    std::string status_message(const ToolRequest& request, const ToolResponse& response) const override;

private:
    bool comfyui_enabled = false;      // Whether ComfyUI integration is enabled (APP-02 requires approval for writes)
    bool approval_granted = false;     // User-granted approval for pending write operations
};

} // namespace helix::ui_app
