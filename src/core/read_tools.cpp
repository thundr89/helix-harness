#include "helix/guardrails.hpp"
#include "helix/read_tools.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <unordered_set>

namespace helix {

namespace {

// Directories skipped by default during search_code and list_dir
bool is_ignored_dir(const std::string& name) {
    static const std::unordered_set<std::string> kIgnored = {
        ".git", ".svn", ".hg", "build", "out", "dist", "node_modules",
        ".venv", "venv", "third_party", ".vs", ".idea", ".helix_tool_logs", ".helix_traces",
    };
    return kIgnored.count(name) > 0;
}

bool is_probably_binary(const std::filesystem::path& p) {
    static const std::unordered_set<std::string> kBinExt = {
        ".exe", ".dll", ".lib", ".obj", ".pdb", ".basalt", ".gguf", ".safetensors",
        ".png", ".jpg", ".jpeg", ".webp", ".bmp", ".ico", ".zip", ".7z", ".tar", ".gz",
        ".pdf", ".mp4", ".wav", ".mp3", ".bin", ".dat", ".pak", ".pk3", ".spv",
    };
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return kBinExt.count(ext) > 0;
}

std::string to_rel_posix(const std::filesystem::path& p, const std::filesystem::path& root) {
    std::error_code ec;
    auto rel = std::filesystem::relative(p, root, ec);
    if (ec) return p.generic_string();
    return rel.generic_string();
}

bool is_outline_line(std::string_view line) {
    // Trim leading spaces
    size_t i = 0;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
    std::string_view s = line.substr(i);
    if (s.empty()) return false;
    if (s.starts_with("# ") || s.starts_with("## ") || s.starts_with("### ")) return true;
    if (s.starts_with("namespace ") || s.starts_with("class ") || s.starts_with("struct ") ||
        s.starts_with("enum ") || s.starts_with("template") || s.starts_with("def ") ||
        s.starts_with("function ") || s.starts_with("add_library(") || s.starts_with("add_executable(")) {
        return true;
    }
    // Likely C/C++/GSC function signature at top/class level (ends with '{' or ') const' etc., not control flow)
    if (i <= 4 && s.find('(') != std::string_view::npos && s.find(')') != std::string_view::npos &&
        !s.starts_with("if") && !s.starts_with("for") && !s.starts_with("while") &&
        !s.starts_with("switch") && !s.starts_with("return") && !s.starts_with("//") &&
        (s.ends_with("{") || s.ends_with(";") || s.ends_with("const") || s.ends_with("override"))) {
        return true;
    }
    return false;
}

}  // namespace

ReadTools::ReadTools(std::filesystem::path workspace_root, std::filesystem::path log_dir)
    : workspace_root_(std::move(workspace_root)), log_dir_(std::move(log_dir)) {}

ToolOutput ReadTools::apply_budget(const std::string& raw,
                                   const std::string& call_id,
                                   int token_limit) const {
    // Conservative 3.5 bytes/token budget so even dense JSON/code stays under token_limit
    const size_t byte_limit = static_cast<size_t>(std::max(128, token_limit)) * 7 / 2;
    ToolOutput out;
    out.ok = true;
    if (raw.size() <= byte_limit) {
        out.content = raw;
        out.truncated = false;
        return out;
    }

    // Persist full output to local log directory
    std::error_code ec;
    const auto log_path = log_dir_ / (call_id + ".log");
    if (!log_dir_.empty() && call_id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == call_id.npos &&
        guardrails::within(log_dir_, log_path) && guardrails::writable(workspace_root_, log_path)) {
        std::filesystem::create_directories(log_dir_, ec);
        std::ofstream ofs(log_path, std::ios::binary | std::ios::trunc);
        if (ofs) {
            ofs.write(raw.data(), static_cast<std::streamsize>(raw.size()));
            out.full_log_path = to_rel_posix(log_path, workspace_root_);
        }
    }

    // Cut cleanly on a line boundary if possible
    size_t cut = byte_limit;
    const size_t nl = raw.rfind('\n', byte_limit);
    if (nl != std::string::npos && nl > byte_limit / 2) {
        cut = nl + 1;
    }
    out.content = raw.substr(0, cut);
    out.content += "\n[TRUNCATED: showed " + std::to_string(cut) + " / " + std::to_string(raw.size()) +
                   " bytes (limit ~" + std::to_string(token_limit) + " tokens).";
    if (!out.full_log_path.empty()) {
        out.content += " Full output saved at " + out.full_log_path + ".";
    }
    out.content += " Request a narrower range if needed.]";
    out.truncated = true;
    return out;
}

ToolOutput ReadTools::run_read_lines(const std::filesystem::path& file_path,
                                     const JsonValue& args,
                                     const std::string& call_id,
                                     int token_limit) const {
    if (!std::filesystem::exists(file_path) || !std::filesystem::is_regular_file(file_path)) {
        return {false, "error: file not found: " + to_rel_posix(file_path, workspace_root_), false, {}};
    }
    if (is_probably_binary(file_path)) {
        return {false, "error: refusing to read binary file: " + to_rel_posix(file_path, workspace_root_), false, {}};
    }

    std::ifstream ifs(file_path);
    if (!ifs) {
        return {false, "error: cannot open file: " + to_rel_posix(file_path, workspace_root_), false, {}};
    }

    std::string mode = "lines";
    if (const JsonValue* mv = args.get("mode"); mv && mv->is_string()) mode = mv->s;

    int64_t start = 1;
    int64_t end = 200;
    if (const JsonValue* sv = args.get("start"); sv && sv->is_int()) start = std::max<int64_t>(1, sv->i);
    const auto* requested = args.get("end");
    end = start > INT64_MAX - 199 ? INT64_MAX : start + 199;
    if (requested && requested->is_int()) end = std::min(requested->i, end);

    std::ostringstream oss;
    std::string line;
    int64_t lineno = 0;
    int64_t total_lines = 0;

    if (mode == "outline") {
        oss << "OUTLINE " << to_rel_posix(file_path, workspace_root_) << ":\n";
        while (std::getline(ifs, line)) {
            ++lineno;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (is_outline_line(line)) {
                oss << "L" << lineno << ": " << line << "\n";
            }
        }
        oss << "(total lines: " << lineno << ")";
        return apply_budget(oss.str(), call_id, token_limit);
    }

    std::ostringstream body;
    while (std::getline(ifs, line)) {
        ++lineno;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (lineno >= start && lineno <= end) {
            body << "L" << lineno << ": " << line << "\n";
        }
    }
    total_lines = lineno;

    if (start > total_lines)
        return {false, "Start is past EOF. File has " + std::to_string(total_lines) + " lines.", false, {}};
    if (requested && requested->i > end && total_lines > end)
        oss << "Range limited to 200 lines. Continue at line " << end + 1 << ".\n";
    oss << "FILE " << to_rel_posix(file_path, workspace_root_)
        << " (lines " << start << "-" << std::min(end, total_lines) << " of " << total_lines << "):\n"
        << body.str();
    return apply_budget(oss.str(), call_id, token_limit);
}

ToolOutput ReadTools::run_search_code(const std::filesystem::path& search_root,
                                      const JsonValue& args,
                                      const std::string& call_id,
                                      int token_limit) const {
    const JsonValue* qv = args.get("query");
    if (!qv || !qv->is_string() || qv->s.empty()) {
        return {false, "error: empty query", false, {}};
    }
    const std::string& query = qv->s;
    int max_results = 30;
    if (const JsonValue* mv = args.get("max_results"); mv && mv->is_int()) {
        max_results = static_cast<int>(std::clamp<int64_t>(mv->i, 1, 100));
    }

    if (!std::filesystem::exists(search_root)) {
        return {false, "error: search path does not exist", false, {}};
    }

    std::ostringstream oss;
    int found = 0;

    auto scan_file = [&](const std::filesystem::path& fp) {
        if (found >= max_results || is_probably_binary(fp)) return;
        std::error_code ec;
        if (std::filesystem::file_size(fp, ec) > 2 * 1024 * 1024) return;  // skip >2 MiB files
        std::ifstream ifs(fp);
        if (!ifs) return;
        std::string line;
        int64_t lineno = 0;
        const std::string rel = to_rel_posix(fp, workspace_root_);
        while (std::getline(ifs, line)) {
            ++lineno;
            if (line.find(query) != std::string::npos) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.size() > 220) line.resize(220);
                oss << rel << ":" << lineno << ": " << line << "\n";
                if (++found >= max_results) break;
            }
        }
    };

    if (std::filesystem::is_regular_file(search_root)) {
        scan_file(search_root);
    } else {
        std::error_code ec;
        auto it = std::filesystem::recursive_directory_iterator(
            search_root, std::filesystem::directory_options::skip_permission_denied, ec);
        for (; !ec && it != std::filesystem::recursive_directory_iterator() && found < max_results; it.increment(ec)) {
            const auto& entry = *it;
            if (guardrails::link(entry.path())) { it.disable_recursion_pending(); continue; }
            if (entry.is_directory(ec)) {
                if (entry.path().filename() == ".worktrees" || is_ignored_dir(entry.path().filename().string())) {
                    it.disable_recursion_pending();
                }
                continue;
            }
            if (entry.is_regular_file(ec)) {
                scan_file(entry.path());
            }
        }
    }

    if (found == 0) {
        return {true, "No matches for '" + query + "'.", false, {}};
    }
    oss << "(" << found << " matches shown, max_results=" << max_results << ")";
    return apply_budget(oss.str(), call_id, token_limit);
}

ToolOutput ReadTools::run_list_dir(const std::filesystem::path& dir_root,
                                   const JsonValue& args,
                                   const std::string& call_id,
                                   int token_limit) const {
    if (!std::filesystem::exists(dir_root) || !std::filesystem::is_directory(dir_root)) {
        return {false, "error: directory not found: " + to_rel_posix(dir_root, workspace_root_), false, {}};
    }
    int max_depth = 2;
    if (const JsonValue* dv = args.get("depth"); dv && dv->is_int()) {
        max_depth = static_cast<int>(std::clamp<int64_t>(dv->i, 1, 5));
    }

    std::vector<std::string> entries;
    std::error_code ec;
    auto it = std::filesystem::recursive_directory_iterator(
        dir_root, std::filesystem::directory_options::skip_permission_denied, ec);
    for (; !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        const int depth = it.depth() + 1;
        const auto& entry = *it;
        if (guardrails::link(entry.path())) { it.disable_recursion_pending(); continue; }
        const std::string fname = entry.path().filename().string();
        if (entry.is_directory(ec)) {
            if (is_ignored_dir(fname) || depth >= max_depth) {
                it.disable_recursion_pending();
            }
            if (!is_ignored_dir(fname)) {
                entries.push_back(to_rel_posix(entry.path(), workspace_root_) + "/");
            }
        } else if (entry.is_regular_file(ec)) {
            entries.push_back(to_rel_posix(entry.path(), workspace_root_));
        }
    }
    std::sort(entries.begin(), entries.end());

    std::ostringstream oss;
    oss << "DIR " << to_rel_posix(dir_root, workspace_root_) << " (depth=" << max_depth << "):\n";
    for (const auto& e : entries) oss << e << "\n";
    return apply_budget(oss.str(), call_id, token_limit);
}

ToolOutput ReadTools::execute(const ParsedToolCall& call,
                              const JsonValue& parsed_args,
                              const std::filesystem::path& resolved_path,
                              int output_token_limit) const {
    if (call.name == "read_lines") return run_read_lines(resolved_path, parsed_args, call.call_id, output_token_limit);
    if (call.name == "search_code") return run_search_code(resolved_path, parsed_args, call.call_id, output_token_limit);
    if (call.name == "list_dir") return run_list_dir(resolved_path, parsed_args, call.call_id, output_token_limit);
    return {false, "error: tool '" + call.name + "' is not a read-only tool", false, {}};
}

}  // namespace helix
