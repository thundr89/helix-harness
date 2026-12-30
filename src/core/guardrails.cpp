#include "helix/guardrails.hpp"
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#endif

namespace helix::guardrails {
namespace {
bool under(const fs::path &base, const fs::path &p) {
    if (base.empty())
        return false;
    auto i = p.begin();
    for (const auto &part : base) {
        if (part.empty())
            continue;
        if (i == p.end())
            return false;
#ifdef _WIN32
        if (CompareStringOrdinal(part.c_str(), -1, i->c_str(), -1, TRUE) != CSTR_EQUAL)
            return false;
#else
        if (*i != part)
            return false;
#endif
        ++i;
    }
    return true;
}

// Reject device paths, streams, ambiguous Win32 names and redirections, including dangling links.
// Resolve the existing ancestor to its long, final DOS path before comparing protected roots.
fs::path resolve(fs::path p) {
    if (!p.is_absolute())
        return {};
    p.make_preferred();
#ifdef _WIN32
    if (p.root_name().native().size() != 2 || p.native().find(L'\0') != p.native().npos)
        return {};
#endif
    fs::path current = p.root_path(), tail;
    for (const auto &part : p.relative_path()) {
        if (part.empty() || part == ".")
            continue;
        if (part == "..")
            return {};
#ifdef _WIN32
        auto s = part.native();
        if (s.back() == L'.' || s.back() == L' ' || s.find_first_of(L":*?\"<>|") != s.npos)
            return {};
        auto stem = s.substr(0, s.find(L'.'));
        while (!stem.empty() && stem.back() == L' ')
            stem.pop_back();
        CharUpperBuffW(stem.data(), static_cast<DWORD>(stem.size()));
        if (stem == L"CON" || stem == L"PRN" || stem == L"AUX" || stem == L"NUL" || stem == L"CONIN$" ||
            stem == L"CONOUT$" ||
            (stem.size() == 4 && (stem.starts_with(L"COM") || stem.starts_with(L"LPT")) &&
             std::wstring_view(L"0123456789\u00b9\u00b2\u00b3").find(stem.back()) != std::wstring_view::npos))
            return {};
        if (tail.empty()) {
            DWORD attr = GetFileAttributesW((current / part).c_str());
            if (attr == INVALID_FILE_ATTRIBUTES) {
                if (GetLastError() != ERROR_FILE_NOT_FOUND)
                    return {};
            } else {
                if (attr & FILE_ATTRIBUTE_REPARSE_POINT)
                    return {};
                current /= part;
                continue;
            }
        }
        tail /= part;
#else
        current /= part;
        if (link(current))
            return {};
#endif
    }
#ifdef _WIN32
    HANDLE h = CreateFileW(current.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return {};
    std::wstring name(32768, L'\0');
    DWORD n = GetFinalPathNameByHandleW(h, name.data(), static_cast<DWORD>(name.size()), 0);
    CloseHandle(h);
    if (!n || n >= name.size() || !name.starts_with(L"\\\\?\\") || name[5] != L':')
        return {};
    current = name.substr(4, n - 4);
#endif
    return tail.empty() ? current : current / tail;
}
#ifdef _WIN32
struct Policy {
    std::vector<fs::path> system, personal;
    bool valid = true;
    Policy() {
        auto add = [&](auto &list, REFKNOWNFOLDERID id) {
            PWSTR raw = nullptr;
            if (FAILED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &raw))) {
                valid = false;
                return;
            }
            fs::path dir(raw);
            CoTaskMemFree(raw);
            list.push_back(dir);
            auto actual = resolve(dir);
            if (!actual.empty())
                list.push_back(actual);
        };
        add(system, FOLDERID_Windows);
        add(system, FOLDERID_ProgramFiles);
        add(system, FOLDERID_ProgramFilesX86);
        add(personal, FOLDERID_UserProfiles);
        add(personal, FOLDERID_Profile);
        add(personal, FOLDERID_LocalAppData);
        add(personal, FOLDERID_RoamingAppData);
        add(personal, FOLDERID_LocalAppDataLow);
    }
};
#endif
} // namespace

fs::path temp() {
    static const auto dir = [] {
        std::error_code ec;
        auto t = fs::temp_directory_path(ec);
        auto p = ec ? fs::path{} : resolve(t);
        return p == p.root_path() ? fs::path{} : p;
    }();
    return dir;
}
fs::path sandbox() { return temp().empty() ? fs::path{} : temp() / "HelixSandbox"; }
bool link(const fs::path &p) {
#ifdef _WIN32
    auto a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT);
#else
    std::error_code ec;
    return fs::is_symlink(p, ec);
#endif
}
bool within(const fs::path &root, const fs::path &target) {
    auto p = resolve(target);
    return !p.empty() && under(resolve(root), p);
}
bool writable(const fs::path &workspace, const fs::path &target) {
    const auto p = resolve(target);
    if (p.empty() || p == p.root_path())
        return false;
    std::error_code ec;
    if (fs::is_regular_file(p, ec) && fs::hard_link_count(p, ec) != 1)
        return false;
#ifdef _WIN32
    static const Policy policy;
    if (!policy.valid)
        return false;
    for (auto &d : policy.system)
        if (under(d, p))
            return false;
    const auto t = temp();
    for (auto &d : policy.personal) {
        if (under(d, p) && (!under(t, p) || under(t, d)))
            return false;
    }
    if (under(t, p))
        return true;
#else
    if (under(temp(), p))
        return true;
#endif
    const auto root = resolve(workspace);
    return root != root.root_path() && under(root, p);
}
} // namespace helix::guardrails
