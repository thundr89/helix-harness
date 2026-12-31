#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>
#include <memory>
#include "helix/tool_interface.hpp"

namespace helix {

/// Blender adapter for creative application tools (APP-01)
/// Provides scene inspection, preview rendering, and controlled script execution
class BlenderAdapter : public local::ToolInterface {
public:
    struct BlenderInfo {
        std::string version;           // e.g., "4.0.2.3659"
        std::string install_path;      // Full path to Blender executable or Python module
        bool is_standalone = false;    // True for standalone .exe, false for bpy module
        bool has_render_engine = false;  // Cycles/Eevee/Workbench availability
        std::string render_engine;     // "Cycles", "Eevee", "Workbench", or ""
    };

    /// Factory: create BlenderAdapter instance (lazy initialization)
    static std::unique_ptr<BlenderAdapter> create();

    struct Config {
        std::string blender_path = "";  // Path to Blender executable or bpy module
        bool require_approval = true;   // Require approval for write operations (default)
        bool auto_cleanup = true;       // Auto-delete temp render projects after completion
        int max_preview_size_kb = 25000; // Max preview file size in KB (limit large renders)
    };

    /// Initialize with configuration, detect Blender availability
    BackendStatus initialize(const Config& cfg);

    /// Check if Blender is available and operational
    bool is_available() const { return m_info.has_value(); }

    /// Get Blender version information
    std::optional<BlenderInfo> get_info() const { return m_info; }

    // =====================================================================
    // Scene Inspection (Read-Only) - No approval required
    // =====================================================================

    /// Inspect current scene without modifications
    /// Returns scene metadata, object count, dimensions, material count
    BackendStatus inspect_scene(const std::string& preview_workspace = "",
                                const ToolRequestOptions& options = {}) override;

    /// List all objects in current scene with hierarchy info
    /// Returns vector of {name, type, parent, visibility} entries
    BackendStatus list_objects(const std::string& preview_workspace = "",
                               const ToolRequestOptions& options = {}) override;

    /// Get scene dimensions (world bounding box)
    std::optional<Struct> get_scene_dimensions() const;

    /// Get render engine information
    std::optional<std::string> get_render_engine() const;

    // =====================================================================
    // Preview Render (Read-Only) - Requires approval if output file specified
    // =====================================================================

    /// Generate preview render from disposable project copy
    /// Creates temp directory, renders to preview files, returns workspace-relative paths
    BackendStatus generate_preview(
        const std::string& target_workspace,  // Where to write preview files
        int camera_view = -1,                 // -1 = active camera, or specific camera index
        float resolution_scale = 1.0f,         // 0.5 for half-res preview, 1.0 for full
        const std::string& output_format = "jpg", // "jpg" or "png"
        const ToolRequestOptions& options = {}
    ) override;

    /// Get preview file paths (workspace-relative)
    BackendStatus get_preview_files(const std::string& workspace) override;

    /// Check if preview render is in progress
    bool is_rendering() const { return m_render_task.active; }

    // =====================================================================
    // Script Execution - Requires explicit approval via ToolRequestOptions
    // =====================================================================

    /// Execute Blender Python script from string (non-destructive by default)
    /// Returns tool output and any errors, preserves original scene state
    BackendStatus execute_script(
        const std::string& script,           // Python script to execute
        bool is_readonly = false,             // If true, don't allow destructive operations
        const ToolRequestOptions& options = {} // Approval check required for writes
    ) override;

    /// Load external Blender file (.blend) into current scene
    /// Returns list of loaded objects or error message
    BackendStatus load_blend(
        const std::string& blend_path,        // Path to .blend file
        bool merge_with_current = true,       // Merge with active scene (true) or replace
        const ToolRequestOptions& options = {} // Requires approval for destructive operations
    ) override;

    /// Save Blender project (preserves original location if possible)
    BackendStatus save_blend(
        const std::string& blend_path,        // Where to save .blend file
        bool overwrite_existing = false,      // Whether to overwrite existing file
        const ToolRequestOptions& options = {} // Requires approval
    ) override;

    /// Export scene to alternative format (FBX, OBJ, GLTF)
    BackendStatus export_scene(
        const std::string& output_path,       // Output file path
        const std::vector<std::string>& export_settings = {},
        const ToolRequestOptions& options = {} // Requires approval for file writes
    ) override;

    // =====================================================================
    // Helper Methods
    // =====================================================================

    /// Check if operation requires user approval (writes, exports, saves)
    bool requires_approval(const std::string& operation_type) const;

    /// Create temporary project directory for rendering
    std::optional<std::string> create_temp_project_dir() const;

    /// Cleanup temporary files from previous operations
    BackendStatus cleanup_temp_files() const;

private:
    /// Parse Blender version string (e.g., "4.0.2.3659" -> 4, 0, 2)
    static std::tuple<int, int, int> parse_version(const std::string& version);

    /// Extract executable path from bpy info or config
    static std::optional<std::string> detect_blender_path();

    struct Impl {
        Config cfg;
        bool initialized = false;
        bool render_task_active = false;  // For tracking in-flight renders
        
        // Runtime state
        int64_t last_operation_time = 0;   // Last tool call timestamp
        std::string temp_project_base;     // Base path for temp directories

        mutable std::mutex mu;             // Protects shared state
    } impl_;

    std::optional<BlenderInfo> m_info;    // Cached Blender information
};

} // namespace helix
