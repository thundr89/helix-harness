#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace helix {

struct BuildErrorGroup {
    std::string kind;          // "cmake", "msvc", "linker", "nvcc", "clang", "nmake", "ctest"
    std::string code;          // e.g. "C2065", "LNK2019", "NVCC", "U1077", "CMAKE", "CTEST"
    std::string file;          // workspace-relative posix path if known
    int line = 0;              // 1-based line number if known
    int column = 0;            // 1-based column if known
    std::string message;       // concise error message
    std::string raw_line;      // original log line (trimmed, bounded)
    int count = 1;             // deduplicated occurrence count
};

struct BuildTriageResult {
    std::vector<BuildErrorGroup> groups;
    int total_errors = 0;
    int suppressed_notes = 0;
    std::string summary;       // formatted compact summary for the main agent
    std::string signature;     // stable compact signature for LoopGuard
};

/// Rule-based triage and deduplication for MSBuild/MSVC, Linker, NVCC, CMake,
/// NMake, CTest, and GCC/Clang build logs. Normalizes absolute and sandbox
/// paths (e.g. `.../src/<rel>`) back to workspace-relative POSIX paths.
/// Returns an empty `groups` vector when no build errors are recognized.
BuildTriageResult triage_build_output(const std::string& raw_output,
                                      const std::filesystem::path& workspace_root = {},
                                      size_t max_groups = 12);

/// Extracts up to `max_candidates` (default 20) deduplicated, line-numbered candidate
/// log lines from an unrecognized failure log for optional CPU-ranker scoring.
/// Returns empty if the log is too short to benefit from ranking.
std::vector<std::string> extract_uncertain_error_candidates(const std::string& raw_output,
                                                            size_t max_candidates = 20);

/// Formats the top `max_shown` (default 5) CPU-ranked candidate log lines into a compact summary.
std::string format_ranked_log_triage(const std::vector<std::string>& ranked_candidates,
                                     size_t total_candidates,
                                     size_t max_shown = 5);

}  // namespace helix
