#include "helix/guardrails.hpp"
#include "helix/edit_tools.hpp"

#include <algorithm>
#include <sstream>

namespace helix {

namespace {

std::string to_rel_posix(const std::filesystem::path& p, const std::filesystem::path& root) {
    std::error_code ec;
    auto rel = std::filesystem::relative(p, root, ec);
    return ec ? p.generic_string() : rel.generic_string();
}

int count_lines(std::string_view s) {
    if (s.empty()) return 0;
    int n = 1;
    for (char c : s) {
        if (c == '\n') ++n;
    }
    return n;
}

int line_number_at(std::string_view s, size_t offset) {
    int line = 1;
    const size_t lim = std::min(offset, s.size());
    for (size_t i = 0; i < lim; ++i) {
        if (s[i] == '\n') ++line;
    }
    return line;
}

}  // namespace

EditTools::EditTools(std::filesystem::path workspace_root, SnapshotManager& snapshots)
    : workspace_root_(std::move(workspace_root)), snapshots_(snapshots) {}

ToolOutput EditTools::execute_edit_block(TransactionId tx_id,
                                         const JsonValue& parsed_args,
                                         const std::filesystem::path& resolved_path,
                                         int output_token_limit) const {
    if (!guardrails::writable(workspace_root_, resolved_path))
        return {false, "Guardrails: read-only path", false, {}};
    const JsonValue* tv = parsed_args.get("target");
    const JsonValue* rv = parsed_args.get("replacement");
    if (!tv || !tv->is_string() || tv->s.empty() || !rv || !rv->is_string()) {
        return {false, "error: edit_block requires non-empty 'target' and string 'replacement'", false, {}};
    }

    std::string pre_hash, content;
    if (!SnapshotManager::hash_file_on_disk(resolved_path, pre_hash, content)) {
        return {false, "error: file not found or unreadable: " + to_rel_posix(resolved_path, workspace_root_), false, {}};
    }

    const std::string& target = tv->s;
    const std::string& replacement = rv->s;

    // Require exactly one unambiguous match
    size_t first_pos = content.find(target);
    if (first_pos == std::string::npos) {
        return {false, "error: target block not found in " + to_rel_posix(resolved_path, workspace_root_), false, {}};
    }

    int match_count = 1;
    size_t search_from = first_pos + target.size();
    while (true) {
        const size_t next = content.find(target, search_from);
        if (next == std::string::npos) break;
        ++match_count;
        search_from = next + target.size();
    }
    if (match_count > 1) {
        return {false,
                "error: target block is ambiguous (matched " + std::to_string(match_count) +
                    " times in " + to_rel_posix(resolved_path, workspace_root_) +
                    "); provide more surrounding lines",
                false,
                {}};
    }

    const int start_line = line_number_at(content, first_pos);
    const int old_lines = count_lines(target);
    const int new_lines = count_lines(replacement);

    std::string updated;
    updated.reserve(content.size() - target.size() + replacement.size());
    updated.append(content, 0, first_pos);
    updated.append(replacement);
    updated.append(content, first_pos + target.size(), std::string::npos);

    std::string werr;
    if (!snapshots_.record_and_write_atomic(tx_id, resolved_path, updated, pre_hash, werr)) {
        return {false, "error: atomic write failed: " + werr, false, {}};
    }

    std::ostringstream oss;
    oss << "EDITED " << to_rel_posix(resolved_path, workspace_root_)
        << " (tx=" << tx_id
        << ", line=" << start_line
        << ", -" << old_lines << "/+" << new_lines << " lines)";

    std::string msg = oss.str();
    const size_t byte_limit = static_cast<size_t>(std::max(128, output_token_limit)) * 7 / 2;
    if (msg.size() > byte_limit) {
        msg.resize(byte_limit);
        return {true, msg, true, {}};
    }
    return {true, msg, false, {}};
}

}  // namespace helix
