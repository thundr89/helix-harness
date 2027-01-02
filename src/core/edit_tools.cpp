#include "helix/guardrails.hpp"
#include "helix/change_review.hpp"
#include "helix/edit_tools.hpp"

#include <algorithm>
#include <git2.h>


namespace helix {

namespace {

std::string to_rel_posix(const std::filesystem::path& p, const std::filesystem::path& root) {
    std::error_code ec;
    auto rel = std::filesystem::relative(p, root, ec);
    const auto text = (ec ? p : rel).generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

struct EditDiff {
    int removed = 0, added = 0;
    bool clipped = false;
    std::string body;
    void append(std::string_view text) {
        if (clipped || body.size() + text.size() > 8192) { clipped = true; return; }
        body.append(text);
    }
};

// Compare the full file so inline substitutions, trailing newlines and
// unchanged context in the matched block get the same treatment as git diff.
int collect_line(const git_diff_delta*, const git_diff_hunk* hunk, const git_diff_line* line, void* data) {
    auto& diff = *static_cast<EditDiff*>(data);
    if (line->origin != '+' && line->origin != '-') return 0;
    if (line->origin == '+') ++diff.added;
    else ++diff.removed;
    if (diff.removed + diff.added > 80) diff.clipped = true;
    if (diff.clipped) return 0;
    try {
        if (diff.body.empty() || (line->origin == '-' && line->old_lineno == hunk->old_start) ||
            (line->origin == '+' && !hunk->old_lines && line->new_lineno == hunk->new_start)) {
            diff.append("@@ -" + std::to_string(hunk->old_start) + "," + std::to_string(hunk->old_lines) +
                        " +" + std::to_string(hunk->new_start) + "," + std::to_string(hunk->new_lines) + " @@\n");
        }
        std::string_view value(line->content, line->content_len);
        if (value.size() > 8192) { diff.clipped = true; return 0; }
        std::string row(1, line->origin);
        // The CLI's text-mode stdout expands LF to CRLF itself.
        if (value.ends_with("\r\n")) {
            row += value.substr(0, value.size() - 2);
            row += '\n';
        } else row += value;
        if (!row.ends_with('\n')) row += "\n\\ No newline at end of file\n";
        diff.append(row);
    } catch (...) { return -1; }
    return 0;
}

bool compare_text(const std::string& before, const std::string& after, EditDiff& diff) {
    if (git_libgit2_init() < 0) return false;
    git_diff_options options = GIT_DIFF_OPTIONS_INIT;
    options.context_lines = 0;
    options.flags = GIT_DIFF_FORCE_TEXT;
    const int rc = git_diff_buffers(before.data(), before.size(), nullptr,
                                    after.data(), after.size(), nullptr, &options,
                                    nullptr, nullptr, nullptr, collect_line, &diff);
    git_libgit2_shutdown();
    return rc == 0;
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
                                         int output_token_limit,
                                         bool enable_review) const {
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
    if (target == replacement) return {true, "No changes: identical replacement", false, {}};

    std::string updated;
    updated.reserve(content.size() - target.size() + replacement.size());
    updated.append(content, 0, first_pos);
    updated.append(replacement);
    updated.append(content, first_pos + target.size(), std::string::npos);

    EditDiff diff;
    const bool compared = compare_text(content, updated, diff);
    std::string werr;
    if (!snapshots_.record_and_write_atomic(tx_id, resolved_path, updated, pre_hash, werr)) {
        return {false, "error: atomic write failed: " + werr, false, {}};
    }

    const auto path = to_rel_posix(resolved_path, workspace_root_);
    std::string msg = "EDITED " + path + " (tx=" + std::to_string(tx_id) +
                      ", line=" + std::to_string(start_line) + ")";
    std::string report = "\n\n**Edited** " + path;
    if (compared) {
        const auto counts = " (-" + std::to_string(diff.removed) + ") (+" + std::to_string(diff.added) + ")";
        msg += counts;
        report += counts;
        // A longer fence protects Markdown even when the edited file contains code blocks.
        std::string fence = "```";
        size_t run = 0;
        for (char c : diff.body) {
            run = c == '`' ? run + 1 : 0;
            if (run == fence.size()) fence += '`';
        }
        report += "\n\n" + fence + "diff\n" + diff.body;
        if (diff.clipped) report += "...\n";
        report += fence + "\n\n";
    } else {
        report += " (line " + std::to_string(start_line) + ", diff unavailable)\n\n";
    }
    std::string review_status;
    if (enable_review) {
        const auto review = review_edit_change(path, target, replacement, start_line);
        if (!review.summary.empty()) {
            msg += review.summary;
            review_status = std::to_string(review.findings.size()) +
                            (review.findings.size() == 1 ? " item to verify" : " items to verify");
        } else {
            review_status = "clean";
        }
    }
    const size_t byte_limit = static_cast<size_t>(std::max(128, output_token_limit)) * 7 / 2;
    const bool truncated = msg.size() > byte_limit;
    if (truncated) msg.resize(byte_limit);
    return {true, std::move(msg), truncated, {}, std::move(report), std::move(review_status)};
}

}  // namespace helix
