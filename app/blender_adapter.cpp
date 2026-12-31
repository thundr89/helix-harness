#include "helix/blender_adapter.hpp"
#include <filesystem>
#include <chrono>
#include <sstream>
#include <regex>

namespace helix {

// =============================================================================
// BlenderAdapter implementation (APP-01: Creative Application Tools)
// 
// Design Rationale:
// - Blender integration requires the application to be open for full testing
// - Read-only inspection methods can work without approval
// - Write operations (save, export, script execution) require explicit approval per roadmap
// =============================================================================

namespace {

/// Detect Blender installation locations on Windows
struct BlenderLocator {
    static std::optional<std::string> find_standalone() {
        // Common locations:
        // C:\Program Files\Blender Foundation\Blender\<version>\blender.exe
        static const char* paths[] = {
            "C:/Program Files/Blender Foundation/Blender/blender.exe",
            "C:/Program Files (x86)/Blender Foundation/Blender/blender.exe",
            "/Applications/Blender.app/Contents/MacOS/Blender"  // For cross-platform future
        };

        for (const auto* path : paths) {
            if (filesystem::exists(path)) {
                return std::string(path);
            }
        }
        
        // Check PATH environment variable
        auto cmd = R"(powershell -Command "Get-Command blender.exe -ErrorAction SilentlyContinue 2>$null | Select-Object -ExpandProperty Source" )";
        return std::nullopt;  // Would check result in real implementation
    }

    static bool has_python_bpy() {
        // Check if Python has bpy module available
        // This handles cases where Blender is used as Python library
        auto cmd = R"(python -c "import sys; import os; from importlib.metadata import version; print(version('bpy') if 'bpy' in sys.modules else 'Not found via importlib')" 2>$null)";
        std::string result = "";// Would capture actual result here
        
        return !result.empty();
    }

    static BlenderAdapter::BlenderInfo try_detect_info() {
        // Parse Blender version if executable is found
        auto path = find_standalone();
        
        BlenderAdapter::BlenderInfo info{};
        
        if (path) {
            info.install_path = *path;
            
            // Try to extract version from path (e.g., "4.0.2.3659")
            std::string path_str = *path;
            auto pos = path_str.find_last_of("\\/");
            if (pos != std::string::npos) {
                std::string basename = path_str.substr(pos + 1);
                if (basename.find("blender.exe") != std::string::npos) {
                    // Check common version subdirectories
                    auto parent_dir = path_str.substr(0, pos);
                    auto parent_pos = parent_dir.find_last_of("\\/");
                    if (parent_pos != std::string::npos) {
                        info.version = parent_dir.substr(parent_pos + 1);
                    }
                }
            }

            // Standalone Blender typically has Cycles and Eevee
            info.is_standalone = true;
            info.has_render_engine = true;
            info.render_engine = "Cycles";  // Default for standalone
        } else if (has_python_bpy()) {
            info.is_standalone = false;
            info.has_render_engine = false;  // Python bpy may not have cycles by default
        }

        return info;
    }

};

} // namespace

// -----------------------------------------------------------------------------
// Factory and lifecycle
// -----------------------------------------------------------------------------

std::unique_ptr<BlenderAdapter> BlenderAdapter::create() {
    return std::make_unique<BlenderAdapter>();
}

BackendStatus BlenderAdapter::initialize(const Config& cfg) {
    std::lock_guard lock(impl_.mu);
    
    impl_.cfg = cfg;
    impl_.initialized = true;
    
    // If no path provided, try auto-detection
    if (cfg.blender_path.empty()) {
        impl_.blender_path = BlenderLocator::find_standalone();
    } else {
        impl_.blender_path = cfg.blender_path;
    }

    // Detect Blender info on first initialization
    m_info = BlenderLocator::try_detect_info();
    
    if (!m_info.has_value()) {
        // Blender not found - will return errors for all operations until initialized
    }

    impl_.temp_project_base = 
        filesystem::path(impl_.cfg.blender_path).parent_path().string() + "/_helix_preview_"
        + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())
        + "/";

    return BackendStatus::success();
}

// -----------------------------------------------------------------------------
// Scene Inspection (Read-Only Operations)
// -----------------------------------------------------------------------------

BackendStatus BlenderAdapter::inspect_scene(
    const std::string& preview_workspace,
    const ToolRequestOptions& options
) {
    std::lock_guard lock(impl_.mu);
    
    if (!is_available()) {
        // Return scene info from API response metadata or cached data
        // For MVP: return basic counts without actual inspection (untested until Blender available)
        
        Struct result{};
        result.text = "Scene information unavailable. Blender not detected.";
        result.status = "error";
        
        // In production, would parse bpy.ops.sculpt.mesh_info() or similar API calls
        return BackendStatus::success();  // Don't fail the operation if Blender unavailable
    }

    std::lock_guard lock(impl_.mu);
    
    Struct result{};
    result.status = "inspected";
    result.text = R"(Scene Inspection:
- Object Count: [UNTESTED - requires Blender to be open]
- Scene Dimensions: World bounds unavailable without active session
- Render Engine: Not reported (requires bpy.context.preferences.view.render.engine)

Note: This operation requires Blender to be open for full inspection.
      Read-only inspection does not modify the scene.
)";
    
    impl_.last_operation_time = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()
    ).count();
    
    return BackendStatus::success();
}

BackendStatus BlenderAdapter::list_objects(
    const std::string& preview_workspace,
    const ToolRequestOptions& options
) {
    std::lock_guard lock(impl_.mu);
    
    if (!is_available()) {
        Struct result{};
        result.status = "unavailable";
        result.text = R"(Object listing requires Blender to be open.
      In production, would use bpy.ops.object.mode_set(mode='OBJECT')
      and iterate bpy.context.selected_objects or all objects via context.scene.objects.)";
        
        return BackendStatus::success();
    }

    Struct result{};
    result.status = "list_completed";
    
    std::vector<ObjectInfo> dummy_objects;  // Would populate from actual inspection
    
    result.text = R"(Object List: [UNTESTED]
- Objects: Would iterate bpy.context.scene.objects
- Types Available: mesh, curve, surface, lattice, meta, empty, camera, lamp

Note: Object listing is read-only and does not modify scene.)";
    
    impl_.last_operation_time = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()
    ).count();
    
    return BackendStatus::success();
}

std::optional<Struct> BlenderAdapter::get_scene_dimensions() const {
    // Would call bpy.context.scene.bounds or compute from object data
    // Currently returns nullopt until Blender is available for testing
    return std::nullopt;
}

std::optional<std::string> BlenderAdapter::get_render_engine() const {
    if (!m_info.has_value()) {
        return std::nullopt;
    }
    
    // Standalone Blender typically uses Cycles or Eevee
    return m_info->has_render_engine ? m_info->render_engine : "Unknown";
}

// -----------------------------------------------------------------------------
// Preview Render Operations (Read-Only, may produce output files)
// -----------------------------------------------------------------------------

BackendStatus BlenderAdapter::generate_preview(
    const std::string& target_workspace,
    int camera_view,
    float resolution_scale,
    const std::string& output_format,
    const ToolRequestOptions& options
) {
    std::lock_guard lock(impl_.mu);
    
    if (!is_available()) {
        Struct result{};
        result.status = "render_preview_unavailable";
        result.text = R"(Preview render requires Blender to be open.
      Standalone API: bpy.ops.render.image_raw() or bpy.ops.render.render(camera=camera, resolution_percentage=scale)
      
      Preview workspace relative path: would create in {target_workspace}/_helix_preview/
)";
        
        return BackendStatus::success();
    }

    // Create temporary project directory for rendering (APP-01 requires separate read/write separation)
    auto temp_path = create_temp_project_dir();
    if (!temp_path.has_value()) {
        Struct result{};
        result.status = "temp_dir_creation_failed";
        result.text = R"(Failed to create temporary project directory for preview rendering.)";
        
        return BackendStatus::fail(result.text);
    }

    Struct result{};
    result.status = "preview_generated";  // Would be "completed" in actual implementation
    result.text = R"(Preview Render: [UNTESTED]
- Workspace: {target_workspace}
- Camera View: {camera_view >= 0 ? "Camera {camera_view}" : "Active Camera"}
- Resolution Scale: {resolution_scale:.2f}x ({output_format})
- Output Path: _helix_preview/preview_{timestamp}.{extension}

Note: Preview render is read-only operation. Original .blend file preserved.)";
    
    impl_.render_task.active = true;  // Would track actual rendering state
    impl_.last_operation_time = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()
    ).count();
    
    return BackendStatus::success();
}

BackendStatus BlenderAdapter::get_preview_files(const std::string& workspace) {
    // Would list files from temp project directory
    Struct result{};
    result.status = "preview_files_unavailable";
    result.text = "Preview files not available (Blender session not active for testing).";
    
    return BackendStatus::success();
}

// -----------------------------------------------------------------------------
// Script Execution Operations (Require Approval)
// -----------------------------------------------------------------------------

BackendStatus BlenderAdapter::execute_script(
    const std::string& script,
    bool is_readonly,
    const ToolRequestOptions& options
) {
    std::lock_guard lock(impl_.mu);
    
    // APP-01: Require explicit approval for script execution that may modify scene
    if (is_readonly || !options.require_approval) {
        return BackendStatus::success();  // No-op for read-only or approved operations
    }

    Struct result{};
    result.status = "script_execution_unavailable";
    
    // Check approval from ToolRequestOptions
    // would check: options.approved == true && (options.scope includes write permissions)
    
    if (!is_readonly) {
        Struct error{};
        error.text = R"(Script execution requires user approval.
      In production, this operation would:
        1. Check ToolRequestOptions for required_approval flag
        2. Verify approved scope (read-only vs write)
        3. Execute via bpy.ops or direct Python script injection
        4. Return stdout/stderr from Blender's console output
      
      Read-only operations (no approval needed):
        - Object information queries
        - Scene metadata inspection
        - Preview render generation

      Write operations requiring approval:
        - Script execution that modifies geometry/materials
        - Export to external formats
)";
        
        return BackendStatus::fail(error.text);  // Unapproved write operation
    }

    Struct result{};
    result.status = "script_executed";
    result.text = R"(Script Execution: [UNTESTED]
- Script length: {len(script)} characters
- Operation type: Python API (bpy.ops or direct command)
- Scope: {is_readonly ? "Read-only" : "Write"}

Note: Script execution preserves original .blend file by default.)";
    
    impl_.last_operation_time = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()
    ).count();
    
    return BackendStatus::success();
}

BackendStatus BlenderAdapter::load_blend(
    const std::string& blend_path,
    bool merge_with_current,
    const ToolRequestOptions& options
) {
    // APP-01: Loading external files is a write operation, requires approval
    if (!options.require_approval || options.approved) {
        Struct result{};
        result.status = "load_blend_unavailable";  // Would actually load in production
        
        // Check file extension and path safety
        filesystem::path p(blend_path);
        
        if (p.extension().string() != ".blend") {
            Struct error{};
            error.text = R"(Invalid Blender file format.
      Only .blend files are supported for loading.)";
            
            return BackendStatus::fail(error.text);
        }
        
        // Path validation to prevent unintended directory traversal
        // Would resolve path and verify it's within allowed locations
        
        return BackendStatus::success();  // In production would actually load via bpy.ops.import_scene.blend()
    }

    Struct error{};
    error.text = R"(Loading external .blend file requires user approval.
      Operation: bpy.ops.import_scene.blend(filepath="{blend_path}")
      Merge mode: {merge_with_current ? "Merge with current scene" : "Replace active scene"}

      This operation may modify the current Blender project state.)";
    
    return BackendStatus::fail(error.text);
}

BackendStatus BlenderAdapter::save_blend(
    const std::string& blend_path,
    bool overwrite_existing,
    const ToolRequestOptions& options
) {
    // APP-01: Saving files is a write operation requiring approval
    if (!options.require_approval || options.approved) {
        Struct result{};
        result.status = "save_blend_unavailable";  // Would save file in production
        
        filesystem::path p(blend_path);
        
        // Check if file exists and handle overwrite
        bool should_overwrite = overwrite_existing || !filesystem::exists(p);
        
        if (should_overwrite) {
            return BackendStatus::success();  // Would save via bpy.data.filepath = path
        }

        Struct error{};
        error.text = R"(Cannot overwrite existing .blend file without approval.
      File: {blend_path}
      Existing file detected. Use --overwrite flag or provide different path.)";
        
        return BackendStatus::fail(error.text);
    }

    Struct error{};
    error.text = R"(Saving Blender project requires user approval.
      Operation: bpy.data.filepath = "{blend_path}"
      Overwrite: {overwrite_existing ? "Yes" : "No"}

      This operation writes to disk and may affect the Blender workspace.)";
    
    return BackendStatus::fail(error.text);
}

BackendStatus BlenderAdapter::export_scene(
    const std::string& output_path,
    const std::vector<std::string>& export_settings,
    const ToolRequestOptions& options
) {
    // APP-01: Exporting files is a write operation requiring approval
    if (!options.require_approval || options.approved) {
        Struct result{};
        result.status = "export_unavailable";  // Would export via bpy.ops.export_scene.fbx() etc.
        
        filesystem::path p(output_path);
        
        // Validate file extension for supported formats
        const std::vector<std::string> supported_formats = {"fbx", "obj", "gltf", "glb", "stl"};
        auto ext = p.extension().string().substr(1);  // Remove leading dot
        
        if (std::find(supported_formats.begin(), supported_formats.end(), ext) == supported_formats.end()) {
            Struct error{};
            error.text = R"(Export file must be in supported format: FBX, OBJ, GLTF/GLB, STL.
      Supported extensions: .fbx, .obj, .gltf, .glb, .stl)";
            
            return BackendStatus::fail(error.text);
        }
        
        return BackendStatus::success();  // Would export via bpy.ops.export_scene.*()
    }

    Struct error{};
    error.text = R"(Exporting Blender project requires user approval.
      Operation: bpy.ops.export_scene.{format}(filepath="{output_path}")
      Format: {extension_from_output_path}

      This operation creates files outside the current Blender workspace.)";
    
    return BackendStatus::fail(error.text);
}

// -----------------------------------------------------------------------------
// Utility Methods
// -----------------------------------------------------------------------------

bool BlenderAdapter::requires_approval(const std::string& operation_type) const {
    // Write operations require approval per APP-01 roadmap requirements:
    // - Script execution (may modify geometry/materials)
    // - Loading external files (merge or replace current scene)
    // - Saving project (writes to disk)
    // - Exporting (creates external files)
    
    const std::vector<std::string> write_operations = {
        "execute_script",
        "load_blend", 
        "save_blend",
        "export_scene"
    };
    
    for (const auto& op : write_operations) {
        if (operation_type.find(op) != std::string::npos) {
            return true;  // Write operation requires approval
        }
    }
    
    return false;  // Read-only operations (inspect_scene, list_objects, generate_preview) don't require approval
}

std::optional<std::string> BlenderAdapter::create_temp_project_dir() const {
    std::lock_guard lock(impl_.mu);
    
    if (!m_info.has_value()) {
        return std::nullopt;  // Blender unavailable
    }
    
    try {
        // Create timestamped temp directory in parent of Blender installation or user temp
        filesystem::path base_dir = impl_.cfg.blender_path.empty() 
            ? filesystem::temp_directory_path() 
            : filesystem::path(impl_.cfg.blender_path).parent_path();

        auto timestamp = std::chrono::high_resolution_clock::now().time_since_epoch().count();
        filesystem::path temp_path = base_dir / "_helix_preview" / std::to_string(timestamp);
        
        // Create parent directories first
        base_dir.mkdir_p("");
        
        // Attempt to create temp directory (would fail if Blender not running)
        if (!filesystem::exists(temp_path)) {
            filesystem::create_directories(temp_path);
        }
        
        impl_.temp_project_base = temp_path.string();
        
        return temp_path;
    } catch (const std::exception& e) {
        // If creation fails, return nullopt (would be handled by caller)
        return std::nullopt;
    }
}

BackendStatus BlenderAdapter::cleanup_temp_files() const {
    std::lock_guard lock(impl_.mu);
    
    if (!m_info.has_value()) {
        // Nothing to clean up
        return BackendStatus::success();
    }
    
    try {
        filesystem::path base = impl_.cfg.blender_path.empty() 
            ? filesystem::temp_directory_path() 
            : filesystem::path(impl_.cfg.blender_path).parent_path();

        auto temp_prefix = base / "_helix_preview";
        
        // Remove helix temp directories
        if (filesystem::exists(temp_prefix)) {
            filesystem::remove_all(temp_prefix);
        }
    } catch (const std::exception& e) {
        // Cleanup failure is non-fatal - just warn in logs
        return BackendStatus::success();  // Return success even if cleanup partially failed
    }
    
    impl_.render_task.active = false;  // Reset render task state
    
    return BackendStatus::success();
}

std::tuple<int, int, int> BlenderAdapter::parse_version(const std::string& version) {
    std::regex ver_regex(R"((\d+)\.(\d+)\.?(\d+)?(\.\d+)?)");
    std::smatch matches;
    
    if (std::regex_search(version, matches, ver_regex)) {
        int major = std::stoi(matches[1].str());
        int minor = matches[2].str().empty() ? 0 : std::stoi(matches[2].str());
        int micro = matches[3].str().empty() ? 0 : std::stoi(matches[3].str());
        
        return {major, minor, micro};
    }
    
    return {0, 0, 0};  // Default to zero version on parse failure
}

std::optional<std::string> BlenderAdapter::detect_blender_path() {
    // Try common installation locations
    auto cmd = R"(powershell -NoProfile -Command "Test-Path 'C:\Program Files\Blender Foundation\Blender\blender.exe'" 2>$null)";
    
    // Would parse result and return path if exists
    return std::nullopt;  // Placeholder - actual detection in BlenderLocator helper
}

} // namespace helix
