#include <windows.h>
#include "workspace.hpp"
#include "local_process.hpp"
#include <sstream>
#include <charconv>
#include <algorithm>

namespace local {
using namespace std;
bool archiveType(const fs::path &path) {
    static const set<wstring> types = {L".zip", L".7z",  L".rar", L".tar", L".gz",
                                       L".tgz", L".xz",  L".bz2", L".zst", L".cab",
                                       L".iso", L".jar", L".apk", L".wim", L".nupkg"};
    auto ext = path.extension().wstring();
    CharLowerBuffW(ext.data(), DWORD(ext.size()));
    return types.contains(ext);
}
namespace {
void requireArchive(const fs::path &root, const fs::path &path) {
    if (!archiveType(path) || !helix::guardrails::within(root, path) || !fs::is_regular_file(path))
        throw runtime_error("Choose a local archive in the workspace.");
}
bool safe(const fs::path &p) {
    if (p.empty() || p.has_root_path() || p.native().size() > 1024 || p.native().starts_with(L'@'))
        return false;
    int depth = 0;
    for (auto &c : p)
        if (++depth > 24 || !workspace::validName(c.native()))
            return false;
    return true;
}
} // namespace
Archive list(const fs::path &root, const fs::path &archive) {
    Archive out;
    try {
        requireArchive(root, archive);
        auto exe = sevenZip();
        istringstream input(run(exe, exe.parent_path(),
                                {L"l", L"-slt", L"-ba", L"-sccUTF-8", L"-p-", L"--", archive.native()},
                                8 * 1024 * 1024));
        string line, name;
        bool folder = false, skip = false;
        uint64_t bytes = 0;
        set<wstring> seen;
        auto flush = [&] {
            if (name.empty() || skip)
                return;
            if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name.data(), int(name.size()), nullptr,
                                     0))
                return;
            auto p = wide(name).make_preferred();
            if (!safe(p))
                return;
            fs::path parent;
            for (auto &part : p) {
                auto path = parent / part;
                if (seen.insert(path.native()).second) {
                    if (seen.size() > 10000)
                        throw runtime_error("Archive exceeds the 10,000 entry limit.");
                    out.children[parent.native()].push_back({path != p || folder, part.native(), bytes});
                }
                parent = path;
            }
        };
        while (getline(input, line)) {
            if (line.ends_with('\r'))
                line.pop_back();
            if (line.empty()) {
                flush();
                folder = skip = false;
                name.clear();
                bytes = 0;
            } else if (line.starts_with("Path = "))
                name = line.substr(7);
            else if (line == "Folder = +" || line.starts_with("Attributes = D"))
                folder = true;
            else if (line.starts_with("Size = ")) {
                auto first = line.data() + 7, last = line.data() + line.size();
                auto r = from_chars(first, last, bytes);
                if (r.ec != errc{} || r.ptr != last)
                    skip = true;
            } else if (line == "Encrypted = +" ||
                       (line.starts_with("Symbolic Link = ") && line.size() > 16) ||
                       (line.starts_with("Hard Link = ") && line.size() > 12))
                skip = true;
        }
        flush();
        for (auto &[key, items] : out.children)
            sort(items.begin(), items.end(), [](auto &a, auto &b) {
                return a.folder != b.folder ? a.folder > b.folder : a.name < b.name;
            });
        if (seen.empty())
            out.error = "Empty or unsupported archive.";
    } catch (const exception &e) {
        out.children.clear();
        out.error = e.what();
    }
    return out;
}
string member(const fs::path &root, const fs::path &archive, const wstring &name, uint64_t size) {
    requireArchive(root, archive);
    if (!safe(name) || size > 32 * 1024 * 1024)
        throw runtime_error("Invalid member or size exceeds 32 MiB.");
    auto exe = sevenZip();
    auto data = run(exe, exe.parent_path(),
                    {L"x", L"-so", L"-bd", L"-spd", L"-p-", L"--", archive.native(), name}, size_t(size));
    if (data.size() != size)
        throw runtime_error("Archive changed or entry is ambiguous. Reopen it.");
    return data;
}
} // namespace local
