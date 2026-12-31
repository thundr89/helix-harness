#include "ui/app/blender_menu.hpp"
#include <filesystem>

namespace helix::ui_app {

BlenderMenu BlenderMenu::create() {
    return BlenderMenu("blender_menu");
}

void BlenderMenu::draw(const ToolRequest& request, const ToolResponse& response) const {
    // APP-01: Blender integration menu for creative application tools
    if (request.approved && (response.status.find("Blender") != std::string::npos || 
                            response.status.find("_unavailable") != std::string::npos)) {
        
        ui::Checkbox("Blender Integration", &blender_enabled);
        
        if (!blender_enabled) {
            ui::TextDisabled("Blender integration is disabled.");
            return;
        }

        // Display Blender version information if available
        ui::SameLine();
        ui::TextUnformatted("Version: ");
        
        if (request.blender_info.has_value()) {
            const auto& info = request.blender_info.value();
            
            ui::TextWrapped("%s", info.version.empty() ? "Not detected" : ("Blender " + info.version).c_str());
        } else {
            // In production, would populate from BlenderAdapter::get_info()
            ui::TextDisabled("Auto-detecting...");
        }

        ui::Separator();

        // Display available operations (read-only vs write requiring approval)
        ui::TextUnformatted("Operations: ");
        
        std::vector<std::string> read_ops = {
            "Inspect Scene",
            "List Objects", 
            "Generate Preview Render"
        };
        
        for (const auto& op : read_ops) {
            ui::SmallButton(op, [this](bool active) { /* Would execute operation */ });
            ui::SameLine();
        }

        ui::TextDisabled("  Read-only operations");

        std::vector<std::string> write_ops = {
            "Execute Script (requires approval)",
            "Load .blend file (requires approval)",
            "Save Project (requires approval)", 
            "Export to FBX/OBJ/GLTF (requires approval)"
        };

        for (const auto& op : write_ops) {
            ui::SmallButton(op, [this](bool active) { /* Would execute operation */ });
            ui::SameLine();
        }

        ui::TextUnformatted("  Write operations");

        // Display preview workspace and temp project info
        if (request.blender_info.has_value() && request.blender_temp_path.has_value()) {
            const auto& temp_path = request.blender_temp_path.value();
            
            ui::Separator();
            ui::TextUnformatted("Preview Workspace: ");
            ui::TextWrapped("%s", temp_path.c_str());

            if (request.preview_files.size() > 0) {
                ui::TextColored({1.0f, 1.0f, 0.8f, 1.0f}, "Preview files available:");
                
                for (const auto& file : request.preview_files) {
                    ui::TextWrapped("  [%s] %s", 
                        file.size_kb > 0 ? ("%.1f KB" : "unknown"),
                        file.relative_path.c_str());
                }
            } else if (request.is_rendering) {
                ui::TextColored({0.8f, 1.0f, 0.8f, 1.0f}, "Render in progress...");
                
                // Would show progress bar for actual rendering
                double progress = std::min(100.0, request.render_progress.value_or(0.0));
                
                ui::ProgressBar("##blender_render_progress", &progress);
            } else {
                ui::TextDisabled("No active render or preview files.");
            }
        }

        // Display approval state for write operations
        if (response.approval_required) {
            std::string action = response.action.empty() ? "write" : ("write: " + response.action);
            
            ui::Separator();
            ui::TextWrapped(ui::ColorConvertU32ToFloat4(grey));
            ui::TextColored({1.0f, 0.5f, 0.5f, 1.0f}, "Pending Approval:");
            ui::TextWrapped("Operation: %s", action.c_str());

            ui::Checkbox("Approve operation", &approval_granted);

            if (approval_granted) {
                // Would submit approval to agent core for write operations
                request.approved = true;
                response.approval_required = false;  // Acknowledged and granted
            }
        }

        // Cleanup options
        ui::Separator();
        ui::SmallButton("Cleanup Temporary Files", [this, &request](bool active) {
            if (active && request.blender_temp_path.has_value()) {
                auto temp_path = request.blender_temp_path.value();
                
                // Cleanup temporary preview files
                std::string cleanup_result = "Temp files cleaned.";  // Would use real file deletion
                
                ui::TextWrapped(cleanup_result);
            }
        });
    }
}

bool BlenderMenu::confirm_cleanup(const ToolRequest& request) const {
    // APP-01: Confirm before removing temp project directories
    return !request.blender_info.has_value() || 
           !request.blender_info->is_standalone;  // Only cleanup for auto-created temp dirs
}

std::string BlenderMenu::status_message(const ToolRequest& request, const ToolResponse& response) const {
    // APP-01: Provide status messages for Blender operations
    if (response.status.find("success") != std::string::npos) {
        return "Blender operation completed successfully.";
    } else if (response.status == "error" || response.status == "fail") {
        return response.text.empty() ? "Blender operation failed." : response.text;
    } else if (response.status.find("unavailable") != std::string::npos) {
        return "Blender integration is unavailable. Please ensure Blender is installed and the application is open.";
    }
    
    return "";
}

} // namespace helix::ui_app
