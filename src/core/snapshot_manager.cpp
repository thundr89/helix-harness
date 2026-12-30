#include "helix/guardrails.hpp"
#include "helix/snapshot_manager.hpp"

#include <array>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace helix {

namespace {

inline uint32_t rotr(uint32_t x, uint32_t n) { return (x >> n) | (x << (32 - n)); }

constexpr std::array<uint32_t, 64> kSha256K = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

std::atomic<uint64_t> g_tmp_seq{1};

}  // namespace

std::string sha256_hex(std::string_view data) {
    uint32_t h[8] = {
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
    };

    const uint64_t bit_len = static_cast<uint64_t>(data.size()) * 8ULL;
    const size_t rem = data.size() % 64;
    const size_t pad_len = (rem < 56) ? (56 - rem) : (120 - rem);
    std::vector<uint8_t> buf;
    buf.reserve(data.size() + pad_len + 8);
    buf.insert(buf.end(), reinterpret_cast<const uint8_t*>(data.data()),
               reinterpret_cast<const uint8_t*>(data.data()) + data.size());
    buf.push_back(0x80);
    buf.insert(buf.end(), pad_len - 1, 0x00);
    for (int i = 7; i >= 0; --i) {
        buf.push_back(static_cast<uint8_t>((bit_len >> (i * 8)) & 0xFF));
    }

    uint32_t w[64];
    for (size_t off = 0; off < buf.size(); off += 64) {
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<uint32_t>(buf[off + i * 4]) << 24) |
                   (static_cast<uint32_t>(buf[off + i * 4 + 1]) << 16) |
                   (static_cast<uint32_t>(buf[off + i * 4 + 2]) << 8) |
                   (static_cast<uint32_t>(buf[off + i * 4 + 3]));
        }
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const uint32_t ch = (e & f) ^ ((~e) & g);
            const uint32_t t1 = hh + S1 + ch + kSha256K[static_cast<size_t>(i)] + w[i];
            const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t t2 = S0 + maj;
            hh = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }

    char hex[65];
    for (int i = 0; i < 8; ++i) {
        std::snprintf(hex + i * 8, 9, "%08x", h[i]);
    }
    hex[64] = '\0';
    return std::string(hex, 64);
}

bool SnapshotManager::hash_file_on_disk(const std::filesystem::path& path,
                                        std::string& out_hash,
                                        std::string& out_bytes) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) || !std::filesystem::is_regular_file(path, ec)) {
        return false;
    }
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return false;
    std::ostringstream oss;
    oss << ifs.rdbuf();
    if (ifs.bad()) return false;
    out_bytes = oss.str();
    out_hash = sha256_hex(out_bytes);
    return true;
}

bool SnapshotManager::atomic_write_file(const std::filesystem::path& path,
                                        const std::string& content,
                                        std::string& err) {
    std::error_code ec;
    if (!guardrails::writable(path.parent_path(), path)) {
        err = "Guardrails: write denied";
        return false;
    }
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            err = "cannot create parent directory: " + ec.message();
            return false;
        }
    }

    const uint64_t seq = g_tmp_seq.fetch_add(1, std::memory_order_relaxed);
    const std::filesystem::path tmp =
        path.parent_path() / ("." + path.filename().string() + ".helix_tmp." + std::to_string(seq));

#ifdef _WIN32
    HANDLE file = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) { err = "cannot create exclusive temporary file"; return false; }
    DWORD written = 0;
    bool ok = content.size() <= MAXDWORD &&
        WriteFile(file, content.data(), static_cast<DWORD>(content.size()), &written, nullptr) &&
        written == content.size();
    CloseHandle(file);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        err = "failed writing temporary file";
        return false;
    }
#else
    {
        std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            err = "cannot open temp file for atomic write: " + tmp.generic_string();
            return false;
        }
        if (!content.empty()) {
            ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
        }
        ofs.flush();
        if (!ofs.good()) {
            ofs.close();
            std::filesystem::remove(tmp, ec);
            err = "failed writing temp file: " + tmp.generic_string();
            return false;
        }
    }
#endif

#ifdef _WIN32
    const std::wstring wtmp = tmp.wstring();
    const std::wstring wdst = path.wstring();
    if (!MoveFileExW(wtmp.c_str(), wdst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const DWORD code = GetLastError();
        std::filesystem::remove(tmp, ec);
        err = "MoveFileExW failed (win32 error " + std::to_string(code) + ")";
        return false;
    }
    return true;
#else
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        err = "atomic rename failed: " + ec.message();
        return false;
    }
    return true;
#endif
}

TransactionId SnapshotManager::begin_transaction(std::string label) {
    Transaction tx;
    tx.id = next_tx_id_++;
    tx.label = std::move(label);
    transactions_.push_back(std::move(tx));
    return transactions_.back().id;
}

bool SnapshotManager::record_and_write_atomic(TransactionId tx_id,
                                              const std::filesystem::path& path,
                                              const std::string& new_content,
                                              const std::string& expected_pre_hash,
                                              std::string& err) {
    Transaction* tx = nullptr;
    for (auto& t : transactions_) {
        if (t.id == tx_id && !t.rolled_back) {
            tx = &t;
            break;
        }
    }
    if (!tx) {
        err = "invalid or rolled-back transaction id " + std::to_string(tx_id);
        return false;
    }

    std::string cur_hash, cur_bytes;
    const bool exists = hash_file_on_disk(path, cur_hash, cur_bytes);
    if (!expected_pre_hash.empty()) {
        if (!exists || cur_hash != expected_pre_hash) {
            err = "file changed on disk before write (pre-write hash mismatch)";
            return false;
        }
    }

    const std::string new_hash = sha256_hex(new_content);
    if (!atomic_write_file(path, new_content, err)) {
        return false;
    }

    // If this file was already modified in this transaction, preserve the original snapshot
    // and update only the latest written_hash.
    for (auto& e : tx->entries) {
        if (e.path == path) {
            e.written_hash = new_hash;
            return true;
        }
    }

    FileSnapshotEntry entry;
    entry.path = path;
    entry.existed_before = exists;
    if (exists) {
        entry.original_bytes = std::move(cur_bytes);
        entry.original_hash = std::move(cur_hash);
    }
    entry.written_hash = new_hash;
    tx->entries.push_back(std::move(entry));
    return true;
}

bool SnapshotManager::rollback_transaction(TransactionId tx_id, RollbackReport& report, std::string& err) {
    report = RollbackReport{};
    report.tx_id = tx_id;

    Transaction* tx = nullptr;
    for (auto& t : transactions_) {
        if (t.id == tx_id) {
            tx = &t;
            break;
        }
    }
    if (!tx) {
        err = "transaction not found: " + std::to_string(tx_id);
        return false;
    }
    if (tx->rolled_back) {
        err = "transaction already rolled back: " + std::to_string(tx_id);
        return false;
    }

    // Roll back in reverse order; preserve any file modified externally since the agent wrote it.
    for (auto it = tx->entries.rbegin(); it != tx->entries.rend(); ++it) {
        const FileSnapshotEntry& e = *it;
        if (!guardrails::writable(e.path.parent_path(), e.path)) {
            report.conflicts.push_back({e.path, "Guardrails: restore denied", e.written_hash, {}});
            continue;
        }
        std::string cur_hash, cur_bytes;
        const bool exists_now = hash_file_on_disk(e.path, cur_hash, cur_bytes);

        if (!exists_now) {
            report.conflicts.push_back(RollbackConflict{
                e.path,
                "file was deleted or moved externally after agent edit; skipping restore to avoid clobbering external state",
                e.written_hash,
                "<missing>",
            });
            continue;
        }
        if (cur_hash != e.written_hash) {
            report.conflicts.push_back(RollbackConflict{
                e.path,
                "file was modified externally after agent edit; preserving external changes",
                e.written_hash,
                cur_hash,
            });
            continue;
        }

        if (e.existed_before) {
            std::string werr;
            if (!atomic_write_file(e.path, e.original_bytes, werr)) {
                report.conflicts.push_back(RollbackConflict{
                    e.path,
                    "atomic restore failed: " + werr,
                    e.written_hash,
                    cur_hash,
                });
                continue;
            }
            ++report.restored_files;
        } else {
            std::error_code ec;
            if (!std::filesystem::remove(e.path, ec) || ec) {
                report.conflicts.push_back(RollbackConflict{
                    e.path,
                    "failed to remove agent-created file: " + ec.message(),
                    e.written_hash,
                    cur_hash,
                });
                continue;
            }
            ++report.restored_files;
        }
    }

    if (report.conflicts.empty()) {
        tx->rolled_back = true;
    }
    return true;
}

bool SnapshotManager::rollback_last(RollbackReport& report, std::string& err) {
    for (auto it = transactions_.rbegin(); it != transactions_.rend(); ++it) {
        if (!it->rolled_back && !it->entries.empty()) {
            return rollback_transaction(it->id, report, err);
        }
    }
    err = "no active transaction to roll back";
    return false;
}

bool SnapshotManager::has_transactions() const {
    for (const auto& t : transactions_) {
        if (!t.rolled_back && !t.entries.empty()) return true;
    }
    return false;
}

}  // namespace helix
