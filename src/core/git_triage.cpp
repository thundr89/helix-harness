#include "helix/git_triage.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace helix {
namespace {

std::string trim(std::string_view s) {
    size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    size_t e = s.size();
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return std::string(s.substr(b, e - b));
}

int parse_hunk_new_start(std::string_view line) {
    // Format: "@@ -old_start,old_len +new_start,new_len @@"
    const size_t plus = line.find(" +");
    if (plus == std::string_view::npos) return 0;
    size_t i = plus + 2;
    int val = 0;
    bool any = false;
    while (i < line.size() && std::isdigit(static_cast<unsigned char>(line[i]))) {
        any = true;
        if (val < 10000000) val = val * 10 + (line[i] - '0');
        ++i;
    }
    return any ? val : 0;
}

std::string extract_diff_path(std::string_view line) {
    // "diff --git a/foo/bar.cpp b/foo/bar.cpp"
    const size_t bpos = line.rfind(" b/");
    if (bpos != std::string_view::npos && bpos + 3 < line.size()) {
        return std::string(line.substr(bpos + 3));
    }
    return {};
}

GitTriageResult summarize_diff(const std::string& raw_output, size_t max_files) {
    GitTriageResult res;
    std::istringstream iss(raw_output);
    std::string line;
    GitFileDiffSummary* cur = nullptr;

    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();

        if (line.starts_with("diff --git ")) {
            GitFileDiffSummary f;
            f.path = extract_diff_path(line);
            res.files.push_back(std::move(f));
            cur = &res.files.back();
            continue;
        }
        if (line.starts_with("+++ ")) {
            std::string p = trim(line.substr(4));
            if (p.starts_with("b/")) p.erase(0, 2);
            if (!cur) {
                GitFileDiffSummary f;
                f.path = p;
                res.files.push_back(std::move(f));
                cur = &res.files.back();
            } else if (cur->path.empty() && p != "/dev/null") {
                cur->path = p;
            }
            continue;
        }
        if (!cur) continue;

        if (line.starts_with("Binary files ") || line == "GIT binary patch") {
            cur->binary = true;
            continue;
        }
        if (line.starts_with("@@ ")) {
            ++cur->hunks;
            ++res.total_hunks;
            if (cur->first_line == 0) cur->first_line = parse_hunk_new_start(line);
            continue;
        }
        if (line.starts_with("+") && !line.starts_with("+++")) {
            ++cur->added;
            ++res.total_added;
        } else if (line.starts_with("-") && !line.starts_with("---")) {
            ++cur->removed;
            ++res.total_removed;
        }
    }

    // Avoid noise on small single-file diffs that easily fit in the budget.
    if (res.files.empty() || (res.files.size() == 1 && raw_output.size() < 2500)) {
        return {};
    }

    // Rank files by total churn (added + removed), preserving order on ties.
    std::stable_sort(res.files.begin(), res.files.end(),
                     [](const GitFileDiffSummary& a, const GitFileDiffSummary& b) {
                         return (a.added + a.removed) > (b.added + b.removed);
                     });

    const size_t shown = std::min(res.files.size(), max_files);
    std::ostringstream oss;
    oss << "[Git diff triage: " << res.files.size() << " files (+"
        << res.total_added << "/-" << res.total_removed << ", "
        << res.total_hunks << " hunks)]\n";
    for (size_t i = 0; i < shown; ++i) {
        const auto& f = res.files[i];
        oss << (i + 1) << ". " << (f.path.empty() ? "<unknown>" : f.path);
        if (f.binary) {
            oss << " (binary)";
        } else {
            oss << " (+" << f.added << "/-" << f.removed;
            if (f.hunks > 0) oss << ", " << f.hunks << (f.hunks == 1 ? " hunk" : " hunks");
            if (f.first_line > 0) oss << ", line " << f.first_line;
            oss << ")";
        }
        oss << "\n";
    }
    if (res.files.size() > shown) {
        oss << "... +" << (res.files.size() - shown) << " more files\n";
    }
    res.summary = oss.str();
    res.status = std::to_string(res.files.size()) + " files (+" +
                 std::to_string(res.total_added) + "/-" + std::to_string(res.total_removed) + ")";
    return res;
}

GitTriageResult summarize_status(const std::string& raw_output) {
    GitTriageResult res;
    std::istringstream iss(raw_output);
    std::string line;
    int staged = 0, modified = 0, untracked = 0, deleted = 0, renamed = 0, total = 0;

    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() < 4 || line.starts_with("branch:") || line.starts_with("##")) continue;
        // Canonical porcelain/HELIX status lines: "XY path" or "[staged] path" / "M  path" / "?? path"
        const std::string t = trim(line);
        if (t.empty()) continue;
        ++total;
        if (line.starts_with("?? ") || t.starts_with("untracked:")) {
            ++untracked;
        } else if (line.size() >= 3 && line[2] == ' ') {
            const char x = line[0];
            const char y = line[1];
            if (x == 'R' || y == 'R') ++renamed;
            else if (x == 'D' || y == 'D') ++deleted;
            else {
                if (x != ' ' && x != '?') ++staged;
                if (y != ' ' && y != '?') ++modified;
            }
        }
    }

    if (total < 12 && raw_output.size() < 1200) return {};

    std::ostringstream oss;
    oss << "[Git status triage: " << total << " entries (staged=" << staged
        << ", modified=" << modified << ", untracked=" << untracked;
    if (deleted > 0) oss << ", deleted=" << deleted;
    if (renamed > 0) oss << ", renamed=" << renamed;
    oss << ")]\n";
    res.summary = oss.str();
    res.status = std::to_string(total) + " entries (staged=" + std::to_string(staged) +
                 ", mod=" + std::to_string(modified) + ", untracked=" + std::to_string(untracked) + ")";
    return res;
}

}  // namespace

GitTriageResult summarize_git_output(const std::string& operation,
                                     const std::string& raw_output,
                                     size_t max_files) {
    if (raw_output.empty()) return {};
    if (operation == "diff" || operation == "staged_diff" || operation == "show") {
        return summarize_diff(raw_output, max_files);
    }
    if (operation == "status") {
        return summarize_status(raw_output);
    }
    return {};
}

}  // namespace helix
