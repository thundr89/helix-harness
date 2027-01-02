#pragma once

#include "helix/read_tools.hpp"
#include "helix/snapshot_manager.hpp"
#include "helix/tool_schema.hpp"

#include <filesystem>

namespace helix {

class EditTools {
public:
    EditTools(std::filesystem::path workspace_root, SnapshotManager& snapshots);

    /// Executes `edit_block` atomically under `tx_id`.
    /// Refuses ambiguous (>1) or missing (0) matches.
    ToolOutput execute_edit_block(TransactionId tx_id,
                                  const JsonValue& parsed_args,
                                  const std::filesystem::path& resolved_path,
                                  int output_token_limit,
                                  bool enable_review = true) const;

private:
    std::filesystem::path workspace_root_;
    SnapshotManager& snapshots_;
};

}  // namespace helix
