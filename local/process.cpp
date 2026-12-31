#include "local/process.hpp"
#include "helix/blender_adapter.hpp"

namespace helix::local {

// =============================================================================
// Tool registry - APP-01: Blender adapter registered as a tool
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

// APP-01: Factory for Blender tool
std::unique_ptr<local::Tool> make_blender_tool(const Preferences& p) {
    auto tool = std::make_unique<BlenderTool>();
    
    // Initialize with default config (will auto-detect Blender if possible)
    tool->adapter.reset(new BlenderAdapter());
    
    return tool;
}

} // namespace helix::local
