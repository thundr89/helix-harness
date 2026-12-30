#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace helix {

using TransactionId = uint64_t;

/// Computes a deterministic 64-char lowercase hex SHA-256 hash of `data`.
std::string sha256_hex(std::string_view data);

struct FileSnapshotEntry {
    std::filesystem::path path;
    bool existed_before = false;
    std::string original_bytes;
    std::string original_hash;
    std::string written_hash;
};

struct RollbackConflict {
    std::filesystem::path path;
    std::string reason;
    std::string expected_hash;
    std::string actual_hash;
};

struct RollbackReport {
    TransactionId tx_id = 0;
    int restored_files = 0;
    std::vector<RollbackConflict> conflicts;
    bool ok() const { return conflicts.empty(); }
};

/// Transactional, conflict-aware snapshot & atomic file writer.
/// Works identically on Git-tracked, modified, and untracked files.
class SnapshotManager {
public:
    TransactionId begin_transaction(std::string label);

    /// Atomically writes `new_content` to `path` under transaction `tx_id`.
    /// If `expected_pre_hash` is non-empty, verifies the file on disk has not changed before writing.
    /// Captures the original bytes/hash the first time `path` is touched within `tx_id`.
    bool record_and_write_atomic(TransactionId tx_id,
                                 const std::filesystem::path& path,
                                 const std::string& new_content,
                                 const std::string& expected_pre_hash,
                                 std::string& err);

    /// Rolls back all non-conflicting files in `tx_id` in reverse order.
    /// If any file was modified externally after the agent wrote it, preserves the external edit
    /// and reports it in `report.conflicts`.
    bool rollback_transaction(TransactionId tx_id, RollbackReport& report, std::string& err);

    /// Rolls back the most recent non-empty transaction.
    bool rollback_last(RollbackReport& report, std::string& err);

    bool has_transactions() const;
    size_t transaction_count() const { return transactions_.size(); }

    /// Computes SHA-256 of a file currently on disk; returns false if missing/unreadable.
    static bool hash_file_on_disk(const std::filesystem::path& path, std::string& out_hash, std::string& out_bytes);

private:
    struct Transaction {
        TransactionId id = 0;
        std::string label;
        std::vector<FileSnapshotEntry> entries;
        bool rolled_back = false;
    };

    static bool atomic_write_file(const std::filesystem::path& path, const std::string& content, std::string& err);

    TransactionId next_tx_id_ = 1;
    std::vector<Transaction> transactions_;
};

}  // namespace helix
