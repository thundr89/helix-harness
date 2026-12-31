#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>
#include <memory>
#include "helix/tool_interface.hpp"

namespace helix {

/// ComfyUI adapter for creative application tools (APP-02)
/// Provides workflow management, node discovery, job monitoring, and file handling
class ComfyUIAdapter : public local::ToolInterface {
public:
    struct EndpointConfig {
        std::string host = "localhost";      // Host for API endpoint
        int port = 8188;                      // Default ComfyUI API port
        bool use_tls = false;                 // TLS/HTTPS support
        std::string tls_cert_path = "";       // Certificate path for TLS verification
        std::vector<std::string> allowed_origins; // Allowed cross-origin origins
    };

    /// Factory: create ComfyUIAdapter instance (lazy initialization)
    static std::unique_ptr<ComfyUIAdapter> create();

    struct Config {
        EndpointConfig endpoint;              // API endpoint configuration
        bool require_approval = true;         // Require approval for dangerous operations
        int timeout_ms = 30000;               // Default request timeout (can be overridden per request)
        int max_retries = 3;                  // Max retries for transient failures
        std::vector<std::string> allowed_nodes;    // Whitelist of allowed custom nodes (empty = all)
        bool validate_custom_nodes = true;    // Treat custom nodes as untrusted per roadmap
    };

    /// Initialize with configuration, detect ComfyUI availability
    BackendStatus initialize(const Config& cfg);

    /// Check if ComfyUI is available and reachable
    bool is_available() const { return m_endpoint_info.has_value(); }

    /// Get endpoint information (URL, status code, capabilities)
    std::optional<EndpointInfo> get_info() const { return m_endpoint_info; }

    // =====================================================================
    // Workflow Discovery and Validation (Read-Only)
    // =====================================================================

    /// List all available workflows on the server
    BackendStatus list_workflows(const std::string& preview_workspace = "",
                                const ToolRequestOptions& options = {}) override;

    /// Get workflow JSON by name or ID
    BackendStatus get_workflow(
        const std::string& workflow_name,     // Workflow identifier (name or UUID)
        const std::string& preview_workspace = "",
        const ToolRequestOptions& options = {}
    ) override;

    /// Discover available nodes in the server
    BackendStatus discover_nodes(const std::string& preview_workspace = "",
                                 const ToolRequestOptions& options = {}) override;

    /// Validate workflow for errors (check inputs, outputs, connections)
    BackendStatus validate_workflow(
        const std::string& workflow_name,
        const ToolRequestOptions& options = {}
    ) override;

    // =====================================================================
    // Model Management and Discovery
    // =====================================================================

    /// List available models from ComfyUI model directory
    BackendStatus list_models(const std::string& preview_workspace = "",
                              const ToolRequestOptions& options = {}) override;

    /// Check if a specific model is available
    bool check_model_availability(const std::string& model_id) const;

    // =====================================================================
    // Job Submission and Monitoring
    // =====================================================================

    /// Submit a workflow for execution
    BackendStatus submit_job(
        const std::string& workflow_name,      // Name or path to workflow JSON
        int queue_size = 1,                    // Max jobs to queue before blocking
        const ToolRequestOptions& options = {} // Requires approval for external uploads
    ) override;

    /// Get job status by ID (RUNNING, COMPLETED, FAILED)
    BackendStatus get_job_status(RequestId job_id) override;

    /// Monitor job execution progress
    BackendStatus monitor_job(
        RequestId job_id,
        StreamCallback on_progress,            // Callback for progress updates
        const ToolRequestOptions& options = {}
    ) override;

    /// Cancel an in-progress job
    BackendStatus cancel_job(RequestId job_id) override;

    // =====================================================================
    // File Operations
    // =====================================================================

    /// Upload a file to ComfyUI (images, workflows, models)
    BackendStatus upload_file(
        const std::string& filename,           // Original filename
        const std::string& directory = "input",  // API directory (input/output/temp/...)
        const ToolRequestOptions& options = {} // Requires approval for model uploads
    ) override;

    /// Download workflow as JSON file
    BackendStatus download_workflow(
        const std::string& workflow_name,
        const std::string& output_path,
        bool overwrite = false,
        const ToolRequestOptions& options = {}
    ) override;

    /// List files in ComfyUI directory (input, output, temp, etc.)
    BackendStatus list_directory(
        const std::string& directory,          // API directory path
        const ToolRequestOptions& options = {}
    ) override;

    /// Delete a file from ComfyUI (cleanup)
    BackendStatus delete_file(
        const std::string& filename,
        const std::string& directory = "input",
        const ToolRequestOptions& options = {} // Requires approval
    ) override;

    // =====================================================================
    // Helper Methods
    // =====================================================================

    /// Check if operation requires user approval
    bool requires_approval(const std::string& operation_type) const;

    /// Get API endpoint URL (base URL for all requests)
    std::optional<std::string> get_base_url() const;

private:
    struct EndpointInfo {
        std::string host;
        int port;
        bool use_tls;
        std::string url;                    // Full base URL (http://host:port or https://...)
        bool is_reachable = false;          // Health check status
        std::vector<std::string> capabilities;  // Discovered capabilities
    };

    struct JobStatus {
        RequestId id = 0;
        enum class State {
            PENDING,
            RUNNING,
            COMPLETED,
            FAILED,
            CANCELLED
        } state = State::PENDING;
        std::string result_text;
        double progress = 0.0;              // 0.0 to 1.0
    };

    struct Impl {
        Config cfg;
        bool initialized = false;
        
        // Runtime state
        JobStatus current_job;              // Current active job (if any)
        std::string temp_directory_base;    // Base path for temporary files
        int64_t last_operation_time = 0;     // Last tool call timestamp

        mutable std::mutex mu;              // Protects shared state
    } impl_;

    std::optional<EndpointInfo> m_endpoint_info;  // Cached endpoint information
};

} // namespace helix
