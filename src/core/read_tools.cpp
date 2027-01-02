#include "helix/guardrails.hpp"
#include "helix/read_tools.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <limits>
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
                                     const std::string& /*call_id*/,
                                     int token_limit) const {
    if (!std::filesystem::exists(file_path) || !std::filesystem::is_regular_file(file_path)) {
        return {false, "error: file not found: " + to_rel_posix(file_path, workspace_root_), false, {}};
    }
    if (is_probably_binary(file_path)) {
        return {false, "error: refusing to read binary file: " + to_rel_posix(file_path, workspace_root_), false, {}};
    }

    std::ifstream in(file_path, std::ios::binary);
    if (!in) return {false, "error: cannot open file", false, {}};
    const auto number = [&](const char* key, int64_t fallback) {
        const auto* v = args.get(key);
        return v && v->is_int() ? v->i : fallback;
    };
    const auto continuation = [](char c) { return (static_cast<unsigned char>(c) & 0xc0) == 0x80; };
    const auto* mode = args.get("mode");
    const auto incomplete = [&](std::string_view text) {
        if (text.empty()) return false;
        size_t i = text.size() - 1;
        while (i && continuation(text[i])) --i;
        const auto lead = static_cast<unsigned char>(text[i]);
        const size_t width = lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : lead >= 0xc0 ? 2 : 1;
        return text.size() - i < width;
    };
    const auto* path = args.get("path");
    const auto name = path && path->s.size() <= 60 ? " " + path->s : std::string{};
    // Reserve room for metadata so the continuation cursor is never clipped.
    const size_t budget = static_cast<size_t>(std::clamp(token_limit, 128, 65536)) * 7 / 2 - 192;
    if (mode && mode->s == "tail") {
        in.seekg(0, std::ios::end);
        const int64_t size = in.tellg();
        const int64_t end = number("before", size);
        if (end < 0 || end > size)
            return {false, "error: tail cursor outside file, retry from EOF", false, {}};

        // Freeze the end for this call. One reverse window suffices even for a
        // multi-gigabyte unterminated line. Look behind for the first delimiter.
        const int64_t base = std::max<int64_t>(0, end - static_cast<int64_t>(budget) - 1);
        std::string buf(static_cast<size_t>(end - base + (end < size)), '\0');
        in.seekg(base);
        if (!in.read(buf.data(), static_cast<std::streamsize>(buf.size())))
            return {false, "error: file changed during tail, retry", false, {}};
        if (end < size) {
            if (continuation(buf.back())) return {false, "error: before splits UTF-8", false, {}};
            buf.pop_back();
        }
        if (incomplete(buf)) return {false, "error: incomplete UTF-8 at file end, retry", false, {}};
        const int64_t bytes = number("bytes", 0);
        const size_t floor = buf.size() > budget ? 1 : 0;
        size_t pos = floor;
        bool clipped = false;
        if (bytes > 0) {
            const int64_t wanted = std::min(bytes, end);
            clipped = wanted > static_cast<int64_t>(budget);
            pos = buf.size() - std::min(budget, static_cast<size_t>(wanted));
        } else {
            auto remaining = number("lines", 20);
            size_t i = buf.size();
            if (i && buf[i - 1] == '\n') --i;
            while (i && remaining) {
                if (buf[--i] == '\n' && --remaining == 0) pos = i + 1;
            }
            clipped = remaining && floor;
        }
        const size_t initial = pos;
        while (pos < buf.size() && continuation(buf[pos])) ++pos;
        if (pos && pos == buf.size())
            return {false, "error: tail contains no complete character, request more bytes", false, {}};
        const int64_t begin = base + static_cast<int64_t>(pos);
        const char* reason = clipped ? "budget" : pos != initial ? "utf8_boundary" : "none";
        std::ostringstream header;
        header << "TAIL" << name << " bytes=[" << begin << "," << end << ") size=" << size
               << " eof=" << (end == size ? "true" : "false") << " truncated=" << reason
               << " before=" << begin << "\n";
        return {true, header.str() + buf.substr(pos), clipped || pos != initial, {}};
    }

    const bool outline = mode && mode->s == "outline";
    const auto start = number("start", 1);
    const auto end = number("end", INT64_MAX);
    const auto skip = number("skip_bytes", 0);
    int64_t line = 1;
    auto discard_line = [&] { in.ignore(std::numeric_limits<std::streamsize>::max(), '\n'); };
    while (line < start && in.peek() != EOF) {
        discard_line();
        ++line;
    }
    std::string body;
    std::string reason = "none";
    int count = 0;
    int64_t next_skip = 0;
    std::vector<char> buffer(budget + 6);
    while (line <= end && in.peek() != EOF) {
        if (count == 200) { reason = "line_limit"; break; }
        const int64_t offset = line == start ? skip : 0;
        if (offset) {
            for (int64_t left = offset; left > 0;) {
                const auto n = std::min<int64_t>(left, buffer.size());
                in.read(buffer.data(), n);
                if (!in || std::string_view(buffer.data(), n).find('\n') != std::string_view::npos)
                    return {false, "error: skip_bytes exceeds line", false, {}};
                left -= n;
            }
            if (in.peek() == EOF || continuation(static_cast<char>(in.peek())))
                return {false, "error: invalid skip_bytes", false, {}};
        }
        in.getline(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        if (in.bad()) return {false, "error: file read failed", false, {}};
        const bool more = in.fail() && !in.eof();
        const size_t length = static_cast<size_t>(in.gcount()) - (more || in.eof() ? 0 : 1);
        if (more) in.clear();
        std::string_view text(buffer.data(), length);
        if (in.eof() && incomplete(text))
            return {false, "error: incomplete UTF-8 at file end, retry", false, {}};
        if (!more && text.ends_with('\r')) text.remove_suffix(1);
        if (outline && !offset && !is_outline_line(text)) {
            if (more) discard_line();
            ++line;
            continue;
        }
        const std::string label = "L" + std::to_string(line) + ": ";
        if (body.size() + label.size() + 5 > budget) { reason = "budget"; break; }
        size_t n = std::min(text.size(), budget - body.size() - label.size() - 1);
        while (n && n < text.size() && continuation(text[n])) --n;
        if (!n && !text.empty()) return {false, "error: invalid UTF-8", false, {}};
        body += label;
        body.append(text.substr(0, n));
        body += '\n';
        ++count;
        if (n < text.size()) {
            next_skip = offset + static_cast<int64_t>(n);
            reason = "budget";
            break;
        }
        ++line;
    }
    if (in.bad()) return {false, "error: file read failed", false, {}};
    const bool eof = reason == "none" && in.peek() == EOF;
    std::ostringstream header;
    header << (outline ? "OUTLINE" : "FILE") << name << " count=" << count
           << " eof=" << (eof ? "true" : "false") << " truncated=" << reason;
    if (!eof) header << " next_start=" << line << " skip_bytes=" << next_skip;
    header << "\n";
    return {true, header.str() + body, reason != "none", {}};
}

ToolOutput ReadTools::run_search_code(const std::filesystem::path& search_root,
                                      const JsonValue& args,
                                      const std::string& call_id,
                                      int token_limit, const SearchRanker& rank) const {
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
    std::vector<std::string> hits;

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
                hits.push_back(rel + ":" + std::to_string(lineno) + ": " + line);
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
    if (rank && hits.size() > 1) rank(hits);
    for (const auto& hit : hits) oss << hit << "\n";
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
                              int output_token_limit, const SearchRanker& rank) const {
    if (call.name == "read_lines") return run_read_lines(resolved_path, parsed_args, call.call_id, output_token_limit);
    if (call.name == "search_code") return run_search_code(resolved_path, parsed_args, call.call_id, output_token_limit, rank);
    if (call.name == "list_dir") return run_list_dir(resolved_path, parsed_args, call.call_id, output_token_limit);
    return {false, "error: tool '" + call.name + "' is not a read-only tool", false, {}};
}

}  // namespace helix
