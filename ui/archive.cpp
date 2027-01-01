#include <windows.h>
#include "workspace.hpp"
#include "local_process.hpp"
#include <sstream>
#include "seven_reader.hpp"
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
        seven::Reader reader(archive);
        set<wstring> seen;
        reader.each([&](UInt32, const fs::path &p, bool folder, uint64_t bytes) {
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
        });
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
    seven::Reader reader(archive);
    seven::Extract callback;
    callback.index=reader.count;
    callback.out.limit=size_t(size);
    reader.each([&](UInt32 i,const fs::path &path,bool folder,uint64_t bytes){
        if(path.native()!=name)return;
        if(folder || bytes!=size || callback.index!=reader.count)
            throw runtime_error("Ambiguous or changed archive member.");
        callback.index=i;
    });
    if(callback.index==reader.count)throw runtime_error("Missing archive member.");
    seven::check(reader.arc->Extract(&callback.index,1,0,&callback));
    if(!callback.ok)throw runtime_error("Archive extraction failed.");
    auto data=move(callback.out.data);
    if (data.size() != size)
        throw runtime_error("Archive changed or entry is ambiguous. Reopen it.");
    return data;
}
} // namespace local
