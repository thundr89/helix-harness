#include "helix/build_triage.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <unordered_map>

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

std::string normalize_slashes(std::string p) {
    for (char& c : p) {
        if (c == '\\') c = '/';
    }
    while (p.size() >= 2 && p[0] == '.' && p[1] == '/') p.erase(0, 2);
    return p;
}

std::string normalize_file_path(std::string raw, const std::filesystem::path& workspace_root) {
    raw = trim(raw);
    if (raw.empty()) return {};
    // Strip leading MSBuild parallel project prefix like "1>" or "12>"
    if (!raw.empty() && std::isdigit(static_cast<unsigned char>(raw[0]))) {
        size_t i = 0;
        while (i < raw.size() && std::isdigit(static_cast<unsigned char>(raw[i]))) ++i;
        if (i < raw.size() && raw[i] == '>') raw = trim(raw.substr(i + 1));
    }
    std::string p = normalize_slashes(raw);
    const std::string p_low = to_lower_ascii(p);

    // Strip workspace root prefix if present.
    if (!workspace_root.empty()) {
        std::string root = normalize_slashes(workspace_root.generic_string());
        if (!root.empty() && root.back() != '/') root.push_back('/');
        const std::string root_low = to_lower_ascii(root);
        if (p_low.starts_with(root_low)) {
            return p.substr(root.size());
        }
    }

    // Strip AppContainer sandbox snapshot prefix (e.g. ".../helix-box-123/src/<rel>" or ".../box/src/<rel>").
    for (const std::string_view marker : {"/helix-box-", "/helix_box_", "/helix-shell-"}) {
        const size_t m = p_low.find(marker);
        if (m != std::string::npos) {
            const size_t src_pos = p_low.find("/src/", m);
            if (src_pos != std::string::npos) {
                return p.substr(src_pos + 5);
            }
        }
    }

    // Collapse "../" prefixes from out-of-source build dirs like "../src/core/foo.cpp" -> "src/core/foo.cpp".
    while (p.starts_with("../")) p.erase(0, 3);
    return p;
}

bool parse_int(std::string_view sv, int& out) {
    if (sv.empty()) return false;
    int val = 0;
    for (char c : sv) {
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
        if (val > 10000000) return false;
        val = val * 10 + (c - '0');
    }
    out = val;
    return true;
}

bool parse_line_col(std::string_view inside, int& line, int& col) {
    line = 0;
    col = 0;
    const size_t comma = inside.find(',');
    if (comma == std::string_view::npos) {
        return parse_int(inside, line) && line > 0;
    }
    int l = 0, c = 0;
    if (!parse_int(inside.substr(0, comma), l) || l <= 0) return false;
    // MSVC can also emit "(12,5-10)" -> take first column.
    auto rest = inside.substr(comma + 1);
    const size_t dash = rest.find('-');
    if (dash != std::string_view::npos) rest = rest.substr(0, dash);
    parse_int(rest, c);
    line = l;
    col = c;
    return true;
}

// Strip trailing MSBuild project annotation: " [C:\...\target.vcxproj]"
std::string strip_msbuild_project_suffix(std::string msg) {
    const size_t lb = msg.rfind(" [");
    if (lb != std::string::npos && msg.ends_with("]")) {
        const auto tail = to_lower_ascii(msg.substr(lb));
        if (tail.find(".vcxproj]") != std::string::npos || tail.find(".csproj]") != std::string::npos ||
            tail.find(".sln]") != std::string::npos) {
            msg.resize(lb);
        }
    }
    return trim(msg);
}

// Strip leading MSBuild worker prefix like "  1>" or "12>"
std::string strip_msbuild_prefix(std::string_view line) {
    std::string s = trim(line);
    size_t i = 0;
    while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) ++i;
    if (i > 0 && i < s.size() && s[i] == '>') {
        return trim(s.substr(i + 1));
    }
    return s;
}

bool is_note_line(const std::string& clean_low) {
    return clean_low.find(": note:") != std::string::npos ||
           clean_low.starts_with("see reference to ") ||
           clean_low.starts_with("see declaration of ") ||
           clean_low.starts_with("the template instantiation context") ||
           clean_low.starts_with("with [") ||
           clean_low.starts_with("compiling...");
}

bool parse_msvc_or_nvcc_line(const std::string& clean,
                             const std::filesystem::path& ws,
                             BuildErrorGroup& out) {
    // Pattern: <file>(<line>[,<col>]) : [fatal ]error [CODE]: <msg>
    // Also matches NVCC: <file>(<line>): error: <msg>  or  <file>(<line>): error #123: <msg>
    const std::string low = to_lower_ascii(clean);
    size_t err_pos = low.find(": fatal error ");
    bool is_fatal = true;
    size_t after_kw = 0;
    if (err_pos != std::string::npos) {
        after_kw = err_pos + 14;
    } else {
        is_fatal = false;
        err_pos = low.find(": error ");
        if (err_pos != std::string::npos) {
            after_kw = err_pos + 8;
        } else {
            err_pos = low.find(": error:");
            if (err_pos != std::string::npos) {
                after_kw = err_pos + 8;
            }
        }
    }
    if (err_pos == std::string::npos) return false;
    (void)is_fatal;

    std::string lhs = trim(clean.substr(0, err_pos));
    std::string rhs = clean.substr(after_kw);

    // Check for LINK / NMAKE / LIB / CL tool prefix (no parens).
    const std::string lhs_low = to_lower_ascii(lhs);
    if (lhs_low == "link" || lhs_low == "nmake" || lhs_low == "lib" || lhs_low == "cl" ||
        lhs_low.ends_with(".obj") || lhs_low.ends_with(".lib")) {
        const size_t colon = rhs.find(':');
        if (colon != std::string::npos) {
            std::string code = trim(rhs.substr(0, colon));
            std::string msg = strip_msbuild_project_suffix(rhs.substr(colon + 1));
            if (!code.empty() && code.size() <= 16) {
                out.code = code;
                out.message = msg;
                if (lhs_low == "nmake" || code.starts_with("U")) out.kind = "nmake";
                else if (lhs_low == "link" || code.starts_with("LNK")) out.kind = "linker";
                else out.kind = "msvc";
                if (lhs_low.ends_with(".obj") || lhs_low.ends_with(".lib")) {
                    out.file = normalize_file_path(lhs, ws);
                }
                out.raw_line = clip(clean, 240);
                return !out.message.empty();
            }
        }
        return false;
    }

    // Check for <file>(<line>[,<col>])
    if (!lhs.empty() && lhs.back() == ')') {
        const size_t lp = lhs.rfind('(');
        if (lp != std::string::npos && lp > 0) {
            int line = 0, col = 0;
            if (parse_line_col(lhs.substr(lp + 1, lhs.size() - lp - 2), line, col)) {
                out.file = normalize_file_path(lhs.substr(0, lp), ws);
                out.line = line;
                out.column = col;

                // Determine if there is an error code before ':'.
                if (clean.compare(err_pos, 8, ": error:") == 0) {
                    out.kind = "nvcc";
                    out.code = "NVCC";
                    out.message = strip_msbuild_project_suffix(rhs);
                } else {
                    const size_t colon = rhs.find(':');
                    if (colon != std::string::npos && colon <= 16) {
                        std::string code = trim(rhs.substr(0, colon));
                        out.code = code.empty() ? "ERR" : code;
                        out.message = strip_msbuild_project_suffix(rhs.substr(colon + 1));
                        if (!code.empty() && (code[0] == '#' || code.starts_with("NV"))) {
                            out.kind = "nvcc";
                        } else if (code.starts_with("LNK")) {
                            out.kind = "linker";
                        } else if (code.starts_with("MSB")) {
                            out.kind = "msbuild";
                        } else {
                            out.kind = "msvc";
                        }
                    } else {
                        out.kind = "nvcc";
                        out.code = "NVCC";
                        out.message = strip_msbuild_project_suffix(rhs);
                    }
                }
                out.raw_line = clip(clean, 240);
                return !out.message.empty();
            }
        }
    }

    // Generic MSBuild error without line number, e.g. "C:\...\foo.vcxproj : error MSBxxxx: ..."
    const size_t colon = rhs.find(':');
    if (colon != std::string::npos && colon <= 16) {
        std::string code = trim(rhs.substr(0, colon));
        if (code.starts_with("MSB") || code.starts_with("C") || code.starts_with("LNK") ||
            code.starts_with("D") || code.starts_with("U")) {
            out.code = code;
            out.kind = code.starts_with("LNK") ? "linker" : (code.starts_with("MSB") ? "msbuild" : "msvc");
            out.file = normalize_file_path(lhs, ws);
            out.message = strip_msbuild_project_suffix(rhs.substr(colon + 1));
            out.raw_line = clip(clean, 240);
            return !out.message.empty();
        }
    }
    return false;
}

bool parse_nvcc_tool_line(const std::string& clean, BuildErrorGroup& out) {
    const std::string low = to_lower_ascii(clean);
    for (const char* prefix : {"nvcc fatal", "nvcc error", "ptxas error", "ptxas fatal", "cicc error"}) {
        if (low.starts_with(prefix)) {
            const size_t colon = clean.find(':');
            if (colon != std::string::npos) {
                out.kind = "nvcc";
                out.code = "NVCC";
                out.message = trim(clean.substr(colon + 1));
                out.raw_line = clip(clean, 240);
                return !out.message.empty();
            }
        }
    }
    return false;
}

bool parse_gcc_clang_line(const std::string& clean,
                          const std::filesystem::path& ws,
                          BuildErrorGroup& out) {
    // Pattern: <file>:<line>[:<col>]: [fatal ]error: <msg>
    const std::string low = to_lower_ascii(clean);
    size_t err_pos = low.find(": fatal error: ");
    size_t msg_off = 15;
    if (err_pos == std::string::npos) {
        err_pos = low.find(": error: ");
        msg_off = 9;
    }
    if (err_pos == std::string::npos) return false;

    std::string lhs = clean.substr(0, err_pos);
    // Split last :col or :line
    const size_t last_colon = lhs.rfind(':');
    if (last_colon == std::string::npos || last_colon == 0) return false;
    int v1 = 0;
    if (!parse_int(lhs.substr(last_colon + 1), v1) || v1 <= 0) return false;

    std::string before = lhs.substr(0, last_colon);
    int line = v1, col = 0;
    const size_t prev_colon = before.rfind(':');
    if (prev_colon != std::string::npos && prev_colon > 1) {
        int v0 = 0;
        if (parse_int(before.substr(prev_colon + 1), v0) && v0 > 0) {
            line = v0;
            col = v1;
            before.resize(prev_colon);
        }
    }

    out.kind = "clang";
    out.code = "ERR";
    out.file = normalize_file_path(before, ws);
    out.line = line;
    out.column = col;
    out.message = trim(clean.substr(err_pos + msg_off));
    out.raw_line = clip(clean, 240);
    return !out.file.empty() && !out.message.empty();
}

int kind_priority(const std::string& kind) {
    if (kind == "cmake") return 0;
    if (kind == "msvc" || kind == "nvcc" || kind == "clang") return 1;
    if (kind == "linker") return 2;
    if (kind == "msbuild" || kind == "nmake") return 3;
    if (kind == "ctest") return 4;
    return 5;
}

}  // namespace

BuildTriageResult triage_build_output(const std::string& raw_output,
                                      const std::filesystem::path& workspace_root,
                                      size_t max_groups) {
    BuildTriageResult res;
    if (raw_output.empty()) return res;

    std::vector<std::string> lines;
    {
        std::istringstream iss(raw_output);
        std::string line;
        while (std::getline(iss, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            lines.push_back(std::move(line));
        }
    }

    std::unordered_map<std::string, size_t> index_by_key;
    auto add_group = [&](BuildErrorGroup g) {
        ++res.total_errors;
        std::string key = g.kind + "|" + g.code + "|" + to_lower_ascii(g.file) + "|" +
                          std::to_string(g.line) + "|" + to_lower_ascii(g.message);
        auto it = index_by_key.find(key);
        if (it != index_by_key.end()) {
            ++res.groups[it->second].count;
            return;
        }
        index_by_key.emplace(std::move(key), res.groups.size());
        res.groups.push_back(std::move(g));
    };

    bool in_ctest_failed = false;
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string clean = strip_msbuild_prefix(lines[i]);
        if (clean.empty()) {
            in_ctest_failed = false;
            continue;
        }
        const std::string low = to_lower_ascii(clean);

        // CMake Error block: "CMake Error at path:line (cmd):"
        if (clean.starts_with("CMake Error")) {
            BuildErrorGroup g;
            g.kind = "cmake";
            g.code = "CMAKE";
            const size_t at_pos = clean.find(" at ");
            if (at_pos != std::string::npos) {
                const size_t space_after = clean.find(' ', at_pos + 4);
                const std::string loc = clean.substr(at_pos + 4,
                    space_after == std::string::npos ? std::string::npos : space_after - (at_pos + 4));
                const size_t colon = loc.rfind(':');
                if (colon != std::string::npos) {
                    int ln = 0;
                    if (parse_int(loc.substr(colon + 1), ln)) {
                        g.file = normalize_file_path(loc.substr(0, colon), workspace_root);
                        g.line = ln;
                    }
                }
            }
            // Capture the first non-empty explanation line(s) right below.
            std::string msg;
            if (i + 1 < lines.size()) {
                const std::string next = trim(lines[i + 1]);
                if (!next.empty() && !next.starts_with("Call Stack")) {
                    msg = next;
                    if (i + 2 < lines.size()) {
                        const std::string next2 = trim(lines[i + 2]);
                        if (!next2.empty() && !next2.starts_with("Call Stack") &&
                            !next2.starts_with("--") && msg.size() < 120) {
                            msg += " " + next2;
                        }
                    }
                }
            }
            g.message = msg.empty() ? clean : clip(msg, 200);
            g.raw_line = clip(clean + (msg.empty() ? "" : " | " + msg), 240);
            add_group(std::move(g));
            continue;
        }

        // CTest summary section
        if (clean == "The following tests FAILED:") {
            in_ctest_failed = true;
            continue;
        }
        if (in_ctest_failed) {
            // e.g. "  3 - helix_cpu_ranker_test (Failed)"
            const size_t dash = clean.find(" - ");
            if (dash != std::string::npos) {
                BuildErrorGroup g;
                g.kind = "ctest";
                g.code = "CTEST";
                g.message = trim(clean.substr(dash + 3));
                g.raw_line = clip(clean, 240);
                add_group(std::move(g));
                continue;
            }
            in_ctest_failed = false;
        }

        if (is_note_line(low)) {
            ++res.suppressed_notes;
            continue;
        }

        BuildErrorGroup g;
        if (parse_msvc_or_nvcc_line(clean, workspace_root, g) ||
            parse_nvcc_tool_line(clean, g) ||
            parse_gcc_clang_line(clean, workspace_root, g)) {
            add_group(std::move(g));
        }
    }

    if (res.groups.empty()) return res;

    // Prioritize root causes (cmake -> compile -> linker -> msbuild/nmake -> ctest),
    // preserving discovery order within the same priority.
    std::stable_sort(res.groups.begin(), res.groups.end(), [](const BuildErrorGroup& a, const BuildErrorGroup& b) {
        return kind_priority(a.kind) < kind_priority(b.kind);
    });

    const size_t shown = std::min(res.groups.size(), max_groups);
    std::ostringstream oss;
    oss << "[Build error triage: " << res.groups.size() << " unique ("
        << res.total_errors << " total";
    if (res.suppressed_notes > 0) oss << ", " << res.suppressed_notes << " notes skipped";
    oss << ")]\n";

    for (size_t i = 0; i < shown; ++i) {
        const auto& g = res.groups[i];
        oss << (i + 1) << ". [" << g.code << "] ";
        if (!g.file.empty()) {
            oss << g.file;
            if (g.line > 0) {
                oss << ":" << g.line;
                if (g.column > 0) oss << ":" << g.column;
            }
            oss << " - ";
        }
        oss << clip(g.message, 180);
        if (g.count > 1) oss << " (x" << g.count << ")";
        oss << "\n   raw: " << g.raw_line << "\n";
    }
    if (res.groups.size() > shown) {
        oss << "... +" << (res.groups.size() - shown) << " more unique errors\n";
    }
    res.summary = oss.str();

    // Compact signature for LoopGuard using the top 2 unique errors.
    std::ostringstream sig;
    const size_t sig_count = std::min<size_t>(res.groups.size(), 2);
    for (size_t i = 0; i < sig_count; ++i) {
        if (i > 0) sig << "; ";
        const auto& g = res.groups[i];
        sig << g.code << "@" << (g.file.empty() ? g.kind : g.file);
        if (g.line > 0) sig << ":" << g.line;
    }
    res.signature = sig.str();
    return res;
}

std::vector<std::string> extract_uncertain_error_candidates(const std::string& raw_output,
                                                            size_t max_candidates) {
    std::vector<std::string> out;
    if (raw_output.empty() || max_candidates == 0) return out;

    struct RawLine {
        int lineno = 0;
        std::string text;
        std::string low;
    };
    std::vector<RawLine> non_empty;
    {
        std::istringstream iss(raw_output);
        std::string line;
        int lineno = 0;
        while (std::getline(iss, line)) {
            ++lineno;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::string t = trim(line);
            if (t.size() < 4) continue;
            // Skip pure separator lines like "-----" or "====="
            bool all_punct = true;
            for (unsigned char c : t) {
                if (std::isalnum(c)) {
                    all_punct = false;
                    break;
                }
            }
            if (all_punct) continue;
            std::string low = to_lower_ascii(t);
            if (is_note_line(low)) continue;
            non_empty.push_back({lineno, std::move(t), std::move(low)});
        }
    }

    // Short logs already fit completely in the tool output; skip CPU ranking overhead.
    if (non_empty.size() < 8 && raw_output.size() < 1200) return out;

    auto looks_suspicious = [](const std::string& low) {
        static constexpr std::string_view kSignals[] = {
            "error", "fail", "exception", "traceback", "panic", "abort", "assert",
            "denied", "missing", "not found", "cannot", "unable", "undefined",
            "invalid", "timeout", "timed out", "segfault", "killed", "fatal",
            "refused", "corrupt", "mismatch", "unresolved", "no such file",
        };
        for (const auto kw : kSignals) {
            if (low.find(kw) != std::string::npos) return true;
        }
        return false;
    };

    std::unordered_map<std::string, bool> seen;
    auto push_line = [&](const RawLine& rl) {
        if (out.size() >= max_candidates) return;
        if (seen.contains(rl.low)) return;
        seen.emplace(rl.low, true);
        out.push_back("L" + std::to_string(rl.lineno) + ": " + clip(rl.text, 200));
    };

    // Pass 1: suspicious lines (scan from the end first so trailing failures win if > max_candidates).
    std::vector<size_t> suspicious_idx;
    for (size_t i = 0; i < non_empty.size(); ++i) {
        if (looks_suspicious(non_empty[i].low)) suspicious_idx.push_back(i);
    }
    if (suspicious_idx.size() > max_candidates) {
        const size_t start = suspicious_idx.size() - max_candidates;
        for (size_t i = start; i < suspicious_idx.size(); ++i) push_line(non_empty[suspicious_idx[i]]);
    } else {
        for (size_t idx : suspicious_idx) push_line(non_empty[idx]);
    }

    // Pass 2: fill remaining slots with tail lines (root causes in unstructured logs often sit near the end).
    for (size_t i = non_empty.size(); i > 0 && out.size() < max_candidates; --i) {
        push_line(non_empty[i - 1]);
    }

    if (out.size() < 2) out.clear();
    return out;
}

std::string format_ranked_log_triage(const std::vector<std::string>& ranked_candidates,
                                     size_t total_candidates,
                                     size_t max_shown) {
    if (ranked_candidates.empty() || max_shown == 0) return {};
    const size_t shown = std::min(ranked_candidates.size(), max_shown);
    std::ostringstream oss;
    oss << "[Build error triage (CPU ranked): top " << shown << " of " << total_candidates
        << " candidate lines]\n";
    for (size_t i = 0; i < shown; ++i) {
        oss << (i + 1) << ". " << ranked_candidates[i] << "\n";
    }
    return oss.str();
}

}  // namespace helix
