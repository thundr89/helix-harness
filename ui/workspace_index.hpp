#pragma once
#include <windows.h>
#include <winsqlite/winsqlite3.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

// WS-02: cross-workspace discovery and cheap index reads for the chat sidebar.
// Mirrors the on-disk layout created by workspace::historyDir and
// helix::history::Store. Read-only, never throws, never writes: a damaged or
// missing index degrades to a folder scan instead of breaking the sidebar.
namespace helix::workspaces {
namespace fs = std::filesystem;
using std::string;
using std::vector;

struct Workspace {
    fs::path root;    // project folder; may be missing on disk
    fs::path history; // folder holding history-v2 (storage\workspaces\<n>, or storage for the Helix home)
};

struct ChatRow {
    string id, title;
    int64_t modified = 0; // last activity in UTC milliseconds (0 for legacy turns)
    int64_t position = 0; // creation order, used as a tiebreak
};

// Mirrors helix::history::validId (kept separate to avoid pulling the
// message types of history.hpp into every sidebar translation unit).
inline bool validId(const string &s) {
    return s.size() == 32 && s.find_first_not_of("0123456789abcdef") == string::npos;
}

// Mirrors helix::history::excerpt: cut at 160 bytes without splitting UTF-8.
inline string excerpt(const string &s, size_t limit) {
    auto n = std::min(limit, s.size());
    while (n && n < s.size() && (static_cast<unsigned char>(s[n]) & 192) == 128) --n;
    return s.substr(0, n);
}

// root.txt holds the workspace root as raw UTF-8 bytes, exactly as
// workspace::historyDir writes it.
inline fs::path readRootText(const fs::path &file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return {};
    string text;
    std::getline(in, text);
    if (text.empty()) return {};
    return fs::path(std::u8string_view(reinterpret_cast<const char8_t *>(text.data()), text.size()));
}

inline void openRead(sqlite3 *&db, const fs::path &path) {
    auto name = path.u8string();
    if (sqlite3_open_v2(reinterpret_cast<const char *>(name.c_str()), &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        sqlite3_close(db);
        db = nullptr;
        return;
    }
    sqlite3_busy_timeout(db, 2000);
}

// Every workspace Helix knows about: the Helix home itself (its history lives
// directly in the storage folder) plus every storage\workspaces\<n> slot.
// Entries whose root folder vanished are still listed — the history survives
// and the sidebar marks them as unavailable instead of losing the chats.
inline vector<Workspace> list(const fs::path &storage, const fs::path &home) {
    vector<Workspace> out;
    std::error_code ec;
    if (storage.empty() || home.empty())
        return out;
    if (fs::is_directory(storage / "history-v2", ec))
        out.push_back({home, storage});
    for (const auto &slot : fs::directory_iterator(storage / "workspaces", ec)) {
        if (!slot.is_directory(ec))
            continue;
        auto root = readRootText(slot.path() / "root.txt");
        if (root.empty() || !root.is_absolute())
            continue;
        out.push_back({root, slot.path()});
    }
    std::sort(out.begin(), out.end(), [](const Workspace &a, const Workspace &b) { return a.root < b.root; });
    return out;
}

// One workspace's chat titles and last-activity times. Prefers the rebuildable
// index.sqlite the Store maintains; falls back to a minimal scan of the
// conversation folders when the index is missing or damaged.
inline vector<ChatRow> readIndex(const fs::path &history) {
    vector<ChatRow> rows;
    std::error_code ec;
    const auto dir = history / "history-v2";
    if (!fs::is_directory(dir, ec))
        return rows;
    {
        sqlite3 *db = nullptr;
        openRead(db, dir / "index.sqlite");
        if (db) {
            sqlite3_stmt *stmt = nullptr;
            if (sqlite3_prepare_v2(db, "SELECT id,title,modified,position FROM chats ORDER BY position", -1, &stmt, nullptr) == SQLITE_OK) {
                while (sqlite3_step(stmt) == SQLITE_ROW) {
                    auto id = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0));
                    auto title = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 1));
                    if (!id || !validId({id, size_t(sqlite3_column_bytes(stmt, 0))}))
                        continue;
                    rows.push_back({id, title ? title : "", sqlite3_column_int64(stmt, 2), sqlite3_column_int64(stmt, 3)});
                }
            }
            sqlite3_finalize(stmt);
            sqlite3_close(db);
        }
        if (!rows.empty())
            return rows;
    }
    // Fallback: scan the conversation directories and read only the indexed
    // fields. A single broken chat is skipped, not fatal.
    for (const auto &entry : fs::directory_iterator(dir, ec)) {
        auto id = entry.path().filename().string();
        if (!validId(id) || !entry.is_directory(ec))
            continue;
        sqlite3 *db = nullptr;
        openRead(db, dir / id / "chat.sqlite");
        if (!db)
            continue;
        ChatRow row;
        row.id = id;
        sqlite3_stmt *stmt = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT coalesce(max(max(started,finished)),0) FROM turns", -1, &stmt, nullptr) == SQLITE_OK &&
            sqlite3_step(stmt) == SQLITE_ROW)
            row.modified = sqlite3_column_int64(stmt, 0);
        sqlite3_finalize(stmt);
        if (sqlite3_prepare_v2(db, "SELECT position FROM chat", -1, &stmt, nullptr) == SQLITE_OK &&
            sqlite3_step(stmt) == SQLITE_ROW)
            row.position = sqlite3_column_int64(stmt, 0);
        sqlite3_finalize(stmt);
        if (sqlite3_prepare_v2(db,
                "SELECT body FROM turns t JOIN messages m ON m.turn=t.id AND m.role='user' "
                "ORDER BY t.seq LIMIT 1", -1, &stmt, nullptr) == SQLITE_OK &&
            sqlite3_step(stmt) == SQLITE_ROW) {
            const char *body = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0));
            if (body)
                row.title = excerpt({body, size_t(sqlite3_column_bytes(stmt, 0))}, 160);
        }
        sqlite3_finalize(stmt);
        sqlite3_close(db);
        rows.push_back(std::move(row));
    }
    // Directory order is arbitrary; keep the same creation order as the index.
    std::sort(rows.begin(), rows.end(), [](const ChatRow &a, const ChatRow &b) { return a.position < b.position; });
    return rows;
}
} // namespace helix::workspaces