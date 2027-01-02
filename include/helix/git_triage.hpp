#pragma once

#include <string>
#include <vector>

namespace helix {

struct GitFileDiffSummary {
    std::string path;
    int added = 0;
    int removed = 0;
    int hunks = 0;
    int first_line = 0;  // 1-based line number of the first new-side hunk
    bool binary = false;
};

struct GitTriageResult {
    std::vector<GitFileDiffSummary> files;
    int total_added = 0;
    int total_removed = 0;
    int total_hunks = 0;
    std::string summary;  // compact header prepended before budget truncation
    std::string status;   // short status line for UI/log (e.g. "6 files (+120/-18)")
};

/// Summarizes large `git_inspect` diff/staged_diff/show or status outputs
/// before token-budget truncation so the main agent always sees the complete
/// file + hunk map. Returns an empty `summary` for small single-file outputs.
GitTriageResult summarize_git_output(const std::string& operation,
                                     const std::string& raw_output,
                                     size_t max_files = 16);

}  // namespace helix
