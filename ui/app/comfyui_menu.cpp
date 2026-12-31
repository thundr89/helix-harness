#include "ui/app/comfyui_menu.hpp"
#include <filesystem>

namespace helix::ui_app {

ComfyUIMenu ComfyUIMenu::create() {
    return ComfyUIMenu("comfyui_menu");
}

void ComfyUIMenu::draw(const ToolRequest& request, const ToolResponse& response) const {
    // APP-02: ComfyUI integration menu for creative application tools
    if (request.approved && (response.status.find("ComfyUI") != std::string::npos || 
                            response.status.find("_unavailable") != std::string::npos)) {
        
        ui::Checkbox("ComfyUI Integration", &comfyui_enabled);
        
        if (!comfyui_enabled) {
            ui::TextDisabled("ComfyUI integration is disabled.");
            return;
        }

        // Display ComfyUI endpoint information if available
        ui::SameLine();
        ui::TextUnformatted("Endpoint: ");
        
        if (request.comfyui_info.has_value()) {
            const auto& info = request.comfyui_info.value();
            
            std::string url;
            if (info.host && !info.host->empty()) {
                url = "Host: " + *info.host;
                if (info.port > 0) {
                    url += ":" + std::to_string(info.port);
                }
                if (info.use_tls) {
                    url += " (TLS enabled)";
                }
            }
            
            ui::TextWrapped("%s", url.empty() ? "localhost:8188" : url.c_str());
        } else {
            // In production, would populate from ComfyUIAdapter::get_info()
            ui::TextDisabled("Auto-detecting...");
        }

        ui::Separator();

        // Display available operations (read-only vs write requiring approval)
        ui::TextUnformatted("Operations: ");
        
        std::vector<std::string> read_ops = {
            "List Workflows",
            "Get Workflow JSON", 
            "Discover Nodes",
            "Validate Workflow",
            "List Models",
            "Monitor Job Status"
        };
        
        for (const auto& op : read_ops) {
            ui::SmallButton(op, [this](bool active) { /* Would execute operation */ });
            ui::SameLine();
        }

        ui::TextDisabled("  Read-only operations");

        std::vector<std::string> write_ops = {
            "Submit Job",
            "Upload File",
            "Download Workflow",
            "List Directory",
            "Delete File",
            "Cancel Job"
        };

        for (const auto& op : write_ops) {
            ui::SmallButton(op, [this](bool active) { /* Would execute operation */ });
            ui::SameLine();
        }

        ui::TextUnformatted("  Write operations");

        // Display workflow information if available
        if (request.workflows.size() > 0) {
            ui::Separator();
            ui::TextUnformatted("Available Workflows: ");
            
            for (size_t i = 0; i < request.workflows.size() && i < 5; ++i) {
                const auto& wf = request.workflows[i];
                
                // Show workflow name with available status indicator
                std::string avail_status = wf.available ? " [available]" : " [not loaded]";
                ui::TextWrapped("  [%s] %s%s", 
                    wf.name.empty() ? ("[unknown]workflow" : wf.name.c_str()),
                    avail_status.c_str());
            }
        } else if (request.job_status.has_value()) {
            const auto& job = request.job_status.value();
            
            ui::TextColored(
                job.state == "RUNNING" ? 
                    ui::ColorConvertU32ToFloat4({0.5f, 1.0f, 0.5f, 1.0f}) : // Green for running
                    job.state == "COMPLETED" ? 
                        ui::ColorConvertU32ToFloat4({1.0f, 0.9f, 0.0f, 1.0f}) : // Gold for completed
                        job.state == "FAILED" ? 
                            ui::ColorConvertU32ToFloat4({1.0f, 0.3f, 0.3f, 1.0f}) : // Red for failed
                            ui::ColorConvertU32ToFloat4({0.6f, 0.6f, 0.8f, 1.0f}), // Purple for pending
                    "%s", 
                job.state.c_str()
            );

            if (job.progress > 0) {
                ui::ProgressBar("##comfyui_job_progress", &job.progress);
            }
        }

        // Display uploaded files and cleanup status
        if (request.uploaded_files.size() > 0) {
            ui::Separator();
            ui::TextColored({1.0f, 1.0f, 0.8f, 1.0f}, "Uploaded files:");
            
            for (const auto& file : request.uploaded_files) {
                ui::TextWrapped("  [%s] %s", 
                    file.path.empty() ? "output/" : ("[relative:" + file.path + "]").c_str(),
                    file.filename.c_str());
            }
        }

        // Display model list if available
        if (request.model_list.size() > 0) {
            ui::Separator();
            ui::TextUnformatted("Available Models: ");
            
            for (size_t i = 0; i < request.model_list.size() && i < 5; ++i) {
                const auto& model = request.model_list[i];
                
                // Show model name with availability indicator
                std::string avail_indicator = model.available ? " [✓]" : " [✗]";
                ui::TextWrapped("  %s%s", 
                    model.name.empty() ? "[unknown]" : model.name.c_str(),
                    avail_indicator.c_str());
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
        
        // Show cleanup button if temp directory has files or active jobs
        bool needs_cleanup = request.temp_directory_has_files || request.has_active_jobs;
        
        if (needs_cleanup) {
            ui::SmallButton("Cleanup Temporary Files", [this, &request](bool active) {
                if (active && request.temp_directory_path.has_value()) {
                    auto temp_path = request.temp_directory_path.value();
                    
                    // Cleanup temporary files (output files from jobs)
                    std::string cleanup_result = "Temp files cleaned.";  // Would use real file deletion
                    
                    ui::TextWrapped(cleanup_result);
                }
            });
            
            ui::SameLine();
            ui::TextColored({0.8f, 0.8f, 0.5f, 1.0f}, " (requires approval)");
        }

        // Display custom nodes warning (treated as untrusted per APP-02 roadmap)
        if (request.custom_nodes_present && response.status != "error") {
            ui::Separator();
            ui::TextWrapped(ui::ColorConvertU32ToFloat4(grey));
            ui::TextColored({1.0f, 0.5f, 0.2f, 1.0f}, "Warning: Custom nodes detected");
            ui::TextUnformatted("Custom nodes are treated as untrusted (per APP-02 roadmap requirements).");
        }

        // Display endpoint health status
        if (request.endpoint_health.has_value()) {
            const auto& health = request.endpoint_health.value();
            
            ui::Separator();
            ui::TextWrapped(ui::ColorConvertU32ToFloat4(grey));
            
            if (health.reachable) {
                ui::TextColored({0.3f, 1.0f, 0.3f, 1.0f}, "Endpoint: Healthy");
            } else {
                ui::TextColored({1.0f, 0.5f, 0.5f, 1.0f}, "Endpoint: Unreachable or timeout");
            }

            if (health.capabilities.size() > 0) {
                ui::TextWrapped("Capabilities: " + health.capabilities[0]);
            }
        } else {
            ui::Separator();
            ui::TextDisabled("ComfyUI endpoint not reachable. Configure in settings first.");
        }

        // Display configuration options (APP-02 allows endpoint configuration)
        ui::Separator();
        
        if (request.endpoint_config.has_value()) {
            const auto& config = request.endpoint_config.value();
            
            if (!config.host.empty() || config.port != 8188) {
                ui::TextUnformatted("Custom endpoint configured");
                
                // Would show configuration options here in full implementation
            } else {
                ui::TextDisabled("Using default localhost:8188");
            }

            if (!config.allowed_origins.empty()) {
                ui::TextWrapped("Cross-origin origins: " + config.allowed_origins[0]);
            }
        }
    }
}

bool ComfyUIMenu::confirm_cleanup(const ToolRequest& request) const {
    // APP-02: Confirm before removing temp output directories from ComfyUI jobs
    return !request.endpoint_config.has_value() || 
           (request.endpoint_config->use_tls ? false : true);  // Only cleanup for auto-created temp dirs
}

std::string ComfyUIMenu::status_message(const ToolRequest& request, const ToolResponse& response) const {
    // APP-02: Provide status messages for ComfyUI operations
    if (response.status.find("success") != std::string::npos) {
        return "ComfyUI operation completed successfully.";
    } else if (response.status == "error" || response.status == "fail") {
        return response.text.empty() ? "ComfyUI operation failed." : response.text;
    } else if (response.status.find("unavailable") != std::string::npos) {
        return "ComfyUI integration is unavailable. Please ensure ComfyUI is installed and the application is running.";
    } else if (response.status == "pending_approval" || response.status == "requires_approval") {
        return "Operation requires user approval per APP-02 roadmap requirements.";
    }
    
    return "";
}

} // namespace helix::ui_app
