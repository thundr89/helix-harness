#include "helix/change_review.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <unordered_set>

namespace helix {
namespace {

std::string trim(std::string_view s) {
    size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    size_t e = s.size();
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return std::string(s.substr(b, e - b));
}

std::string to_lower_ascii(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string clip(std::string s, size_t max_len) {
    if (s.size() > max_len) {
        s.resize(max_len - 3);
        s += "...";
    }
    return s;
}

std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) {
            std::string line = text.substr(pos);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            out.push_back(std::move(line));
            break;
        }
        std::string line = text.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out.push_back(std::move(line));
        pos = nl + 1;
        if (pos == text.size()) break;
    }
    return out;
}

bool is_code_file(const std::string& path) {
    const std::string low = to_lower_ascii(path);
    for (const char* ext : {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inl", ".cu", ".cuh",
                            ".js", ".ts", ".tsx", ".jsx", ".py", ".cs", ".java", ".go", ".rs", ".gsc", ".csc"}) {
        if (low.ends_with(ext)) return true;
    }
    return false;
}

bool is_c_like_file(const std::string& path) {
    const std::string low = to_lower_ascii(path);
    for (const char* ext : {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inl", ".cu", ".cuh",
                            ".js", ".ts", ".tsx", ".jsx", ".cs", ".java", ".go", ".rs", ".gsc", ".csc"}) {
        if (low.ends_with(ext)) return true;
    }
    return false;
}

// Compute net brace/paren/bracket deltas for a C-like snippet, ignoring strings, char literals, and comments.
struct BalanceDelta {
    int curly = 0;
    int paren = 0;
    int bracket = 0;
};

BalanceDelta compute_balance(const std::string& text) {
    BalanceDelta d;
    bool in_line_comment = false;
    bool in_block_comment = false;
    bool in_double = false;
    bool in_single = false;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        const char next = (i + 1 < text.size()) ? text[i + 1] : '\0';
        if (in_line_comment) {
            if (c == '\n') in_line_comment = false;
            continue;
        }
        if (in_block_comment) {
            if (c == '*' && next == '/') {
                in_block_comment = false;
                ++i;
            }
            continue;
        }
        if (in_double) {
            if (c == '\\' && next != '\0') { ++i; continue; }
            if (c == '"') in_double = false;
            continue;
        }
        if (in_single) {
            if (c == '\\' && next != '\0') { ++i; continue; }
            if (c == '\'') in_single = false;
            continue;
        }
        if (c == '/' && next == '/') { in_line_comment = true; ++i; continue; }
        if (c == '/' && next == '*') { in_block_comment = true; ++i; continue; }
        if (c == '"') { in_double = true; continue; }
        if (c == '\'') { in_single = true; continue; }
        if (c == '{') ++d.curly;
        else if (c == '}') --d.curly;
        else if (c == '(') ++d.paren;
        else if (c == ')') --d.paren;
        else if (c == '[') ++d.bracket;
        else if (c == ']') --d.bracket;
    }
    return d;
}

bool looks_like_secret_token(const std::string& line) {
    // High-confidence secret prefixes (avoiding short/generic words).
    if (line.find("-----BEGIN ") != std::string::npos && line.find("PRIVATE KEY-----") != std::string::npos)
        return true;
    for (const char* prefix : {"sk-proj-", "sk-ant-", "ghp_", "gho_", "github_pat_", "AIzaSy", "AKIA"}) {
        const size_t pos = line.find(prefix);
        if (pos != std::string::npos) {
            size_t len = 0;
            while (pos + len < line.size() &&
                   (std::isalnum(static_cast<unsigned char>(line[pos + len])) ||
                    line[pos + len] == '_' || line[pos + len] == '-')) {
                ++len;
            }
            if (len >= 16) return true;
        }
    }
    return false;
}

bool has_word_call(const std::string& line, std::string_view fn) {
    size_t pos = 0;
    while ((pos = line.find(fn, pos)) != std::string::npos) {
        const bool left_ok = (pos == 0) ||
                             !(std::isalnum(static_cast<unsigned char>(line[pos - 1])) || line[pos - 1] == '_' ||
                               line[pos - 1] == '.' || line[pos - 1] == '>');
        const size_t after = pos + fn.size();
        size_t j = after;
        while (j < line.size() && line[j] == ' ') ++j;
        if (left_ok && j < line.size() && line[j] == '(') return true;
        pos = after;
    }
    return false;
}

bool is_comment_only(const std::string& trimmed) {
    return trimmed.starts_with("//") || trimmed.starts_with("/*") || trimmed.starts_with("*") ||
           trimmed.starts_with("#");
}

int severity_rank(const std::string& sev) {
    if (sev == "high") return 0;
    if (sev == "medium") return 1;
    return 2;
}

}  // namespace

ChangeReviewResult review_edit_change(const std::string& rel_path,
                                      const std::string& old_block,
                                      const std::string& new_block,
                                      int start_line,
                                      size_t max_findings) {
    ChangeReviewResult res;
    if (old_block == new_block || max_findings == 0) return res;

    const auto old_lines = split_lines(old_block);
    const auto new_lines = split_lines(new_block);

    // Build a multiset/set of trimmed old lines so we only flag genuinely newly introduced lines.
    std::unordered_set<std::string> existing_lines;
    existing_lines.reserve(old_lines.size());
    for (const auto& l : old_lines) existing_lines.insert(trim(l));

    const bool code = is_code_file(rel_path);
    const bool c_like = is_c_like_file(rel_path);
    const int base_line = std::max(1, start_line);

    std::vector<ChangeReviewFinding> candidates;
    auto push_unique = [&](ChangeReviewFinding f) {
        for (const auto& cur : candidates) {
            if (cur.category == f.category && cur.line == f.line) return;
        }
        candidates.push_back(std::move(f));
    };

    // 1. Line-level checks on newly added lines.
    for (size_t i = 0; i < new_lines.size(); ++i) {
        const std::string t = trim(new_lines[i]);
        if (t.empty() || existing_lines.contains(t)) continue;
        const int lineno = base_line + static_cast<int>(i);

        // Secret / credential leak check (applies to all file types).
        if (looks_like_secret_token(t)) {
            push_unique({"high", "secret", rel_path, lineno,
                         "Possible hardcoded secret or private key added; verify and remove if real.",
                         clip(t, 120)});
            continue;
        }

        if (!code) continue;

        const bool comment = is_comment_only(t);

        // Unsafe / dangerous API check (non-comment code lines).
        if (!comment) {
            for (const char* unsafe_fn : {"strcpy", "strcat", "sprintf", "gets", "system"}) {
                if (has_word_call(t, unsafe_fn)) {
                    push_unique({"high", "safety", rel_path, lineno,
                                 std::string("Unsafe call `") + unsafe_fn + "()` added; verify bounds/injection safety.",
                                 clip(t, 120)});
                    break;
                }
            }

            // Empty catch block on a single line: "catch (...) {}" or "catch (const ...) {}"
            const std::string low = to_lower_ascii(t);
            if (c_like && low.find("catch") != std::string::npos &&
                (t.find("{}") != std::string::npos || t.find("{ }") != std::string::npos)) {
                push_unique({"medium", "logic", rel_path, lineno,
                             "Empty `catch` block added; verify whether errors are intentionally swallowed.",
                             clip(t, 120)});
            }

            // Debug / stub leftovers in code.
            if (low.find("console.log(") != std::string::npos ||
                low.find("assert(false)") != std::string::npos ||
                low.find("not implemented") != std::string::npos ||
                (low.find("printf(") != std::string::npos && low.find("debug") != std::string::npos)) {
                push_unique({"medium", "debug", rel_path, lineno,
                             "Possible debug or placeholder code added; verify before finishing.",
                             clip(t, 120)});
            }
        } else {
            // Newly introduced TODO/FIXME/HACK markers in comments.
            if (t.find("TODO") != std::string::npos || t.find("FIXME") != std::string::npos ||
                t.find("HACK") != std::string::npos) {
                push_unique({"medium", "debug", rel_path, lineno,
                             "New TODO/FIXME/HACK marker added; confirm it is intentional.",
                             clip(t, 120)});
            }
        }
    }

    // 2. Structural brace/paren/bracket balance delta on C-like files.
    if (c_like) {
        const auto old_b = compute_balance(old_block);
        const auto new_b = compute_balance(new_block);
        if (old_b.curly != new_b.curly || old_b.paren != new_b.paren || old_b.bracket != new_b.bracket) {
            std::string detail;
            if (old_b.curly != new_b.curly) detail += "{} ";
            if (old_b.paren != new_b.paren) detail += "() ";
            if (old_b.bracket != new_b.bracket) detail += "[] ";
            push_unique({"high", "syntax", rel_path, base_line,
                         "Delimiter balance changed (" + trim(detail) + "); re-read surrounding block for missing/extra delimiters.",
                         clip(new_lines.empty() ? std::string{} : trim(new_lines.front()), 120)});
        }
    }

    // 3. Large pure deletion check.
    if (old_lines.size() >= 20 && new_block.empty()) {
        push_unique({"medium", "scope", rel_path, base_line,
                     "Removed " + std::to_string(old_lines.size()) + " lines with empty replacement; verify no unintended code loss.",
                     {}});
    }

    if (candidates.empty()) return res;

    // Sort by severity (high -> medium -> info), preserving line order within the same severity.
    std::stable_sort(candidates.begin(), candidates.end(), [](const ChangeReviewFinding& a, const ChangeReviewFinding& b) {
        return severity_rank(a.severity) < severity_rank(b.severity);
    });

    if (candidates.size() > max_findings) candidates.resize(max_findings);
    res.findings = std::move(candidates);

    std::ostringstream oss;
    oss << "\n[Change review: " << res.findings.size() << " item" << (res.findings.size() == 1 ? "" : "s")
        << " to verify with read_lines]";
    for (size_t i = 0; i < res.findings.size(); ++i) {
        const auto& f = res.findings[i];
        oss << "\n" << (i + 1) << ". [" << f.severity << "/" << f.category << "] "
            << f.file << ":" << f.line << " - " << f.claim;
        if (!f.snippet.empty()) oss << " | " << f.snippet;
    }
    res.summary = oss.str();
    return res;
}

}  // namespace helix
