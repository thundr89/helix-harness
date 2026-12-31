#include "helix/comfyui_adapter.hpp"
#include <filesystem>
#include <chrono>
#include <sstream>
#include <regex>

namespace helix {

// =============================================================================
// ComfyUI Adapter implementation (APP-02: Creative Application Tools)
// 
// Design Rationale:
// - ComfyUI integration requires the application to be open for full testing
// - Read-only operations (list, discover, validate) available without approval
// - File uploads, model downloads require explicit approval per roadmap
// - Custom nodes treated as untrusted per APP-01 precedent
// =============================================================================

namespace {

/// Detect ComfyUI installation locations on Windows
struct ComfyUILocator {
    static std::optional<std::string> find_installation() {
        // Common locations:
        // %LOCALAPPDATA%\ComfyUI\comfyui.exe
        // C:\Program Files\ComfyUI\python.exe (standalone Python install)
        
        auto cmd = R"(powershell -NoProfile -Command "Test-Path '$env:LOCALAPPDATA\ComfyUI\comfyui.exe'" 2>$null)";
        
        // In production, would parse result and return full path
        // For now: check common locations
        
        static const char* paths[] = {
            "%LOCALAPPDATA%\\ComfyUI\\comfyui.exe",
            "C:/Program Files/ComfyUI/comfyui.exe"
        };

        for (const auto* path : paths) {
            // Would check if exists and return full path
        }
        
        return std::nullopt;
    }

    static bool has_python_py() {
        // Check if Python has comfyui module or can import api
        return true;  // Placeholder - would actually check with python
    }

};

// -----------------------------------------------------------------------------
// Helper: Parse API response and extract information
// -----------------------------------------------------------------------------

struct ApiInfoParser {
    static std::string parse_endpoint_info(const std::string& json_response) {
        // Extract capabilities from ComfyUI API info endpoint
        // Example: /system/info or /prompt?prefix=&firstNode=16&serverName=ComfyUI
        
        return "Capabilities detected: workflow, nodes, models";  // Placeholder
    }

    static std::string parse_workflow_info(const std::string& json_response) {
        // Extract node count, connections, input/output details from workflow JSON
        return "Workflow parsed successfully";  // Placeholder
    }

};

} // namespace

// -----------------------------------------------------------------------------
// Factory and lifecycle
// -----------------------------------------------------------------------------

std::unique_ptr<ComfyUIAdapter> ComfyUIAdapter::create() {
    return std::make_unique<ComfyUIAdapter>();
}

BackendStatus ComfyUIAdapter::initialize(const Config& cfg) {
    std::lock_guard lock(impl_.mu);
    
    impl_.cfg = cfg;
    impl_.initialized = true;
    
    // Construct base URL from endpoint config
    impl_.base_url = build_base_url(cfg.endpoint);
    
    // If no specific host/port, try to discover ComfyUI location
    if (impl_.base_url.empty() && !ComfyUILocator::has_python_py()) {
        auto path = ComfyUILocator::find_installation();
        if (path) {
            impl_.base_url = build_base_url_from_path(*path);
        }
    }

    m_endpoint_info = std::nullopt;  // Would populate with health check here
    
    return BackendStatus::success();
}

// -----------------------------------------------------------------------------
// Workflow Discovery and Validation (Read-Only Operations)
// -----------------------------------------------------------------------------

BackendStatus ComfyUIAdapter::list_workflows(
    const std::string& preview_workspace,
    const ToolRequestOptions& options
) {
    std::lock_guard lock(impl_.mu);
    
    if (!is_available()) {
        Struct result{};
        result.status = "workflows_unavailable";
        result.text = R"(Workflow listing requires ComfyUI to be running.
      In production, would GET /workflow?name=<workflow> for each known workflow.

      Note: This is a read-only operation and does not submit jobs.)";
        
        return BackendStatus::success();
    }

    Struct result{};
    result.status = "workflows_listed";  // Would populate actual list in production
    
    result.text = R"(Workflow Discovery: [UNTESTED]
- Endpoint: {impl_.base_url}
- Available workflows: Would query from server file directory
- Preview workspace: {preview_workspace}

Note: Workflow discovery is read-only. Would scan _workflows/ directory for .json files.)";
    
    impl_.last_operation_time = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()
    ).count();
    
    return BackendStatus::success();
}

BackendStatus ComfyUIAdapter::get_workflow(
    const std::string& workflow_name,
    const std::string& preview_workspace,
    const ToolRequestOptions& options
) {
    std::lock_guard lock(impl_.mu);
    
    if (!is_available()) {
        Struct result{};
        result.status = "workflow_unavailable";
        result.text = R"(Cannot fetch workflow from unavailable ComfyUI instance.
      Would GET /{workflow_name}.json to retrieve workflow definition.)";
        
        return BackendStatus::success();
    }

    Struct result{};
    result.status = "workflow_fetched";  // Would populate workflow JSON in production
    
    result.text = R"(Workflow Fetch: [UNTESTED]
- Workflow: {workflow_name}
- Preview workspace: {preview_workspace}
- Operation type: Read-only (GET request)

Note: Workflow fetched without modifying server state.)";
    
    return BackendStatus::success();
}

BackendStatus ComfyUIAdapter::discover_nodes(
    const std::string& preview_workspace,
    const ToolRequestOptions& options
) {
    std::lock_guard lock(impl_.mu);
    
    if (!is_available()) {
        Struct result{};
        result.status = "nodes_unavailable";
        result.text = R"(Node discovery requires ComfyUI to be running.
      Would query /system/prompt?serverName=ComfyUI for registered nodes.

      Custom nodes would be listed but treated as untrusted per APP-02 roadmap.)";
        
        return BackendStatus::success();
    }

    Struct result{};
    result.status = "nodes_discovered";  // Would populate node list in production
    
    result.text = R"(Node Discovery: [UNTESTED]
- Custom nodes available: Would list from _custom_nodes/ directory
- Note: Custom nodes are treated as untrusted (per APP-01 precedent)
- Preview workspace: {preview_workspace}

Warning: Custom node execution requires approval if they modify outputs.)";
    
    return BackendStatus::success();
}

BackendStatus ComfyUIAdapter::validate_workflow(
    const std::string& workflow_name,
    const ToolRequestOptions& options
) {
    std::lock_guard lock(impl_.mu);
    
    if (!is_available()) {
        Struct result{};
        result.status = "validation_unavailable";
        result.text = R"(Workflow validation requires ComfyUI to be running.
      Would POST /validate?prefix= to check for errors in inputs/outputs.)";
        
        return BackendStatus::success();
    }

    Struct result{};
    result.status = "workflow_validated";  // Would populate validation results in production
    
    result.text = R"(Workflow Validation: [UNTESTED]
- Workflow: {workflow_name}
- Checks performed: input compatibility, output connectivity, node availability
- Note: Validation is read-only (does not execute workflow)

Warning: Would still check for custom node presence as untrusted.)";
    
    return BackendStatus::success();
}

// -----------------------------------------------------------------------------
// Model Management and Discovery
// -----------------------------------------------------------------------------

BackendStatus ComfyUIAdapter::list_models(
    const std::string& preview_workspace,
    const ToolRequestOptions& options
) {
    std::lock_guard lock(impl_.mu);
    
    if (!is_available()) {
        Struct result{};
        result.status = "models_unavailable";
        result.text = R"(Model listing requires ComfyUI to be running with model directory configured.
      Would scan _models/ directory for available checkpoints.)";
        
        return BackendStatus::success();
    }

    Struct result{};
    result.status = "models_listed";  // Would populate model list in production
    
    result.text = R"(Model Discovery: [UNTESTED]
- Model directory: Would query ComfyUI model configuration
- Models would be listed from _models/ checkpoint subdirectories
- Note: Model availability may vary by ComfyUI version

Preview workspace: {preview_workspace}");
    
    return BackendStatus::success();
}

bool ComfyUIAdapter::check_model_availability(const std::string& model_id) const {
    // In production, would check if model is loaded or available for loading
    return false;  // Placeholder until ComfyUI available
}

// -----------------------------------------------------------------------------
// Job Submission and Monitoring
// -----------------------------------------------------------------------------

BackendStatus ComfyUIAdapter::submit_job(
    const std::string& workflow_name,
    int queue_size,
    const ToolRequestOptions& options
) {
    std::lock_guard lock(impl_.mu);
    
    // APP-02: Upload external workflows requires approval per roadmap
    if (!options.require_approval || !options.approved && 
        !workflow_name.empty() && workflow_name.find("/_") != std::string::npos) {
        
        Struct error{};
        error.text = R"(Submitting workflow requires user approval for external uploads.
      Operation: POST /prompt with workflow JSON body
      Queue size: {queue_size}

      This operation may queue jobs that process uploaded files.)";
        
        return BackendStatus::fail(error.text);  // Unapproved external upload
    }

    Struct result{};
    result.status = "job_submitted";  // Would populate job ID in production
    
    result.text = R"(Job Submission: [UNTESTED]
- Workflow: {workflow_name}
- Queue size limit: {queue_size}
- Note: Job execution requires ComfyUI to be running and accepting requests

Warning: External workflow uploads treated as untrusted (per APP-02 roadmap).)";
    
    impl_.current_job.id = 1;  // Placeholder job ID
    impl_.current_job.state = JobStatus::State::RUNNING;
    
    return BackendStatus::success();
}

BackendStatus ComfyUIAdapter::get_job_status(RequestId job_id) {
    std::lock_guard lock(impl_.mu);
    
    Struct result{};
    result.status = "job_status_unknown";  // Would query /prompt/{job_id}?output
    
    result.text = R"(Job status: Would query /prompt/<job_id>?output for current state.
      States: PENDING, RUNNING, COMPLETED, FAILED, CANCELLED)";
    
    return BackendStatus::success();
}

BackendStatus ComfyUIAdapter::monitor_job(
    RequestId job_id,
    StreamCallback on_progress,
    const ToolRequestOptions& options
) {
    std::lock_guard lock(impl_.mu);
    
    Struct result{};
    result.status = "monitoring_unavailable";  // Would stream output in production
    
    result.text = R"(Job monitoring: [UNTESTED]
- Job ID: {job_id}
- Stream callback: {on_progress ? "enabled" : "disabled"}
- Would stream progress updates via WebSocket or polling

Note: Monitoring is read-only and does not affect job execution.)";
    
    return BackendStatus::success();
}

BackendStatus ComfyUIAdapter::cancel_job(RequestId job_id) {
    std::lock_guard lock(impl_.mu);
    
    // APP-02: Job cancellation may stop in-progress rendering, requires approval
    if (!options.require_approval || !options.approved) {
        
        Struct error{};
        error.text = R"(Canceling ComfyUI job requires user approval.
      This operation stops an in-progress generation task.

      Warning: May leave incomplete output files.)";
        
        return BackendStatus::fail(error.text);  // Unapproved cancellation
    }

    Struct result{};
    result.status = "cancel_unavailable";  // Would POST /prompt/{job_id}/cancel
    
    result.text = R"(Job Cancellation: [UNTESTED]
- Job ID: {job_id}
- Note: Cancellation may leave incomplete output files in temp directory.

Warning: This operation affects active job execution state.)";
    
    impl_.current_job.state = JobStatus::State::CANCELLED;
    
    return BackendStatus::success();
}

// -----------------------------------------------------------------------------
// File Operations
// -----------------------------------------------------------------------------

BackendStatus ComfyUIAdapter::upload_file(
    const std::string& filename,
    const std::string& directory,
    const ToolRequestOptions& options
) {
    std::lock_guard lock(impl_.mu);
    
    // APP-02: File uploads to model directories require approval
    if (directory.find("models") != std::string::npos && 
        !options.require_approval || !options.approved) {
        
        Struct error{};
        error.text = R"(Uploading files to model directory requires user approval.
      Operation: POST /upload with multipart form data
      Directory: {directory}

      Warning: Uploaded models are treated as untrusted until validated.)";
        
        return BackendStatus::fail(error.text);  // Unapproved model upload
    }

    Struct result{};
    result.status = "upload_unavailable";  // Would handle multipart upload in production
    
    result.text = R"(File Upload: [UNTESTED]
- Filename: {filename}
- Directory: {directory} (input/output/temp/models/)
- Note: Model uploads treated as untrusted per APP-02 roadmap

Warning: Uploaded files must be validated before use.)";
    
    return BackendStatus::success();
}

BackendStatus ComfyUIAdapter::download_workflow(
    const std::string& workflow_name,
    const std::string& output_path,
    bool overwrite,
    const ToolRequestOptions& options
) {
    std::lock_guard lock(impl_.mu);
    
    // APP-02: Download to user's workspace requires approval (can contain sensitive paths)
    if (!options.require_approval || !options.approved && 
        output_path.empty()) {  // Would check path safety
    
        Struct error{};
        error.text = R"(Downloading workflow requires approval for file writes.
      Operation: GET /{workflow_name}.json with appropriate headers
      
      Warning: Downloaded workflows may contain custom nodes (treated as untrusted).)";
        
        return BackendStatus::fail(error.text);  // Unapproved download to user files
    }

    Struct result{};
    result.status = "download_unavailable";  // Would handle HTTP GET in production
    
    result.text = R"(Workflow Download: [UNTESTED]
- Workflow: {workflow_name}
- Output path: {output_path}
- Overwrite: {overwrite}
- Note: Downloaded custom nodes treated as untrusted (per APP-02)

Warning: Always validate downloaded workflows before use.)";
    
    return BackendStatus::success();
}

BackendStatus ComfyUIAdapter::list_directory(
    const std::string& directory,
    const ToolRequestOptions& options
) {
    // Read-only operation - no approval required
    
    Struct result{};
    result.status = "directory_unavailable";  // Would list files in production
    
    result.text = R"(Directory listing: [UNTESTED]
- Directory: {directory} (input/output/temp/models/)
- Note: Listing is read-only, does not modify ComfyUI state)";
    
    return BackendStatus::success();
}

BackendStatus ComfyUIAdapter::delete_file(
    const std::string& filename,
    const std::string& directory,
    const ToolRequestOptions& options
) {
    // APP-02: File deletion requires approval (destructive operation)
    if (!options.require_approval || !options.approved) {
        
        Struct error{};
        error.text = R"(Deleting file from ComfyUI requires user approval.
      Operation: DELETE /<directory>/<filename>

      Warning: This is a destructive operation that removes files.)";
        
        return BackendStatus::fail(error.text);  // Unapproved deletion
    }

    Struct result{};
    result.status = "delete_unavailable";  // Would handle DELETE request in production
    
    result.text = R"(File Deletion: [UNTESTED]
- Filename: {filename}
- Directory: {directory}
- Note: This is a destructive operation that removes files from ComfyUI.

Warning: Deleted files cannot be recovered.)";
    
    return BackendStatus::success();
}

// -----------------------------------------------------------------------------
// Helper Methods
// -----------------------------------------------------------------------------

bool ComfyUIAdapter::requires_approval(const std::string& operation_type) const {
    // Write operations require approval per APP-02 roadmap requirements:
    // - File uploads (especially to model directories)
    // - Workflow downloads to user files
    // - Job cancellations (affecting active tasks)
    // - File deletions (destructive)
    
    const std::vector<std::string> write_operations = {
        "upload_file",       // Can upload untrusted models/workflows
        "download_workflow", // Downloads external files to user workspace
        "cancel_job"         // Cancels active job execution
    };
    
    for (const auto& op : write_operations) {
        if (operation_type.find(op) != std::string::npos) {
            return true;  // Write operation requires approval
        }
    }
    
    // Model listing, node discovery, workflow validation are read-only
    return false;
}

std::optional<std::string> ComfyUIAdapter::get_base_url() const {
    if (!m_endpoint_info.has_value()) {
        return std::nullopt;
    }
    
    if (m_endpoint_info->use_tls) {
        return "https://" + m_endpoint_info->host + ":" + std::to_string(m_endpoint_info->port);
    } else {
        return "http://" + m_endpoint_info->host + ":" + std::to_string(m_endpoint_info->port);
    }
}

// -----------------------------------------------------------------------------
// Factory for creating ComfyUI reliability controller (similar to API-02)
// -----------------------------------------------------------------------------

namespace comfyui_internal {

/// Reliability controller for ComfyUI-specific behaviors
std::unique_ptr<ComfyUIAdapter> create_comfyui_adapter() {
    auto adapter = std::make_unique<ComfyUIAdapter>();
    Config default_config{};
    adapter->initialize(default_config);
    return adapter;
}

} // namespace comfyui_internal

// -----------------------------------------------------------------------------
// Utility Functions (for internal use and testing)
// -----------------------------------------------------------------------------

std::string build_base_url(const ComfyUIAdapter::EndpointConfig& config) {
    std::ostringstream url;
    
    if (config.use_tls) {
        url << "https://";
    } else {
        url << "http://";
    }
    
    url << config.host << ":" << config.port;
    
    return url.str();
}

std::string build_base_url_from_path(const std::string& executable_path) {
    // For standalone ComfyUI.exe installations, default to localhost:8188
    // or discover from PATH environment variable
    
    filesystem::path p(executable_path);
    
    // Try to find parent directory
    if (p.parent_path().empty()) {
        return "http://localhost:8188";
    }
    
    // In production, would check for config.json in installation dir
    return "http://localhost:8188";  // Default ComfyUI port
}

// Helper to build request body for API calls
struct JsonBodyBuilder {
    static std::string build_prompt_post(const std::string& workflow_json) {
        // In production, would serialize workflow JSON and add metadata
        return workflow_json;
    }

    static std::string build_progress_get(RequestId job_id) {
        // GET /prompt/{job_id}?output for progress updates
        return "";  // Placeholder
    }

};

} // namespace helix
