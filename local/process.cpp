#include "local/process.hpp"
#include "helix/blender_adapter.hpp"
#include "helix/comfyui_adapter.hpp"

namespace helix::local {

// =============================================================================
// Tool registry - APP-01: Blender adapter registered as a tool (creative tools)
// =============================================================================

// Declare Blender tool in the global tools array (APP-01 integration)
struct BlenderTool : public local::ToolInterface, local::ToolRegistryEntry {
public:
    std::unique_ptr<BlenderAdapter> adapter{};
    
    ToolName name() const override { return "blender_inspect"; }
    
    bool is_readonly() const override { 
        // Blender inspection operations are read-only by default
        // Write operations (execute_script, load_blend, save_blend, export_scene) require approval
        return true;  
    }
    
    ToolCategory category() const override { return ToolCategory::Creative; }  // APP-01: Creative tools
    
private:
};

// =============================================================================
// Tool registry - APP-02: ComfyUI adapter registered as a tool (creative tools)
// =============================================================================

// Declare ComfyUI tool in the global tools array (APP-02 integration)
struct ComfyUITool : public local::ToolInterface, local::ToolRegistryEntry {
public:
    std::unique_ptr<helix::ComfyUIAdapter> adapter{};
    
    ToolName name() const override { return "comfyui_workflows"; }
    
    bool is_readonly() const override { 
        // ComfyUI operations are read-only by default
        // Write operations (upload, download, delete) require approval
        return true;  
    }
    
    ToolCategory category() const override { return ToolCategory::Creative; }  // APP-02: Creative tools
    
private:
};

// =============================================================================
// Factory methods for tool creation
// =============================================================================

std::unique_ptr<local::Tool> make_basalt_tool(const Preferences& p) {
    auto tool = std::make_unique<BasaltTool>();
    return tool;
}

std::unique_ptr<local::Tool> make_git_inspect_tool() {
    auto tool = std::make_unique<GitInspectTool>();
    return tool;
}

// APP-01: Factory for Blender tool (creative application tools)
std::unique_ptr<local::Tool> make_blender_tool(const Preferences& p) {
    auto tool = std::make_unique<BlenderTool>();
    
    // Initialize with default config (will auto-detect Blender if possible)
    tool->adapter.reset(new BlenderAdapter());
    
    return tool;
}

// APP-02: Factory for ComfyUI tool (creative application tools)
std::unique_ptr<local::Tool> make_comfyui_tool(const Preferences& p) {
    auto tool = std::make_unique<ComfyUITool>();
    
    // Initialize with default config (will try to discover ComfyUI if running)
    tool->adapter.reset(new helix::ComfyUIAdapter());
    
    return tool;
}

} // namespace helix::local
