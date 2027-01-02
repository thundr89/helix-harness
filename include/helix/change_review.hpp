#pragma once

#include <functional>
#include <string>
#include <vector>

namespace helix {

struct ChangeReviewFinding {
    std::string severity;   // "high", "medium", "info"
    std::string category;   // "secret", "syntax", "safety", "logic", "debug", "scope"
    std::string file;       // workspace-relative posix path
    int line = 0;           // 1-based line number in the updated file
    std::string claim;      // concise, verifiable claim for the main agent
    std::string snippet;    // trimmed offending line
};

struct ChangeReviewResult {
    std::vector<ChangeReviewFinding> findings;  // bounded to max_findings (default 3)
    std::string summary;                        // compact block appended to edit_block tool output
};

/// Optional extension hook for a future local CPU code-review model.
/// Receives the candidate rule-based result and may refine/augment it (still capped at 3 findings).
using ChangeReviewHook = std::function<void(const std::string& file,
                                            const std::string& old_block,
                                            const std::string& new_block,
                                            int start_line,
                                            ChangeReviewResult& result)>;

/// Rule-based post-edit change reviewer. Inspects only newly introduced lines
/// (plus structural balance and large-deletion scope) and emits at most
/// `max_findings` (default 3) line-anchored claims for the main agent to verify.
ChangeReviewResult review_edit_change(const std::string& rel_path,
                                      const std::string& old_block,
                                      const std::string& new_block,
                                      int start_line,
                                      size_t max_findings = 3);

}  // namespace helix
