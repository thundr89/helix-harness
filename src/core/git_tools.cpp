// TOOL-03: read-only Git inspection with two backends.
//
// Internal: libgit2, opened in-process at the workspace root (same guard as
// the UI Git panel: the workspace must be the repository root).
// External: a hardened git.exe from Program Files. Every call runs with
// --no-pager --no-optional-locks --literal-pathspecs, disables fsmonitor,
// colors, maintenance, external diff helpers, textconv, prompt helpers and
// line-ending conversions, and receives a sanitized environment. Output is
// captured through temp files with a 2 MiB cap and a bounded wait that
// honours cancellation.
//
// Both backends render the same canonical text so the outputs can be
// compared on a fixture (see tests/git_inspect_test.cpp).

#include "helix/git_tools.hpp"
#include "helix/git_triage.hpp"

#include "helix/guardrails.hpp"

#include <git2.h>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <cwchar>
#include <cwctype>
#include <fstream>
#include <string_view>
#include <vector>

namespace helix {
namespace {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

// Same caps as the UI Git panel (ui/git.cpp).
constexpr size_t kDiffCap = 2u * 1024u * 1024u;
constexpr int kDefaultLimit = 30;
constexpr int kExtTimeoutMs = 20000;

std::string u8(const std::u8string& s) {
    return {s.begin(), s.end()};
}

std::string utf8_of(const fs::path& p) {
    return u8(p.u8string());
}

fs::path wide_of(const std::string& s) {
    return fs::path(std::u8string_view(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

// UTF-8 -> UTF-16 for command lines. Unlike fs::path, this preserves '/'
// separators and decodes multi-byte sequences (Unicode fixture paths).
std::wstring to_wide(const std::string& utf8) {
    if (utf8.empty()) return {};
    const int want = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
                                         static_cast<int>(utf8.size()), nullptr, 0);
    if (want <= 0) return {};
    std::wstring out(static_cast<size_t>(want), L'\0');
    const int got = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
                                        static_cast<int>(utf8.size()), out.data(), want);
    if (got != want) return {};
    return out;
}

std::string rel_posix(const fs::path& p, const fs::path& root) {
    std::error_code ec;
    const auto r = fs::relative(p, root, ec);
    if (ec || r.empty()) return utf8_of(p);
    return u8(r.generic_u8string());
}

std::string oid12(const git_oid& id) {
    char buf[13];
    git_oid_tostr(buf, sizeof(buf), &id);
    return {buf, 12};
}

std::string oid40(const git_oid& id) {
    char buf[41];
    git_oid_tostr(buf, sizeof(buf), &id);
    return {buf, 40};
}

std::string trim_eol(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t'))
        s.pop_back();
    return s;
}

// %(upstream:short) equivalent: git's plumbing prints full refnames where the
// porcelain prints short ones; both backends must render the same text.
std::string short_upstream(std::string ref) {
    static const std::vector<std::string> kPrefixes = {"refs/remotes/", "refs/heads/"};
    for (const std::string& p : kPrefixes)
        if (ref.starts_with(p)) return ref.substr(p.size());
    return ref;
}

std::string libgit2_err() {
    const git_error* e = git_error_last();
    return e != nullptr && e->message != nullptr ? e->message : "libgit2 error";
}

template <typename T, void (*release)(T*)>
struct Owned {
    T* p = nullptr;
    ~Owned() { release(p); }
};

using RepoPtr = Owned<git_repository, git_repository_free>;
using RefPtr = Owned<git_reference, git_reference_free>;
using CommitPtr = Owned<git_commit, git_commit_free>;
using TreePtr = Owned<git_tree, git_tree_free>;
using ObjPtr = Owned<git_object, git_object_free>;
using DiffPtr = Owned<git_diff, git_diff_free>;
using StatusPtr = Owned<git_status_list, git_status_list_free>;
using WalkPtr = Owned<git_revwalk, git_revwalk_free>;
using BlamePtr = Owned<git_blame, git_blame_free>;
using BranchIterPtr = Owned<git_branch_iterator, git_branch_iterator_free>;

// ---------------------------------------------------------------------------
// Job: one normalized inspection request.

struct Job {
    std::string operation;  // status|diff|staged_diff|log|show|blame|branches
    std::string path;       // workspace-relative UTF-8 ('/'), empty = whole repo
    std::string rev = "HEAD";
    int limit = kDefaultLimit;
    int start_line = 0;  // blame only, 0 = no filter
};

struct InternalOutcome {
    std::string text;
    bool ok = false;
    bool unavailable = false;  // backend cannot serve this workspace (Auto falls back)
    std::string error;
};

struct ExternalOutcome {
    std::string text;
    bool ok = false;
    bool unavailable = false;  // no git.exe found
    std::string error;
};

// ---------------------------------------------------------------------------
// External backend plumbing.

fs::path git_exe() {
    static const fs::path exe = [] {
        PWSTR raw = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &raw))) return fs::path{};
        const fs::path file = fs::path(raw) / L"Git\\cmd\\git.exe";
        CoTaskMemFree(raw);
        std::error_code ec;
        return fs::is_regular_file(file, ec) ? file : fs::path{};
    }();
    return exe;
}

std::wstring quote_win(const std::wstring& s) {
    if (s.find(L'\0') != std::wstring::npos) return {};
    std::wstring out = L"\"";
    size_t slash = 0;
    for (const wchar_t c : s) {
        if (c == L'\\') {
            ++slash;
            continue;
        }
        out.append(c == L'"' ? 2 * slash + 1 : slash, L'\\');
        slash = 0;
        out += c;
    }
    out.append(slash * 2, L'\\');
    return out + L'"';
}

// Variables that could redirect Git at another repository or start a
// prompt/helper (GIT_DIR, askpass, editors, pagers, config injection).
// They are stripped from the inherited environment before spawning git.exe:
// CreateProcessW on some systems rejects any explicit environment block
// (ERROR_INVALID_PARAMETER for non-null lpEnvironment), so the child must
// inherit the process environment and we sanitize it around the spawn.
const std::vector<std::wstring>& strip_vars() {
    static const std::vector<std::wstring> vars = {
        L"GIT_DIR",                            L"GIT_WORK_TREE",
        L"GIT_INDEX_FILE",                     L"GIT_OBJECT_DIRECTORY",
        L"GIT_ALTERNATE_OBJECT_DIRECTORIES",   L"GIT_CONFIG",
        L"GIT_CONFIG_PARAMETERS",              L"GIT_ASKPASS",
        L"SSH_ASKPASS",                        L"GIT_PAGER",
        L"PAGER",                              L"GIT_EDITOR",
        L"EDITOR",                             L"VISUAL",
    };
    return vars;
}

// Read an environment variable, growing the buffer as needed.
// Returns false when the variable is not set.
bool get_env_wide(const std::wstring& name, std::wstring& out) {
    DWORD cap = 256;
    for (;;) {
        std::wstring buf(cap, L'\0');
        const DWORD n = GetEnvironmentVariableW(name.c_str(), buf.data(), cap);
        if (n == 0) return false;  // not set (or error; treat as absent)
        if (n < cap) {
            out.assign(buf, n);
            return true;
        }
        cap = n + 1;
    }
}

struct SavedVar {
    std::wstring name;
    bool had = false;
    std::wstring value;
};

// Remove the dangerous variables from this process's environment, remembering
// their previous values. Returns false if a removal failed (caller must then
// restore and abort the spawn).
bool strip_dangerous_env(std::vector<SavedVar>& saved, std::string& err) {
    for (const auto& name : strip_vars()) {
        SavedVar sv;
        sv.name = name;
        sv.had = get_env_wide(name, sv.value);
        saved.push_back(std::move(sv));
        if (saved.back().had && !SetEnvironmentVariableW(name.c_str(), nullptr)) {
            // All strip names are ASCII; a plain cast is lossless here.
            std::string narrow;
            for (const wchar_t c : name) narrow += static_cast<char>(c);
            err = "SetEnvironmentVariableW failed for " + narrow;
            return false;
        }
    }
    return true;
}

// Put back everything strip_dangerous_env removed.
void restore_env(const std::vector<SavedVar>& saved) {
    for (const auto& sv : saved) {
        if (sv.had) SetEnvironmentVariableW(sv.name.c_str(), sv.value.c_str());
        else SetEnvironmentVariableW(sv.name.c_str(), nullptr);  // belt-and-braces
    }
}

struct Handle {
    HANDLE value = nullptr;
    ~Handle() {
        if (value != nullptr && value != INVALID_HANDLE_VALUE) CloseHandle(value);
    }
};

struct ExtRun {
    bool ok = false;
    bool timed_out = false;
    bool cancelled = false;
    bool capped = false;
    int exit_code = -1;
    std::string out;
    std::string err;
    std::string note;  // human-readable failure summary
};

ExtRun run_git(const fs::path& cwd, const std::vector<std::wstring>& args,
               const std::atomic<bool>* cancel, Clock::time_point deadline) {
    ExtRun r;
    const fs::path exe = git_exe();
    if (exe.empty()) {
        r.note = "external git unavailable";
        return r;
    }
    if (!cwd.is_absolute() || !fs::is_directory(cwd)) {
        r.note = "invalid working directory";
        return r;
    }

    const auto now = Clock::now();
    const auto remaining =
        deadline > now ? std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now)
                       : std::chrono::milliseconds::zero();
    const int64_t budget_ms = std::min<int64_t>(remaining.count(), kExtTimeoutMs);
    if (budget_ms <= 0) {
        r.timed_out = true;
        r.note = "deadline reached before git could run";
        return r;
    }

    wchar_t tmp_out[MAX_PATH]{};
    wchar_t tmp_err[MAX_PATH]{};
    const DWORD n_out = GetTempFileNameW(nullptr, L"hgx", 0, tmp_out);
    const DWORD n_err = n_out != 0 ? GetTempFileNameW(nullptr, L"hge", 0, tmp_err) : 0;
    if (n_out == 0 || n_err == 0) {
        if (n_out != 0) DeleteFileW(tmp_out);
        r.note = "cannot create capture files";
        return r;
    }

    Handle out_file, err_file, nul_in;
    out_file.value = CreateFileW(tmp_out, GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    err_file.value = CreateFileW(tmp_err, GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    nul_in.value = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out_file.value == INVALID_HANDLE_VALUE || err_file.value == INVALID_HANDLE_VALUE ||
        nul_in.value == INVALID_HANDLE_VALUE) {
        DeleteFileW(tmp_out);
        DeleteFileW(tmp_err);
        r.note = "cannot open capture handles";
        return r;
    }
    // The child is spawned with bInheritHandles=TRUE, so the std handles must
    // carry HANDLE_FLAG_INHERIT or the child gets invalid stdout/stderr and
    // every capture comes back empty.
    SetHandleInformation(out_file.value, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    SetHandleInformation(err_file.value, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    SetHandleInformation(nul_in.value, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);

    std::wstring cmd = quote_win(exe.c_str());
    for (const auto& a : args) {
        const std::wstring q = quote_win(a);
        if (q.empty()) {
            DeleteFileW(tmp_out);
            DeleteFileW(tmp_err);
            r.note = "argument contains NUL";
            return r;
        }
        cmd += L" " + q;
    }

    // CreateProcessW on this class of system rejects explicit environment
    // blocks (ERROR_INVALID_PARAMETER for any non-null lpEnvironment), so the
    // dangerous variables are stripped from this process's environment and the
    // child inherits it instead. The mutex keeps the strip/spawn/restore
    // window from interleaving between concurrent callers.
    static std::mutex spawn_mu;
    const std::lock_guard<std::mutex> spawn_lock(spawn_mu);

    std::vector<SavedVar> saved;
    std::string strip_err;
    if (!strip_dangerous_env(saved, strip_err)) {
        restore_env(saved);
        DeleteFileW(tmp_out);
        DeleteFileW(tmp_err);
        r.note = "cannot sanitize environment: " + strip_err;
        return r;
    }

    STARTUPINFOW si{sizeof(si)};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul_in.value;
    si.hStdOutput = out_file.value;
    si.hStdError = err_file.value;
    PROCESS_INFORMATION pi{};
    const BOOL created = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                                        nullptr,  // child inherits the sanitized environment
                                        cwd.c_str(), &si, &pi);
    // The child snapshots the environment at creation, so restore right away.
    // Capture the spawn error before anything else can overwrite it.
    const DWORD real_err = created ? 0 : GetLastError();
    restore_env(saved);
    if (!created) {
        DeleteFileW(tmp_out);
        DeleteFileW(tmp_err);
        r.note = "CreateProcess failed (last error " + std::to_string(real_err) + ")";
        return r;
    }

    bool finished = false;
    int64_t waited = 0;
    constexpr int64_t kSliceMs = 200;
    while (waited < budget_ms) {
        const int64_t step = std::min<int64_t>(kSliceMs, budget_ms - waited);
        const DWORD wr = WaitForSingleObject(pi.hProcess, static_cast<DWORD>(step));
        waited += step;
        if (wr == WAIT_OBJECT_0) {
            finished = true;
            break;
        }
        if (cancel != nullptr && cancel->load(std::memory_order_acquire)) break;
    }
    if (!finished) {
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 5000);
        if (cancel != nullptr && cancel->load(std::memory_order_acquire)) {
            r.cancelled = true;
            r.note = "cancelled";
        } else {
            r.timed_out = true;
            r.note = "git timed out";
        }
        DeleteFileW(tmp_out);
        DeleteFileW(tmp_err);
        return r;
    }

    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    r.exit_code = static_cast<int>(code);

    // The child has exited, so its inherited handles are closed; drop ours
    // first -- they were created with share mode 0 and would block the
    // read-only reopen below (and the DeleteFileW cleanup).
    CloseHandle(out_file.value);
    out_file.value = nullptr;
    CloseHandle(err_file.value);
    err_file.value = nullptr;

    auto read_capped = [&](const wchar_t* path, bool& capped) {
        std::string data;
        HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return data;
        LARGE_INTEGER size{};
        if (GetFileSizeEx(h, &size)) {
            const int64_t want = std::min<int64_t>(size.QuadPart, static_cast<int64_t>(kDiffCap));
            data.resize(static_cast<size_t>(want));
            DWORD got = 0;
            const BOOL rd = ReadFile(h, data.data(), static_cast<DWORD>(want), &got, nullptr);
            data.resize(rd != FALSE && got > 0 ? static_cast<size_t>(got) : 0u);
            if (size.QuadPart > static_cast<LONGLONG>(kDiffCap)) capped = true;
        }
        CloseHandle(h);
        return data;
    };

    bool out_capped = false;
    r.out = read_capped(tmp_out, out_capped);
    bool err_capped = false;
    r.err = read_capped(tmp_err, err_capped);
    r.capped = out_capped;
    if (out_capped) r.out += "\n[output capped at 2 MiB]";

    DeleteFileW(tmp_out);
    DeleteFileW(tmp_err);

    if (r.exit_code != 0) {
        std::string first = r.err;
        const auto nl = first.find('\n');
        if (nl != std::string::npos) first.resize(nl);
        r.note = "git exited " + std::to_string(r.exit_code) + ": " + trim_eol(first).substr(0, 300);
        return r;
    }
    r.ok = true;
    return r;
}

// ---------------------------------------------------------------------------
// Canonical renderers shared by both backends.

std::string render_status(const std::string& branch, bool unborn, const std::string& upstream,
                          std::vector<std::pair<std::string, std::string>> rows) {
    std::sort(rows.begin(), rows.end());
    std::string out = "## " + branch;
    if (unborn) out += " (no commits yet)";
    if (!upstream.empty()) out += "..." + upstream;
    for (const auto& row : rows)
        out += "\n" + row.first + " " + row.second;
    return out;
}

std::string render_branches(const std::vector<std::pair<std::string, std::pair<std::string, std::string>>>& rows,
                            const std::string& current) {
    std::string out;
    for (const auto& row : rows) {
        const bool is_current = !row.first.empty() && row.first == current;
        out += (is_current ? "* " : "  ") + row.first + " " + row.second.first;
        if (!row.second.second.empty()) out += " -> " + row.second.second;
        out += "\n";
    }
    return out;
}

// ---------------------------------------------------------------------------
// Internal backend (libgit2).

struct RepoHandle {
    git_repository* repo = nullptr;
    bool inited = false;
    bool bad = false;
    RepoHandle() {
        inited = git_libgit2_init() >= 0;
        bad = !inited;
    }
    ~RepoHandle() {
        if (repo != nullptr) git_repository_free(repo);
        if (inited) git_libgit2_shutdown();
    }
};

// libgit2's patch printer C-quotes path tokens containing non-ASCII bytes; the
// external backend runs git with core.quotePath=false and emits raw UTF-8.
// Unquote the quoted tokens in patch header lines so both backends agree byte
// for byte.

std::string unquote_cstyle(std::string_view in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        const char c = in[i];
        if (c != '\\') {
            out.push_back(c);
            continue;
        }
        if (i + 1 >= in.size()) {
            out.push_back(c);
            continue;
        }
        const char e = in[++i];
        switch (e) {
            case 'b': out.push_back('\b'); break;
            case 't': out.push_back('\t'); break;
            case 'n': out.push_back('\n'); break;
            case 'f': out.push_back('\f'); break;
            case 'r': out.push_back('\r'); break;
            case '"': case '\\': out.push_back(e); break;
            default:
                if (e >= '0' && e <= '7' && i + 2 < in.size() &&
                    in[i + 1] >= '0' && in[i + 1] <= '7' && in[i + 2] >= '0' && in[i + 2] <= '7') {
                    const unsigned v = static_cast<unsigned>(e - '0') * 64u +
                                       static_cast<unsigned>(in[i + 1] - '0') * 8u +
                                       static_cast<unsigned>(in[i + 2] - '0');
                    i += 2;  // in[i] is the first digit; loop's ++i lands past it
                    out.push_back(static_cast<char>(v));
                } else {
                    out.push_back('\\');
                    out.push_back(e);
                }
                break;
        }
    }
    return out;
}

std::string unquote_header_paths(std::string_view line) {
    std::string out;
    out.reserve(line.size());
    size_t i = 0;
    while (i < line.size()) {
        if (line[i] != '"') {
            out.push_back(line[i++]);
            continue;
        }
        size_t j = i + 1;
        while (j < line.size()) {
            if (line[j] == '\\') { j += 2; continue; }
            if (line[j] == '"') break;
            ++j;
        }
        if (j >= line.size()) {
            out.append(line.substr(i));  // unterminated token: copy verbatim
            break;
        }
        out.append(unquote_cstyle(line.substr(i + 1, j - i - 1)));
        i = j + 1;
    }
    return out;
}

struct DiffCtx {
    std::string* out = nullptr;
    bool* capped = nullptr;
    bool* cancelled = nullptr;
    const std::atomic<bool>* cancel = nullptr;
    size_t cap = kDiffCap;
};

int diff_line_cb(const git_diff_delta*, const git_diff_hunk*, const git_diff_line* line, void* data) {
    auto& ctx = *static_cast<DiffCtx*>(data);
    if (ctx.cancel != nullptr && ctx.cancel->load(std::memory_order_acquire)) {
        *ctx.cancelled = true;
        return GIT_EUSER;
    }
    std::string_view body(line->content, line->content_len);
    // Patch header lines carry quoted path tokens; content lines never start
    // with these prefixes in practice, and both conditions must hold anyway.
    bool header = false;
    static constexpr std::string_view kHeaders[] = {
        "diff --git ", "rename from ", "rename to ", "copy from ", "copy to ", "--- ", "+++ "};
    for (auto h : kHeaders) {
        if (body.starts_with(h) && body.find('"') != std::string_view::npos) {
            header = true;
            break;
        }
    }
    if (static_cast<size_t>(ctx.out->size()) + line->content_len > ctx.cap) {
        *ctx.capped = true;
        return GIT_EUSER;
    }
    if (line->origin == '+' || line->origin == '-' || line->origin == ' ') ctx.out->push_back(line->origin);
    if (header) {
        const std::string unq = unquote_header_paths(body);
        ctx.out->append(unq.data(), unq.size());
    } else {
        ctx.out->append(line->content, line->content_len);
    }
    return GIT_OK;
}

bool append_patch(std::string& patch, bool capped, bool cancelled, const DiffPtr& diff,
                  const std::atomic<bool>* cancel) {
    DiffCtx ctx{&patch, &capped, &cancelled, cancel, kDiffCap};
    const int prc = git_diff_print(diff.p, GIT_DIFF_FORMAT_PATCH, diff_line_cb, &ctx);
    if (prc == GIT_EUSER) {
        // Stopped early: cancellation or the 2 MiB cap (flag set by the callback).
        if (capped && !cancelled) patch += "\n[output capped at 2 MiB]";
        return true;
    }
    if (prc < 0) return false;  // caller surfaces libgit2_err()
    return true;
}

InternalOutcome internal_run(const fs::path& root, const Job& job,
                             const std::atomic<bool>* cancel, Clock::time_point deadline) {
    InternalOutcome out;
    RepoHandle handle;
    if (handle.bad) {
        out.unavailable = true;
        out.error = "libgit2 could not initialize";
        return out;
    }
    git_repository* r = nullptr;
    const int rc = git_repository_open_ext(&r, utf8_of(root).c_str(), GIT_REPOSITORY_OPEN_NO_SEARCH, nullptr);
    if (rc < 0) {
        out.unavailable = true;
        out.error = libgit2_err();
        return out;
    }
    handle.repo = r;
    const char* wd = git_repository_workdir(r);
    if (wd == nullptr || !fs::equivalent(root, wide_of(wd))) {
        out.unavailable = true;
        out.error = "workspace is not the repository root";
        return out;
    }
    if (cancel != nullptr && cancel->load(std::memory_order_acquire)) {
        out.error = "cancelled";
        return out;
    }
    if (deadline <= Clock::now()) {
        out.error = "deadline reached";
        return out;
    }

    if (job.operation == "status") {
        RefPtr head;
        const int hrc = git_repository_head(&head.p, r);
        std::string branch, upstream;
        bool unborn = false;
        if (hrc == GIT_EUNBORNBRANCH) {
            unborn = true;
            RefPtr sym;
            if (git_reference_lookup(&sym.p, r, "HEAD") >= 0) {
                const char* tgt = git_reference_symbolic_target(sym.p);
                if (tgt != nullptr) {
                    const std::string prefix = "refs/heads/";
                    branch = std::string(tgt).starts_with(prefix) ? std::string(tgt).substr(prefix.size())
                                                                  : std::string(tgt);
                }
            }
            if (branch.empty()) branch = "HEAD";
        } else if (hrc < 0) {
            out.error = libgit2_err();
            return out;
        } else {
            branch = git_reference_shorthand(head.p);
            git_buf up{};
            if (git_branch_upstream_name(&up, r, git_reference_name(head.p)) == 0 && up.ptr != nullptr)
                upstream = short_upstream(std::string(up.ptr, up.size));
            git_buf_dispose(&up);
        }

        git_status_options sopts = GIT_STATUS_OPTIONS_INIT;
        sopts.flags = GIT_STATUS_OPT_INCLUDE_UNTRACKED | GIT_STATUS_OPT_RECURSE_UNTRACKED_DIRS;
        StatusPtr list;
        const int src = git_status_list_new(&list.p, r, &sopts);
        if (src < 0) {
            out.error = libgit2_err();
            return out;
        }
        std::vector<std::pair<std::string, std::string>> rows;
        const size_t count = git_status_list_entrycount(list.p);
        for (size_t i = 0; i < count; ++i) {
            const git_status_entry* e = git_status_byindex(list.p, i);
            const git_diff_delta* d = e->index_to_workdir != nullptr ? e->index_to_workdir : e->head_to_index;
            if (d == nullptr) continue;
            // Deletion deltas carry the path in old_file; additions, untracked
            // and modifications carry it in new_file. Both are raw C strings.
            const char* np = d->new_file.path;
            const char* op = d->old_file.path;
            const std::string path = (np != nullptr && np[0] != '\0') ? np
                                                     : (op != nullptr ? op : std::string());
            if (path.empty()) continue;
            char xy[3] = {' ', ' ', '\0'};
            const unsigned st = e->status;
            if ((st & GIT_STATUS_CONFLICTED) != 0) {
                xy[0] = 'U';
                xy[1] = 'U';
            } else if ((st & GIT_STATUS_INDEX_NEW) != 0) {
                xy[0] = 'A';
                if ((st & GIT_STATUS_WT_MODIFIED) != 0) xy[1] = 'M';
                else if ((st & GIT_STATUS_WT_DELETED) != 0) xy[1] = 'D';
                else if ((st & GIT_STATUS_WT_TYPECHANGE) != 0) xy[1] = 'T';
            } else if ((st & GIT_STATUS_WT_NEW) != 0) {
                xy[0] = '?';
                xy[1] = '?';
            } else {
                if ((st & GIT_STATUS_INDEX_DELETED) != 0) xy[0] = 'D';
                else if ((st & GIT_STATUS_INDEX_MODIFIED) != 0) xy[0] = 'M';
                else if ((st & GIT_STATUS_INDEX_TYPECHANGE) != 0) xy[0] = 'T';
                if ((st & GIT_STATUS_WT_MODIFIED) != 0) xy[1] = 'M';
                else if ((st & GIT_STATUS_WT_DELETED) != 0) xy[1] = 'D';
                else if ((st & GIT_STATUS_WT_TYPECHANGE) != 0) xy[1] = 'T';
            }
            rows.emplace_back(xy, path);
        }
        out.text = render_status(branch, unborn, upstream, std::move(rows));
        out.ok = true;
        return out;
    }

    if (job.operation == "diff" || job.operation == "staged_diff") {
        std::vector<const char*> strings;
        git_strarray ps{nullptr, 0};
        if (!job.path.empty()) {
            strings.push_back(job.path.c_str());
            ps.count = 1;
            // libgit2 only reads the pathspec array; the const_cast is safe.
            ps.strings = const_cast<char**>(strings.data());
        }
        git_diff_options dopts = GIT_DIFF_OPTIONS_INIT;
        dopts.flags = GIT_DIFF_DISABLE_PATHSPEC_MATCH;
        dopts.max_size = static_cast<git_off_t>(kDiffCap);
        if (!job.path.empty()) dopts.pathspec = ps;
        DiffPtr diff;
        int drc;
        if (job.operation == "staged_diff") {
            RefPtr head;
            TreePtr base;
            CommitPtr parent;
            const int hrc = git_repository_head(&head.p, r);
            if (hrc == GIT_EUNBORNBRANCH) {
                // Empty old tree: every staged file is new.
            } else if (hrc < 0) {
                out.error = libgit2_err();
                return out;
            } else {
                const int lrc = git_commit_lookup(&parent.p, r, git_reference_target(head.p));
                if (lrc < 0) {
                    out.error = libgit2_err();
                    return out;
                }
                const int trc = git_commit_tree(&base.p, parent.p);
                if (trc < 0) {
                    out.error = libgit2_err();
                    return out;
                }
            }
            drc = git_diff_tree_to_index(&diff.p, r, base.p, nullptr, &dopts);
        } else {
            drc = git_diff_index_to_workdir(&diff.p, r, nullptr, &dopts);
        }
        if (drc < 0) {
            out.error = libgit2_err();
            return out;
        }
        // Rename detection, equivalent to git --find-renames (same 50% threshold).
        git_diff_find_options findopt = GIT_DIFF_FIND_OPTIONS_INIT;
        findopt.flags = GIT_DIFF_FIND_RENAMES;
        const int frc = git_diff_find_similar(diff.p, &findopt);
        if (frc < 0) {
            out.error = libgit2_err();
            return out;
        }
        std::string patch;
        bool capped = false, cancelled = false;
        if (!append_patch(patch, capped, cancelled, diff, cancel)) {
            out.error = libgit2_err();
            return out;
        }
        if (cancelled) {
            out.error = "cancelled";
            return out;
        }
        out.text = patch.empty() ? std::string("(no changes)") : patch;
        out.ok = true;
        return out;
    }

    if (job.operation == "log") {
        WalkPtr walk;
        const int wrc = git_revwalk_new(&walk.p, r);
        if (wrc < 0) {
            out.error = libgit2_err();
            return out;
        }
        git_revwalk_sorting(walk.p, GIT_SORT_TIME);  // newest first, like git log
        const int prc = git_revwalk_push_head(walk.p);
        if (prc < 0) {
            if (git_repository_head_unborn(r) != 0) {
                out.text = "Repository has no commits yet.";
                out.ok = true;
                return out;
            }
            out.error = libgit2_err();
            return out;
        }
        std::string text;
        int seen = 0;
        for (; seen < job.limit; ++seen) {
            if (cancel != nullptr && cancel->load(std::memory_order_acquire)) {
                out.error = "cancelled";
                return out;
            }
            git_oid id{};
            if (git_revwalk_next(&id, walk.p) != 0) break;
            CommitPtr c;
            const int lrc = git_commit_lookup(&c.p, r, &id);
            if (lrc < 0) {
                out.error = libgit2_err();
                return out;
            }
            const char* summary = git_commit_summary(c.p);
            text += oid12(id) + " " + (summary != nullptr ? summary : "") + "\n";
        }
        out.text = text.empty() ? std::string("(no commits)") : text;
        out.ok = true;
        return out;
    }

    if (job.operation == "show") {
        ObjPtr obj;
        const int src = git_revparse_single(&obj.p, r, job.rev.c_str());
        if (src < 0) {
            out.error = "revision not found: " + job.rev;
            return out;
        }
        ObjPtr peeled;
        const int plc = git_object_peel(&peeled.p, obj.p, GIT_OBJECT_COMMIT);
        if (plc < 0) {
            out.error = "revision is not a commit: " + job.rev;
            return out;
        }
        // git_object_peel yields a git_object*; look the commit up properly
        // instead of casting between unrelated libgit2 structs.
        CommitPtr commit;
        const int clc = git_commit_lookup(&commit.p, r, git_object_id(peeled.p));
        if (clc < 0) {
            out.error = "revision is not a commit: " + job.rev;
            return out;
        }
        git_commit* c = commit.p;  // libgit2 getters take non-const commits
        std::string text = "commit " + oid40(*git_object_id(peeled.p)) + "\n";
        const git_signature* author = git_commit_author(c);
        text += "Author: " + (author != nullptr && author->name != nullptr ? author->name : std::string("?")) +
                " <" + (author != nullptr && author->email != nullptr ? author->email : std::string("?")) + ">\n";
        text += "Date: " + std::to_string(static_cast<int64_t>(git_commit_time(c))) + "\n";
        const char* summary = git_commit_summary(c);
        text += "Subject: " + std::string(summary != nullptr ? summary : "") + "\n\n";

        std::vector<const char*> strings;
        git_strarray ps{nullptr, 0};
        git_diff_options dopts = GIT_DIFF_OPTIONS_INIT;
        dopts.flags = GIT_DIFF_DISABLE_PATHSPEC_MATCH;
        dopts.max_size = static_cast<git_off_t>(kDiffCap);
        if (!job.path.empty()) {
            strings.push_back(job.path.c_str());
            ps.count = 1;
            ps.strings = const_cast<char**>(strings.data());  // libgit2 only reads it
            dopts.pathspec = ps;
        }
        TreePtr cur_tree;
        const int trc = git_commit_tree(&cur_tree.p, c);
        if (trc < 0) {
            out.error = libgit2_err();
            return out;
        }
        TreePtr old_tree;
        if (git_commit_parentcount(c) > 0) {
            CommitPtr pc;
            const int prc = git_commit_parent(&pc.p, c, 0);
            if (prc < 0) {
                out.error = libgit2_err();
                return out;
            }
            const int otr = git_commit_tree(&old_tree.p, pc.p);
            if (otr < 0) {
                out.error = libgit2_err();
                return out;
            }
        }
        DiffPtr diff;
        const int drc = git_diff_tree_to_tree(&diff.p, r, old_tree.p, cur_tree.p, &dopts);
        if (drc < 0) {
            out.error = libgit2_err();
            return out;
        }
        // Rename detection, equivalent to git --find-renames (same 50% threshold).
        git_diff_find_options findopt = GIT_DIFF_FIND_OPTIONS_INIT;
        findopt.flags = GIT_DIFF_FIND_RENAMES;
        const int frc = git_diff_find_similar(diff.p, &findopt);
        if (frc < 0) {
            out.error = libgit2_err();
            return out;
        }
        std::string patch;
        bool capped = false, cancelled = false;
        if (!append_patch(patch, capped, cancelled, diff, cancel)) {
            out.error = libgit2_err();
            return out;
        }
        if (cancelled) {
            out.error = "cancelled";
            return out;
        }
        text += patch;  // merges and empty diffs contribute nothing, same as git show
        out.text = text;
        out.ok = true;
        return out;
    }

    if (job.operation == "blame") {
        if (job.path.empty()) {
            out.error = "blame requires a path";
            return out;
        }
        // libgit2 blame always inspects HEAD (no rev-aware API); the external
        // backend is pinned to HEAD as well so both backends agree.
        git_blame_options bopts = GIT_BLAME_OPTIONS_INIT;
        BlamePtr blame;
        const int brc = git_blame_file(&blame.p, r, job.path.c_str(), &bopts);
        if (brc == GIT_ENOTFOUND) {
            out.error = "path not found at HEAD: " + job.path;
            return out;
        }
        if (brc < 0) {
            out.error = libgit2_err();
            return out;
        }
        std::string text;
        const size_t hunks = git_blame_hunkcount(blame.p);
        for (size_t i = 0; i < hunks; ++i) {
            const git_blame_hunk* hn = git_blame_hunk_byindex(blame.p, i);
            if (job.start_line > 0 &&
                hn->final_start_line_number + hn->lines_in_hunk - 1 < static_cast<size_t>(job.start_line))
                continue;
            if (cancel != nullptr && cancel->load(std::memory_order_acquire)) {
                out.error = "cancelled";
                return out;
            }
            const git_signature* sig = hn->final_signature;
            text += oid12(hn->final_commit_id) + " " +
                    (sig != nullptr && sig->name != nullptr ? sig->name : std::string("?")) + " " +
                    (sig != nullptr && sig->email != nullptr ? sig->email : std::string("?")) + " " +
                    std::to_string(hn->final_start_line_number) + " " + std::to_string(hn->lines_in_hunk) + " " +
                    (hn->orig_path != nullptr ? hn->orig_path : job.path) + "\n";
        }
        out.text = text.empty() ? std::string("(no data)") : text;
        out.ok = true;
        return out;
    }

    if (job.operation == "branches") {
        BranchIterPtr iter;
        const int irc = git_branch_iterator_new(&iter.p, r, GIT_BRANCH_ALL);
        if (irc < 0) {
            out.error = libgit2_err();
            return out;
        }
        std::string current;
        RefPtr head;
        const int hrc = git_repository_head(&head.p, r);
        if (hrc >= 0 && git_reference_is_branch(head.p) != 0) current = git_reference_shorthand(head.p);

        struct Row {
            std::string name, sha12, upstream;
            bool remote = false;
        };
        std::vector<Row> rows;
        git_reference* ref = nullptr;
        git_branch_t type = GIT_BRANCH_LOCAL;
        while (git_branch_next(&ref, &type, iter.p) == 0) {
            const std::string name = git_reference_shorthand(ref);
            const bool remote = type == GIT_BRANCH_REMOTE;
            std::string up;
            git_buf b{};
            if (git_branch_upstream_name(&b, r, git_reference_name(ref)) == 0 && b.ptr != nullptr)
                up = short_upstream(std::string(b.ptr, b.size));
            git_buf_dispose(&b);
            ObjPtr peeled;
            std::string sha;
            if (git_reference_peel(&peeled.p, ref, GIT_OBJECT_COMMIT) == 0) sha = oid12(*git_object_id(peeled.p));
            git_reference_free(ref);
            ref = nullptr;
            if (!sha.empty()) rows.push_back({name, std::move(sha), std::move(up), remote});
        }
        std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
            if (a.remote != b.remote) return !a.remote;  // refs/heads before refs/remotes
            return a.name < b.name;
        });
        std::vector<std::pair<std::string, std::pair<std::string, std::string>>> rendered;
        for (const auto& row : rows) rendered.emplace_back(row.name, std::make_pair(row.sha12, row.upstream));
        out.text = rendered.empty() ? std::string("(no branches)") : render_branches(rendered, current);
        out.ok = true;
        return out;
    }

    out.error = "unknown operation";
    return out;
}

// ---------------------------------------------------------------------------
// External backend (hardened git.exe).

// Split raw UTF-8 output into lines. No encoding conversion happens here:
// git.exe writes UTF-8 (core.quotePath=false) and every field is compared
// as UTF-8 bytes, so multi-byte sequences must survive intact.
std::vector<std::string> split_lines(const std::string& s) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        const size_t nl = s.find('\n', start);
        if (nl == std::string::npos) {
            if (start < s.size()) out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, nl - start));
        start = nl + 1;
    }
    return out;
}

ExternalOutcome external_run(const fs::path& root, const Job& job,
                             const std::atomic<bool>* cancel, Clock::time_point deadline) {
    ExternalOutcome out;
    if (git_exe().empty()) {
        out.unavailable = true;
        out.error = "git.exe not found under Program Files";
        return out;
    }
    // Hardening flags mirror ui/git.cpp plus per-operation helper disablement.
    // autocrlf/safecrlf are forced off: libgit2 compares raw bytes, so an
    // autocrlf-converting git.exe would break the canonical output contract.
    const std::vector<std::wstring> hardening = {
        L"--no-pager", L"--no-optional-locks", L"--literal-pathspecs",
        L"-c", L"core.fsmonitor=false",
        L"-c", L"color.ui=false",
        L"-c", L"core.quotePath=false",
        L"-c", L"maintenance.auto=false",
        L"-c", L"gc.auto=0",
        L"-c", L"core.autocrlf=false",
        L"-c", L"core.safecrlf=false",
    };
    std::vector<std::wstring> args = hardening;
    const std::wstring wp = to_wide(job.path);
    const std::wstring wrev = to_wide(job.rev);

    if (job.operation == "status") {
        args.insert(args.end(), {L"status", L"--porcelain=v1", L"-z", L"--branch",
                                 L"--untracked-files=all", L"--no-renames", L"--ignore-submodules=dirty"});
    } else if (job.operation == "diff" || job.operation == "staged_diff") {
        args.push_back(L"diff");
        args.push_back(L"--find-renames");
        if (job.operation == "staged_diff") args.push_back(L"--cached");
        args.push_back(L"--no-ext-diff");
        args.push_back(L"--no-textconv");
        if (!wp.empty()) {
            args.push_back(L"--");
            args.push_back(wp);
        }
    } else if (job.operation == "log") {
        args.insert(args.end(), {L"log", L"-n", std::to_wstring(job.limit), L"--format=%H%x1f%s",
                                 L"--no-show-signature"});
    } else if (job.operation == "show") {
        args.insert(args.end(), {L"show", L"--no-ext-diff", L"--no-textconv",
                                 L"--format=%H%x1f%an%x1f%ae%x1f%ct%x1f%s", wrev});
        if (!wp.empty()) {
            args.push_back(L"--");
            args.push_back(wp);
        }
    } else if (job.operation == "blame") {
        if (job.path.empty()) {
            out.error = "blame requires a path";
            return out;
        }
        // Pinned to HEAD to match libgit2, which has no rev-aware blame.
        args.insert(args.end(), {L"blame", L"--line-porcelain", L"HEAD", L"--", wp});
    } else if (job.operation == "branches") {
        args.insert(args.end(), {L"for-each-ref", L"--format=%(refname)%09%(objectname)%09%(upstream:short)",
                                 L"refs/heads", L"refs/remotes"});
    } else {
        out.error = "unknown operation";
        return out;
    }

    const ExtRun run = run_git(root, args, cancel, deadline);
    if (run.cancelled) {
        out.error = "cancelled";
        return out;
    }
    if (run.timed_out) {
        out.error = run.note;
        return out;
    }
    if (!run.ok) {
        if (job.operation == "log" && run.err.find("commits yet") != std::string::npos) {
            out.text = "Repository has no commits yet.";
            out.ok = true;
            return out;
        }
        out.error = run.note.empty() ? std::string("git failed") : run.note;
        return out;
    }

    if (job.operation == "status") {
        std::string branch, upstream;
        bool unborn = false;
        std::vector<std::pair<std::string, std::string>> rows;
        for (size_t at = 0; at < run.out.size();) {
            const auto end = run.out.find('\0', at);
            if (end == std::string::npos) break;
            const std::string rec = run.out.substr(at, end - at);
            at = end + 1;
            if (rec.starts_with("## ")) {
                const std::string line = rec.substr(3);
                constexpr std::string_view kUnborn = "No commits yet on ";
                if (line.starts_with(kUnborn)) {
                    unborn = true;
                    branch = trim_eol(line.substr(kUnborn.size()));
                } else if (line == "HEAD (no branch)") {
                    branch = "HEAD";
                } else {
                    const auto dots = line.find("...");
                    if (dots == std::string::npos) {
                        branch = trim_eol(line);
                    } else {
                        branch = line.substr(0, dots);
                        const std::string rest = line.substr(dots + 3);
                        const auto sp = rest.find(' ');
                        upstream = sp == std::string::npos ? rest : rest.substr(0, sp);
                    }
                }
            } else if (rec.size() >= 3) {
                rows.emplace_back(rec.substr(0, 2), rec.substr(3));
            }
        }
        out.text = render_status(branch, unborn, upstream, std::move(rows));
        out.ok = true;
        return out;
    }

    if (job.operation == "diff" || job.operation == "staged_diff") {
        out.text = run.out.empty() ? std::string("(no changes)") : run.out;
        out.ok = true;
        return out;
    }

    if (job.operation == "log") {
        std::string text;
        for (const auto& line : split_lines(run.out)) {
            if (line.empty()) continue;
            const auto sep = line.find('\x1f');
            if (sep == std::string::npos) {
                text += line + "\n";
                continue;
            }
            const std::string sha = line.substr(0, sep);
            text += (sha.size() >= 12 ? sha.substr(0, 12) : sha) + " " + line.substr(sep + 1) + "\n";
        }
        out.text = text.empty() ? std::string("(no commits)") : text;
        out.ok = true;
        return out;
    }

    if (job.operation == "show") {
        const auto nl = run.out.find('\n');
        const std::string header = run.out.substr(0, nl == std::string::npos ? run.out.size() : nl);
        std::string patch = nl == std::string::npos ? std::string() : run.out.substr(nl + 1);
        // git separates the formatted header from the patch with a blank line;
        // the canonical renderer adds its own, so drop git's separator.
        if (patch.starts_with("\n")) patch.erase(patch.begin());
        // header: %H %an %ae %ct %s separated by \x1f
        std::vector<std::string> fields;
        size_t at = 0;
        while (true) {
            const auto sep = header.find('\x1f', at);
            if (sep == std::string::npos) {
                fields.push_back(header.substr(at));
                break;
            }
            fields.push_back(header.substr(at, sep - at));
            at = sep + 1;
        }
        if (fields.size() < 5) {
            out.error = "unexpected show output";
            return out;
        }
        std::string text = "commit " + fields[0] + "\n" +
                           "Author: " + fields[1] + " <" + fields[2] + ">\n" +
                           "Date: " + fields[3] + "\n" +
                           "Subject: " + fields[4] + "\n\n";
        text += patch;
        out.text = text;
        out.ok = true;
        return out;
    }

    if (job.operation == "blame") {
        struct Rec {
            std::string sha, author, mail, file;
            size_t start = 0, lines = 1;
        };
        std::vector<Rec> recs;
        Rec cur;
        bool have = false;
        auto is_hex40 = [](const std::string& s) {
            return s.size() >= 41 && std::all_of(s.begin(), s.begin() + 40, [](unsigned char c) {
                return std::isxdigit(c) != 0;
            }) && s[40] == ' ';
        };
        for (const auto& line : split_lines(run.out)) {
            if (is_hex40(line)) {
                if (have) recs.push_back(cur);
                cur = Rec{};
                cur.sha = line.substr(0, 40);
                // "<sha> <orig_line> <final_line> [<lines>]"
                std::vector<std::string> nums;
                size_t at = 41;
                while (at < line.size()) {
                    const auto sp = line.find(' ', at);
                    nums.push_back(line.substr(at, sp == std::string::npos ? std::string::npos : sp - at));
                    if (sp == std::string::npos) break;
                    at = sp + 1;
                }
                if (nums.size() >= 2) {
                    cur.start = std::strtoull(nums[1].c_str(), nullptr, 10);
                    cur.lines = nums.size() >= 3 ? std::strtoull(nums[2].c_str(), nullptr, 10) : 1;
                }
                have = true;
                continue;
            }
            if (line.starts_with("author ")) cur.author = trim_eol(line.substr(7));
            else if (line.starts_with("author-mail ")) {
                std::string m = trim_eol(line.substr(12));
                if (!m.empty() && m.front() == '<') m.erase(m.begin());
                if (!m.empty() && m.back() == '>') m.pop_back();
                cur.mail = m;
            } else if (line.starts_with("filename ")) cur.file = trim_eol(line.substr(9));
        }
        if (have) recs.push_back(cur);
        std::string text;
        for (const auto& rec : recs) {
            if (job.start_line > 0 && rec.start + rec.lines - 1 < static_cast<size_t>(job.start_line)) continue;
            text += rec.sha.substr(0, 12) + " " + rec.author + " " + rec.mail + " " + std::to_string(rec.start) +
                    " " + std::to_string(rec.lines) + " " + rec.file + "\n";
        }
        out.text = text.empty() ? std::string("(no data)") : text;
        out.ok = true;
        return out;
    }

    // branches
    struct Row {
        std::string name, sha12, upstream;
        bool remote = false;
    };
    std::vector<Row> rows;
    for (const auto& line : split_lines(run.out)) {
        if (line.empty()) continue;
        std::vector<std::string> fields;
        size_t at = 0;
        while (true) {
            const auto tab = line.find('\t', at);
            if (tab == std::string::npos) {
                fields.push_back(line.substr(at));
                break;
            }
            fields.push_back(line.substr(at, tab - at));
            at = tab + 1;
        }
        if (fields.size() < 2) continue;
        Row row;
        if (fields[0].starts_with("refs/heads/")) {
            row.name = fields[0].substr(11);
            row.remote = false;
        } else if (fields[0].starts_with("refs/remotes/")) {
            row.name = fields[0].substr(13);
            row.remote = true;
        } else {
            continue;
        }
        row.sha12 = fields[1].size() >= 12 ? fields[1].substr(0, 12) : fields[1];
        if (fields.size() >= 3) row.upstream = fields[2];
        rows.push_back(std::move(row));
    }
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        if (a.remote != b.remote) return !a.remote;  // refs/heads before refs/remotes
        return a.name < b.name;
    });
    std::string current;
    std::vector<std::wstring> sym = hardening;
    sym.insert(sym.end(), {L"symbolic-ref", L"-q", L"--short", L"HEAD"});
    const ExtRun cur = run_git(root, sym, cancel, deadline);
    // Hardening prefix only; the for-each-ref args must not leak into this call.
    if (cur.ok) current = trim_eol(cur.out);
    std::vector<std::pair<std::string, std::pair<std::string, std::string>>> rendered;
    for (const auto& row : rows) rendered.emplace_back(row.name, std::make_pair(row.sha12, row.upstream));
    out.text = rendered.empty() ? std::string("(no branches)") : render_branches(rendered, current);
    out.ok = true;
    return out;
}

// ---------------------------------------------------------------------------
// Output budget (same convention as ReadTools::apply_budget).

ToolOutput apply_budget(const std::string& raw, const std::string& call_id, int token_limit,
                        const fs::path& workspace, const fs::path& log_dir) {
    // Conservative 3.5 bytes/token budget so even dense JSON/code stays under token_limit
    const size_t byte_limit = static_cast<size_t>(std::max(128, token_limit)) * 7 / 2;
    ToolOutput out;
    out.ok = true;
    if (raw.size() <= byte_limit) {
        out.content = raw;
        out.truncated = false;
        return out;
    }

    std::error_code ec;
    const auto log_path = log_dir / (call_id + ".log");
    if (!log_dir.empty() &&
        call_id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") ==
            std::string::npos &&
        guardrails::within(log_dir, log_path) && guardrails::writable(workspace, log_path)) {
        fs::create_directories(log_dir, ec);
        std::ofstream ofs(log_path, std::ios::binary | std::ios::trunc);
        if (ofs) {
            ofs.write(raw.data(), static_cast<std::streamsize>(raw.size()));
            out.full_log_path = rel_posix(log_path, workspace);
        }
    }

    size_t cut = byte_limit;
    const size_t nl = raw.rfind('\n', byte_limit);
    if (nl != std::string::npos && nl > byte_limit / 2) cut = nl + 1;
    out.content = raw.substr(0, cut);
    out.content += "\n[TRUNCATED: showed " + std::to_string(cut) + " / " + std::to_string(raw.size()) +
                   " bytes (limit ~" + std::to_string(token_limit) + " tokens).";
    if (!out.full_log_path.empty()) out.content += " Full output saved at " + out.full_log_path + ".";
    out.content += " Request a narrower range if needed.]";
    out.truncated = true;
    return out;
}

}  // namespace

// ---------------------------------------------------------------------------
// Public surface.

GitTools::GitTools(std::filesystem::path workspace_root, std::filesystem::path log_dir)
    : workspace_root_(std::move(workspace_root)), log_dir_(std::move(log_dir)) {}

bool GitTools::external_available() {
    return !git_exe().empty();
}

ToolOutput GitTools::inspect(const std::string& operation, const std::string& path, const std::string& rev,
                             int limit, int start_line, GitBackend backend,
                             const std::atomic<bool>* cancel, Clock::time_point deadline) const {
    ToolOutput res;
    if (cancel != nullptr && cancel->load(std::memory_order_acquire))
        return {false, "error: cancelled", false, {}};
    if (workspace_root_.empty()) return {false, "error: no workspace selected", false, {}};
    std::error_code ec;
    if (!fs::exists(workspace_root_ / ".git", ec))
        return {false, "error: the workspace is not a Git repository", false, {}};

    Job job;
    job.operation = operation;
    job.path = path;
    job.rev = rev.empty() ? "HEAD" : rev;
    job.limit = limit > 0 ? std::min(limit, 200) : kDefaultLimit;
    job.start_line = start_line;

    bool internal_attempted = false;
    InternalOutcome in;
    if (backend != GitBackend::External) {
        internal_attempted = true;
        in = internal_run(workspace_root_, job, cancel, deadline);
        if (in.ok) {
            res.ok = true;
            res.content = in.text;
            return res;
        }
        if (!in.unavailable || backend == GitBackend::Internal)
            return {false, "error: " + (in.error.empty() ? std::string("internal Git backend failed") : in.error),
                    false, {}};
        // unavailable -> fall through to the external backend (Auto only)
    }

    ExternalOutcome ex = external_run(workspace_root_, job, cancel, deadline);
    if (ex.ok) {
        res.ok = true;
        res.content = ex.text;
        return res;
    }
    if (ex.unavailable && internal_attempted && in.unavailable)
        return {false,
                "error: no usable Git backend: " + in.error + "; external git.exe not found",
                false, {}};
    return {false, "error: " + (ex.error.empty() ? std::string("external Git backend failed") : ex.error),
            false, {}};
}

ToolOutput GitTools::execute(const ParsedToolCall& call, const JsonValue& parsed_args,
                             int output_token_limit, const std::atomic<bool>* cancel,
                             Clock::time_point deadline, GitBackend backend,
                             bool enable_triage) const {
    static const std::vector<std::string> kOps = {"status", "diff",  "staged_diff",
                                                  "log",    "show",  "blame",
                                                  "branches"};
    const JsonValue* op = parsed_args.get("operation");
    if (op == nullptr || !op->is_string() ||
        std::find(kOps.begin(), kOps.end(), op->s) == kOps.end())
        return {false, "error: invalid or missing operation", false, {}};

    std::string path;
    if (const JsonValue* pv = parsed_args.get("path")) {
        if (!pv->is_string()) return {false, "error: path must be a string", false, {}};
        if (pv->s.find('\0') != std::string::npos) return {false, "error: path contains NUL", false, {}};
        if (!pv->s.empty()) {
            fs::path p = wide_of(pv->s);
            if (p.has_root_path()) return {false, "error: path must be workspace-relative", false, {}};
            p = p.lexically_normal();
            const fs::path full = workspace_root_ / p;
            if (!guardrails::within(workspace_root_, full))
                return {false, "error: path outside the workspace", false, {}};
            path = u8(p.generic_u8string());
        }
    }

    std::string rev = "HEAD";
    if (const JsonValue* rv = parsed_args.get("rev")) {
        if (!rv->is_string() || rv->s.empty())
            return {false, "error: rev must be a non-empty string", false, {}};
        if (rv->s.size() > 512 || rv->s[0] == '-' ||
            std::any_of(rv->s.begin(), rv->s.end(),
                        [](unsigned char c) { return c < 0x20 || c == 0x7f; }))
            return {false, "error: unsafe revision specifier", false, {}};
        if (op->s == "blame")
            return {false, "error: blame inspects HEAD only; omit the rev argument", false, {}};
        rev = rv->s;
    }

    int limit = 0;
    if (const JsonValue* lv = parsed_args.get("limit")) {
        if (!lv->is_int()) return {false, "error: limit must be an integer", false, {}};
        limit = static_cast<int>(std::clamp(lv->i, int64_t{1}, int64_t{200}));
    }
    int start_line = 0;
    if (const JsonValue* sv = parsed_args.get("start_line")) {
        if (!sv->is_int() || sv->i < 1) return {false, "error: start_line must be >= 1", false, {}};
        start_line = static_cast<int>(std::min<int64_t>(sv->i, 10000000));
    }

    ToolOutput raw = inspect(op->s, path, rev, limit, start_line, backend, cancel, deadline);
    if (!raw.ok) return raw;
    std::string status;
    std::string content = raw.content;
    if (enable_triage) {
        if (const auto triage = summarize_git_output(op->s, raw.content); !triage.summary.empty()) {
            content = triage.summary + "\n" + raw.content;
            status = triage.status;
        }
    }
    ToolOutput out = apply_budget(content, call.call_id, output_token_limit, workspace_root_, log_dir_);
    out.review_status = std::move(status);
    return out;
}

// ---------------------------------------------------------------------------
// TOOL-04: Git changes - stage, unstage, commit, branch creation.
//
// libgit2 only, in-process at the workspace root. git.exe is never used for
// mutations, there is no network code path (no push/fetch/pull), and refs are
// only ever created - never moved, deleted or force-updated. Destructive and
// network Git actions stay behind the separately gated shell tool.
//
// Every request is validated twice: preview() renders the exact target and
// resulting change for the approval dialog (read-only), and execute()
// re-validates and re-checks repository state before mutating anything.

GitChangeTools::GitChangeTools(std::filesystem::path workspace_root)
    : workspace_root_(std::move(workspace_root)) {}

namespace {

struct ChangeJob {
    std::string operation;  // stage|unstage|commit|branch
    std::vector<std::string> paths;
    std::string message;  // commit only
    std::string branch;   // branch only
    std::string rev = "HEAD";
};

bool has_control_char(std::string_view s) {
    return std::any_of(s.begin(), s.end(),
                       [](unsigned char c) { return c < 0x20 || c == 0x7f; });
}

std::string trimmed_copy(std::string_view s) {
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return std::string(s.substr(b, e - b));
}

// Validates and normalizes one git_change request. `err` explains the first
// problem found; the model gets it verbatim (mirrors GitTools::execute()).
std::optional<ChangeJob> normalize_change(const fs::path& workspace_root,
                                          const JsonValue& args, std::string& err) {
    static const std::vector<std::string> kOps = {"stage", "unstage", "commit", "branch"};
    ChangeJob job;
    const JsonValue* op = args.get("operation");
    if (op == nullptr || !op->is_string() ||
        std::find(kOps.begin(), kOps.end(), op->s) == kOps.end()) {
        err = "invalid or missing operation";
        return std::nullopt;
    }
    job.operation = op->s;
    const bool wants_paths = job.operation == "stage" || job.operation == "unstage";

    const JsonValue* pv = args.get("paths");
    const JsonValue* mv = args.get("message");
    const JsonValue* bv = args.get("branch");
    const JsonValue* rv = args.get("rev");

    // Strict operation/argument pairing: a stray argument means the model is
    // confused about what it asked for; say so instead of guessing.
    if (!wants_paths && pv != nullptr && !pv->s.empty()) {
        err = "paths applies to stage/unstage only";
        return std::nullopt;
    }
    if (job.operation != "commit" && mv != nullptr && !mv->s.empty()) {
        err = "message applies to commit only";
        return std::nullopt;
    }
    if (job.operation != "branch" && bv != nullptr && !bv->s.empty()) {
        err = "branch applies to the branch operation only";
        return std::nullopt;
    }
    if (job.operation != "branch" && rv != nullptr) {
        err = "rev applies to the branch operation only";
        return std::nullopt;
    }

    if (wants_paths) {
        if (pv == nullptr || !pv->is_string() || pv->s.find('\0') != std::string::npos) {
            err = "stage/unstage requires a non-empty paths string";
            return std::nullopt;
        }
        // Newline-separated workspace-relative paths.
        size_t at = 0;
        while (true) {
            const auto nl = pv->s.find('\n', at);
            const std::string part = trimmed_copy(std::string_view(pv->s).substr(
                at, nl == std::string::npos ? std::string::npos : nl - at));
            const bool last = nl == std::string::npos;
            if (part.empty()) {
                if (!last) {
                    err = "empty path in paths";
                    return std::nullopt;
                }
                break;
            }
            if (has_control_char(part)) {
                err = "path contains a control character";
                return std::nullopt;
            }
            if (part.starts_with('-')) {
                err = "path must not start with '-'";
                return std::nullopt;
            }
            fs::path p = wide_of(part);
            if (p.has_root_path()) {
                err = "path must be workspace-relative";
                return std::nullopt;
            }
            p = p.lexically_normal();
            const std::string generic = u8(p.generic_u8string());
            if (generic.starts_with("..") || generic == ".git" || generic.starts_with(".git/")) {
                err = "path must stay inside the workspace and away from .git";
                return std::nullopt;
            }
            const fs::path full = workspace_root / p;
            if (!guardrails::within(workspace_root, full)) {
                err = "path outside the workspace";
                return std::nullopt;
            }
            if (std::find(job.paths.begin(), job.paths.end(), generic) == job.paths.end())
                job.paths.push_back(generic);
            if (nl == std::string::npos) break;
            at = nl + 1;
        }
        if (job.paths.empty()) {
            err = "stage/unstage requires at least one path";
            return std::nullopt;
        }
    }

    if (job.operation == "commit") {
        if (mv == nullptr || !mv->is_string() || mv->s.find('\0') != std::string::npos) {
            err = "commit requires a message string";
            return std::nullopt;
        }
        job.message = trimmed_copy(mv->s);
        if (job.message.empty()) {
            err = "commit message must not be empty";
            return std::nullopt;
        }
        if (job.message.size() > 65536) {
            err = "commit message too large (64 KiB limit)";
            return std::nullopt;
        }
    }

    if (job.operation == "branch") {
        if (bv == nullptr || !bv->is_string() || bv->s.find('\0') != std::string::npos) {
            err = "branch requires a name string";
            return std::nullopt;
        }
        job.branch = trimmed_copy(bv->s);
        if (job.branch.empty()) {
            err = "branch name must not be empty";
            return std::nullopt;
        }
        if (job.branch.size() > 512 || job.branch.starts_with('-') ||
            job.branch.starts_with("refs/") || has_control_char(job.branch) ||
            job.branch.find_first_of("~^:?*[\\") != std::string::npos ||
            job.branch.find("..") != std::string::npos ||
            job.branch.find("@{") != std::string::npos ||
            job.branch.front() == '/' || job.branch.back() == '/' ||
            job.branch.back() == '.' || job.branch.find("//") != std::string::npos ||
            job.branch.ends_with(".lock")) {
            err = "invalid branch name";
            return std::nullopt;
        }
        int valid = 0;
        const std::string full = "refs/heads/" + job.branch;
        if (git_reference_name_is_valid(&valid, full.c_str()) != 0 || valid != 1) {
            err = "invalid branch name";
            return std::nullopt;
        }
        if (rv != nullptr) {
            if (!rv->is_string() || rv->s.empty()) {
                err = "rev must be a non-empty string";
                return std::nullopt;
            }
            if (rv->s.size() > 512 || rv->s[0] == '-' || has_control_char(rv->s)) {
                err = "unsafe revision specifier";
                return std::nullopt;
            }
            job.rev = rv->s;
        }
    }
    return job;
}

// Repository context shared by preview() and execute(): opened at the
// workspace root, no search upwards, and refusing in-progress operations.
struct ChangeRepo {
    RepoHandle handle;
    git_repository* r = nullptr;
    bool unborn = false;
    RefPtr head;          // valid when !unborn
    CommitPtr parent;     // HEAD commit, valid when !unborn
    TreePtr head_tree_obj;  // HEAD's tree, valid when !unborn
    std::string branch;
    std::string err;

    bool open(const fs::path& root) {
        if (handle.bad) {
            err = "libgit2 could not initialize";
            return false;
        }
        const int rc = git_repository_open_ext(&handle.repo, utf8_of(root).c_str(),
                                               GIT_REPOSITORY_OPEN_NO_SEARCH, nullptr);
        if (rc < 0) {
            err = "workspace is not a Git repository: " + libgit2_err();
            return false;
        }
        r = handle.repo;
        std::error_code ec;
        const char* wd = git_repository_workdir(r);
        if (wd == nullptr || !fs::equivalent(root, wide_of(wd), ec)) {
            err = "workspace is not the repository root";
            return false;
        }
        if (git_repository_state(r) != GIT_REPOSITORY_STATE_NONE) {
            err = "a Git operation is in progress; finish or abort it first";
            return false;
        }
        const int hrc = git_repository_head(&head.p, r);
        if (hrc == GIT_EUNBORNBRANCH) {
            unborn = true;
            // Name the branch HEAD will point at once the first commit lands.
            RefPtr sym;
            if (git_reference_lookup(&sym.p, r, "HEAD") == 0 &&
                git_reference_type(sym.p) == GIT_REFERENCE_SYMBOLIC) {
                const char* target = git_reference_symbolic_target(sym.p);
                const std::string t = target != nullptr ? target : "";
                constexpr std::string_view prefix = "refs/heads/";
                if (t.starts_with(prefix)) branch = t.substr(prefix.size());
            }
            if (branch.empty()) branch = "(unnamed)";
            return true;
        }
        if (hrc < 0) {
            err = "cannot read HEAD: " + libgit2_err();
            return false;
        }
        const char* name = git_reference_shorthand(head.p);
        branch = name != nullptr ? name : "HEAD";
        if (git_commit_lookup(&parent.p, r, git_reference_target(head.p)) < 0) {
            err = "cannot read the HEAD commit: " + libgit2_err();
            return false;
        }
        if (git_commit_tree(&head_tree_obj.p, parent.p) < 0) {
            err = "cannot read the HEAD tree: " + libgit2_err();
            return false;
        }
        return true;
    }

    git_tree* head_tree() const { return head_tree_obj.p; }
};

// Index entry positions whose path equals `path` or lies under it. One scan
// per call; the index is free of conflicts by the time this runs.
std::vector<size_t> index_positions_under(git_index* index, const std::string& path) {
    std::vector<size_t> out;
    const size_t count = git_index_entrycount(index);
    out.reserve(std::min<size_t>(count, 64));
    for (size_t i = 0; i < count; ++i) {
        const git_index_entry* e = git_index_get_byindex(index, i);
        if (e == nullptr || e->path == nullptr) continue;
        const std::string ep(e->path);
        if (ep == path || (ep.size() > path.size() && ep.starts_with(path + "/")))
            out.push_back(i);
    }
    return out;
}

// Expands one requested path to the regular files it covers (the path itself
// when it is a file; every regular file under it when it is a directory).
// Bounded; .git trees are never descended into.
bool expand_stage_path(const fs::path& root, const std::string& path,
                       std::vector<std::string>& files, std::string& err) {
    const fs::path full = root / wide_of(path);
    std::error_code ec;
    // Probe existence first: MSVC's status queries report a nonexistent path
    // as an error, which must not be confused with a real failure such as a
    // permission problem. A path that is simply gone stays a request so a
    // tracked deletion can be staged; execute() and preview() judge by index
    // state and reject untracked-and-missing paths.
    const bool exists = fs::exists(full, ec);
    if (ec) {
        err = "cannot inspect '" + path + "': " + ec.message();
        return false;
    }
    if (!exists) {
        files.push_back(path);
        return true;
    }
    const bool is_file = fs::is_regular_file(full, ec);
    const bool is_dir = fs::is_directory(full, ec);
    if (ec) {
        err = "cannot inspect '" + path + "': " + ec.message();
        return false;
    }
    if (is_file) {
        files.push_back(path);
        return true;
    }
    if (is_dir) {
        constexpr size_t kMaxFiles = 5000;
        for (auto it = fs::recursive_directory_iterator(full, fs::directory_options::skip_permission_denied, ec);
             it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (ec) {
                err = "cannot scan '" + path + "': " + ec.message();
                return false;
            }
            const auto& entry = *it;
            if (entry.is_directory()) {
                if (entry.path().filename() == ".git")
                    it.disable_recursion_pending();  // never descend into .git trees
                continue;
            }
            if (!entry.is_regular_file()) continue;
            if (files.size() >= kMaxFiles) {
                err = "more than 5000 files under '" + path + "'; stage narrower paths";
                return false;
            }
            files.push_back(rel_posix(entry.path(), root));
        }
        return true;
    }
    // Exists but neither a regular file nor a directory: kept as a request;
    // execute() and preview() judge it by index state.
    files.push_back(path);
    return true;
}

// Word for the change one file undergoes when staged, computed from the
// index position and status flags before the index write so the approval
// text and the result agree.
std::string stage_change_word(git_repository* r, git_index* index, const std::string& path) {
    size_t at = 0;
    if (git_index_find(&at, index, path.c_str()) != 0)
        return "new file";  // not tracked yet: staging records it as new
    unsigned int flags = 0;
    const int rc = git_status_file(&flags, r, path.c_str());
    if (rc < 0) return "staged";
    if (flags & GIT_STATUS_WT_DELETED) return "deleted file";
    if (flags & GIT_STATUS_WT_MODIFIED) return "modified file";
    if (flags & GIT_STATUS_WT_TYPECHANGE) return "type change";
    if (flags & (GIT_STATUS_INDEX_NEW | GIT_STATUS_INDEX_MODIFIED |
                 GIT_STATUS_INDEX_DELETED | GIT_STATUS_INDEX_TYPECHANGE))
        return "already staged";
    return "no change";
}

std::string subject_first_line(std::string_view s) {
    const auto nl = s.find('\n');
    std::string out(s.substr(0, nl == std::string::npos ? s.size() : nl));
    if (out.size() > 120) {
        out.resize(119);
        out += "...";
    }
    return out;
}

// Short label for one staged change (HEAD -> index).
std::string delta_word(int status) {
    switch (status) {
        case GIT_DELTA_ADDED: return "A";
        case GIT_DELTA_DELETED: return "D";
        case GIT_DELTA_MODIFIED: return "M";
        case GIT_DELTA_RENAMED: return "R";
        case GIT_DELTA_COPIED: return "C";
        case GIT_DELTA_TYPECHANGE: return "T";
        case GIT_DELTA_UNMODIFIED: return " ";
        default: return "?";
    }
}

std::string diff_path(const git_diff_delta* d) {
    if (d->new_file.path != nullptr) return d->new_file.path;
    return d->old_file.path != nullptr ? d->old_file.path : "";
}

// HEAD -> index diff: what a commit would actually record.
int staged_diff(ChangeRepo& repo, git_index* index, DiffPtr& out) {
    git_diff_options opts = GIT_DIFF_OPTIONS_INIT;
    opts.flags |= GIT_DIFF_INCLUDE_TYPECHANGE;
    return git_diff_tree_to_index(&out.p, repo.r, repo.head_tree(), index, &opts);
}

}  // namespace

ChangePreview GitChangeTools::preview(const fs::path& workspace_root, const JsonValue& args) {
    ChangePreview pv;
    std::string nerr;
    const auto job = normalize_change(workspace_root, args, nerr);
    if (!job) {
        pv.error = nerr;
        return pv;
    }
    // Writable-workspace precondition, same rule as the other write tools.
    if (!guardrails::writable(workspace_root, workspace_root)) {
        pv.error = "Guardrails: read-only workspace";
        return pv;
    }
    ChangeRepo repo;
    if (!repo.open(workspace_root)) {
        pv.error = repo.err;
        return pv;
    }

    Owned<git_index, git_index_free> index;
    const bool index_op = job->operation == "stage" || job->operation == "unstage" ||
                          job->operation == "commit";
    if (index_op) {
        if (git_repository_index(&index.p, repo.r) < 0) {
            pv.error = "cannot open the index: " + libgit2_err();
            return pv;
        }
        if (git_index_has_conflicts(index.p)) {
            pv.error = "the index has unresolved merge conflicts; resolve them first";
            return pv;
        }
    }

    if (job->operation == "stage") {
        std::vector<std::string> files;
        for (const auto& path : job->paths) {
            std::string eerr;
            if (!expand_stage_path(workspace_root, path, files, eerr)) {
                pv.error = eerr;
                return pv;
            }
        }
        if (files.empty()) {
            pv.error = "none of the requested paths exist in the workspace";
            return pv;
        }
        std::string text = "stage " + std::to_string(files.size()) + " file(s):\n";
        constexpr size_t kShown = 20;
        size_t would_stage = 0;
        for (size_t i = 0; i < files.size() && i < kShown; ++i) {
            std::error_code ec;
            const fs::path full = workspace_root / wide_of(files[i]);
            const bool exists = fs::exists(full, ec);
            if (ec) {
                pv.error = "cannot inspect '" + files[i] + "'";
                return pv;
            }
            if (!exists) {
                size_t at = 0;
                if (git_index_find(&at, index.p, files[i].c_str()) != 0) {
                    pv.error = "'" + files[i] + "' is not tracked and does not exist";
                    return pv;
                }
                // Tracked but gone from the worktree: the removal gets staged.
                text += "  " + files[i] + ": deleted file -> removal staged\n";
                ++would_stage;
                continue;
            }
            const std::string word = stage_change_word(repo.r, index.p, files[i]);
            text += "  " + files[i] + ": " +
                    (word == "no change" ? std::string("unchanged (staging is a no-op)")
                                         : word + " -> staged") + "\n";
            if (word != "no change")
                ++would_stage;
        }
        if (files.size() > kShown)
            text += "  (+" + std::to_string(files.size() - kShown) + " more)\n";
        // Mirror execute(): an all-unchanged request is refused, not approved.
        if (would_stage == 0) {
            pv.error = "nothing to stage";
            return pv;
        }
        pv.ok = true;
        pv.text = text;
        return pv;
    }

    if (job->operation == "unstage") {
        std::string text = "unstage:\n";
        size_t shown = 0, hidden = 0, total = 0;
        for (const auto& path : job->paths) {
            const auto positions = index_positions_under(index.p, path);
            if (positions.empty()) {
                text += "  " + path + ": nothing staged\n";
                continue;
            }
            std::vector<std::string> seen;
            for (const size_t pos : positions) {
                const git_index_entry* e = git_index_get_byindex(index.p, pos);
                if (e == nullptr || e->path == nullptr) continue;
                const std::string ep(e->path);
                if (std::find(seen.begin(), seen.end(), ep) == seen.end()) {
                    seen.push_back(ep);
                    git_tree_entry* te = nullptr;
                    const bool in_head = repo.head_tree() != nullptr &&
                                        git_tree_entry_bypath(&te, repo.head_tree(), ep.c_str()) == 0;
                    // Only entries that actually differ from HEAD are "staged".
                    const bool differs = !in_head ||
                        !git_oid_equal(&e->id, git_tree_entry_id(te));
                    if (te != nullptr) git_tree_entry_free(te);
                    if (!differs) {
                        text += "  " + ep + ": matches HEAD (nothing to unstage)\n";
                        continue;
                    }
                    ++total;
                    if (shown < 20) {
                        ++shown;
                        text += in_head
                                    ? "  " + ep + ": staged change -> restored to the HEAD version\n"
                                    : "  " + ep + ": staged new file -> removed from the index (untracked again)\n";
                    } else {
                        ++hidden;
                    }
                }
            }
        }
        if (total == 0) {
            pv.error = "nothing is staged for the requested paths";
            return pv;
        }
        if (hidden > 0)
            text += "  (+" + std::to_string(hidden) + " more)\n";
        pv.ok = true;
        pv.text = text;
        return pv;
    }

    if (job->operation == "commit") {
        DiffPtr diff;
        if (staged_diff(repo, index.p, diff) < 0) {
            pv.error = "cannot read the staged changes: " + libgit2_err();
            return pv;
        }
        const size_t total = git_diff_num_deltas(diff.p);
        if (total == 0) {
            pv.error = "nothing staged";
            return pv;
        }
        std::string text = "commit on " +
                           (repo.unborn ? std::string("unborn branch '") : std::string("branch '")) +
                           repo.branch + "':\n";
        constexpr size_t kShown = 20;
        const size_t shown = std::min(total, kShown);
        for (size_t i = 0; i < shown; ++i) {
            const git_diff_delta* d = git_diff_get_delta(diff.p, i);
            if (d == nullptr) continue;
            text += "  " + delta_word(d->status) + " " + diff_path(d) + "\n";
        }
        if (total > kShown)
            text += "  (+" + std::to_string(total - kShown) + " more)\n";
        const size_t lines = std::count(job->message.begin(), job->message.end(), '\n') + 1;
        text += "  message subject: \"" + subject_first_line(job->message) + "\" (" +
                std::to_string(lines) + " line(s))\n";
        pv.ok = true;
        pv.text = text;
        return pv;
    }

    // branch
    ObjPtr obj;
    const int rc = git_revparse_single(&obj.p, repo.r, job->rev.c_str());
    if (rc < 0) {
        pv.error = "cannot resolve '" + job->rev + "': " + libgit2_err();
        return pv;
    }
    ObjPtr peeled;
    if (git_object_peel(&peeled.p, obj.p, GIT_OBJECT_COMMIT) < 0) {
        pv.error = "'" + job->rev + "' is not a commit";
        return pv;
    }
    CommitPtr commit;
    if (git_commit_lookup(&commit.p, repo.r, git_object_id(peeled.p)) < 0) {
        pv.error = "cannot read the commit for '" + job->rev + "'";
        return pv;
    }
    const std::string full = "refs/heads/" + job->branch;
    RefPtr existing;
    const int lrc = git_reference_lookup(&existing.p, repo.r, full.c_str());
    if (lrc == 0) {
        pv.error = "branch '" + job->branch +
                   "' already exists; this tool never moves or deletes refs";
        return pv;
    }
    if (lrc != GIT_ENOTFOUND) {
        pv.error = "cannot check for an existing branch: " + libgit2_err();
        return pv;
    }
    const char* summary = git_commit_summary(commit.p);
    pv.ok = true;
    pv.text = "create branch '" + job->branch + "' at " + oid12(*git_commit_id(commit.p)) +
              (summary != nullptr ? " (\"" + std::string(summary) + "\")" : std::string()) +
              "\n  HEAD stays on '" + repo.branch + "'; no checkout is performed.\n";
    return pv;
}

ToolOutput GitChangeTools::execute(const ParsedToolCall& call, const JsonValue& parsed_args,
                                   int output_token_limit, const std::atomic<bool>* cancel,
                                   Clock::time_point deadline) const {
    std::string nerr;
    const auto job = normalize_change(workspace_root_, parsed_args, nerr);
    if (!job) return {false, "error: " + nerr, false, {}};
    if (!guardrails::writable(workspace_root_, workspace_root_))
        return {false, "error: Guardrails: read-only workspace", false, {}};
    if (cancel != nullptr && cancel->load(std::memory_order_acquire))
        return {false, "error: cancelled", false, {}};
    if (deadline <= Clock::now())
        return {false, "error: deadline reached", false, {}};

    ChangeRepo repo;
    if (!repo.open(workspace_root_)) return {false, "error: " + repo.err, false, {}};

    Owned<git_index, git_index_free> index;
    const bool index_op = job->operation == "stage" || job->operation == "unstage" ||
                          job->operation == "commit";
    if (index_op) {
        if (git_repository_index(&index.p, repo.r) < 0)
            return {false, "error: cannot open the index: " + libgit2_err(), false, {}};
        if (git_index_has_conflicts(index.p))
            return {false, "error: the index has unresolved merge conflicts; resolve them first",
                    false, {}};
    }

    const auto stopped = [&] {
        if (cancel != nullptr && cancel->load(std::memory_order_acquire)) return true;
        return deadline <= Clock::now();
    };
    const auto stop_msg = [&] {
        return cancel != nullptr && cancel->load(std::memory_order_acquire)
                   ? std::string("error: cancelled")
                   : std::string("error: deadline reached");
    };

    std::string text;

    if (job->operation == "stage") {
        std::vector<std::string> files;
        for (const auto& path : job->paths) {
            std::string eerr;
            if (!expand_stage_path(workspace_root_, path, files, eerr))
                return {false, "error: " + eerr, false, {}};
            if (stopped()) return {false, stop_msg(), false, {}};
        }
        size_t staged = 0;
        std::string lines;
        for (const auto& file : files) {
            const fs::path full = workspace_root_ / wide_of(file);
            std::error_code ec;
            if (fs::is_regular_file(full, ec)) {
                const std::string word = stage_change_word(repo.r, index.p, file);
                if (word == "no change")
                    continue;  // worktree already matches the index: nothing to record
                const int rc = git_index_add_bypath(index.p, file.c_str());
                if (rc < 0)
                    return {false, "error: cannot stage '" + file + "': " + libgit2_err(),
                            false, {}};
                lines += "  " + file + ": " + word + " -> staged\n";
                ++staged;
            } else {
                // Deleted from the worktree: stage the removal (git add semantics).
                const auto positions = index_positions_under(index.p, file);
                if (positions.empty())
                    return {false, "error: '" + file + "' is not tracked and does not exist",
                            false, {}};
                const int rc = git_index_remove(index.p, file.c_str(), 0);
                if (rc < 0)
                    return {false, "error: cannot stage the deletion of '" + file + "': " +
                                      libgit2_err(),
                            false, {}};
                lines += "  " + file + ": deleted file -> removal staged\n";
                ++staged;
            }
            if (stopped()) return {false, stop_msg(), false, {}};
        }
        if (staged == 0)
            return {false, "error: nothing to stage", false, {}};
        if (git_index_write(index.p) < 0)
            return {false, "error: cannot write the index: " + libgit2_err(), false, {}};
        text = "staged " + std::to_string(staged) + " path(s):\n" + lines +
               "Index updated. Unrelated staged work is untouched.\n";
    } else if (job->operation == "unstage") {
        size_t total = 0;
        std::string lines;
        for (const auto& path : job->paths) {
            if (stopped()) return {false, stop_msg(), false, {}};
            const auto positions = index_positions_under(index.p, path);
            std::vector<std::string> removed;
            for (const size_t pos : positions) {
                const git_index_entry* e = git_index_get_byindex(index.p, pos);
                if (e != nullptr && e->path != nullptr) {
                    const std::string ep(e->path);
                    if (std::find(removed.begin(), removed.end(), ep) == removed.end())
                        removed.push_back(ep);
                }
            }
            for (const auto& ep : removed) {
                // Entries that already match HEAD were never staged: skip them.
                size_t at = 0;
                const git_index_entry* ie = nullptr;
                if (git_index_find(&at, index.p, ep.c_str()) == 0)
                    ie = git_index_get_byindex(index.p, at);
                git_tree_entry* te = nullptr;
                const bool in_head = repo.head_tree() != nullptr &&
                                    git_tree_entry_bypath(&te, repo.head_tree(), ep.c_str()) == 0;
                if (in_head && ie != nullptr && git_oid_equal(&ie->id, git_tree_entry_id(te))) {
                    git_tree_entry_free(te);
                    continue;
                }
                const int rc = git_index_remove(index.p, ep.c_str(), 0);
                if (rc < 0 && rc != GIT_ENOTFOUND)
                    return {false, "error: cannot unstage '" + ep + "': " + libgit2_err(),
                            false, {}};
                if (in_head) {
                    // Tracked at HEAD: put the HEAD version back into the index.
                    git_index_entry ientry{};
                    ientry.id = *git_tree_entry_id(te);
                    ientry.mode = static_cast<uint32_t>(git_tree_entry_filemode(te));
                    ientry.path = ep.c_str();
                    const int arc = git_index_add(index.p, &ientry);
                    git_tree_entry_free(te);
                    if (arc < 0)
                        return {false, "error: cannot restore '" + ep + "': " + libgit2_err(),
                                false, {}};
                    lines += "  " + ep + ": restored to the HEAD version\n";
                } else {
                    if (te != nullptr) git_tree_entry_free(te);
                    lines += "  " + ep + ": removed from the index (untracked again)\n";
                }
                ++total;
            }
        }
        if (total == 0)
            return {false, "error: nothing is staged for the requested paths", false, {}};
        if (git_index_write(index.p) < 0)
            return {false, "error: cannot write the index: " + libgit2_err(), false, {}};
        text = "unstaged " + std::to_string(total) + " entr(y/ies):\n" + lines +
               "Index updated. Unrelated staged work is untouched.\n";
    } else if (job->operation == "commit") {
        Owned<git_signature, git_signature_free> sig;
        const int src = git_signature_default(&sig.p, repo.r);
        if (src == GIT_ENOTFOUND)
            return {false, "error: git user.name/user.email is not configured; "
                           "set it with git config",
                    false, {}};
        if (src < 0)
            return {false, "error: cannot read the commit identity: " + libgit2_err(), false, {}};
        DiffPtr diff;
        if (staged_diff(repo, index.p, diff) < 0)
            return {false, "error: cannot read the staged changes: " + libgit2_err(), false, {}};
        const size_t changed = git_diff_num_deltas(diff.p);
        if (changed == 0)
            return {false, "error: nothing staged (the index matches HEAD)", false, {}};
        git_oid tree_oid;
        if (git_index_write_tree(&tree_oid, index.p) < 0)
            return {false, "error: cannot build the commit tree: " + libgit2_err(), false, {}};
        TreePtr tree;
        if (git_tree_lookup(&tree.p, repo.r, &tree_oid) < 0)
            return {false, "error: cannot read the commit tree: " + libgit2_err(), false, {}};
        git_oid id;
        const int crc = git_commit_create_v(&id, repo.r, "HEAD", sig.p, sig.p, nullptr,
                                            job->message.c_str(), tree.p,
                                            repo.parent.p != nullptr ? 1 : 0, repo.parent.p);
        if (crc < 0)
            return {false, "error: commit failed: " + libgit2_err(), false, {}};
        text = "created commit " + oid12(id) + " on '" + repo.branch + "' (" +
               std::to_string(changed) + " file(s) changed):\n  message subject: \"" +
               subject_first_line(job->message) + "\"\n";
    } else {  // branch
        ObjPtr obj;
        const int rc = git_revparse_single(&obj.p, repo.r, job->rev.c_str());
        if (rc < 0)
            return {false, "error: cannot resolve '" + job->rev + "': " + libgit2_err(),
                    false, {}};
        ObjPtr peeled;
        if (git_object_peel(&peeled.p, obj.p, GIT_OBJECT_COMMIT) < 0)
            return {false, "error: '" + job->rev + "' is not a commit", false, {}};
        CommitPtr commit;
        if (git_commit_lookup(&commit.p, repo.r, git_object_id(peeled.p)) < 0)
            return {false, "error: cannot read the commit for '" + job->rev + "': " +
                               libgit2_err(),
                    false, {}};
        const std::string full = "refs/heads/" + job->branch;
        RefPtr existing;
        const int lrc = git_reference_lookup(&existing.p, repo.r, full.c_str());
        if (lrc == 0)
            return {false, "error: branch '" + job->branch +
                               "' already exists; this tool never moves or deletes refs",
                    false, {}};
        if (lrc != GIT_ENOTFOUND)
            return {false, "error: cannot check for an existing branch: " + libgit2_err(),
                    false, {}};
        RefPtr created;
        const int brc = git_branch_create(&created.p, repo.r, job->branch.c_str(), commit.p, 0);
        if (brc < 0)
            return {false, "error: cannot create branch '" + job->branch + "': " + libgit2_err(),
                    false, {}};
        const char* summary = git_commit_summary(commit.p);
        text = "created branch '" + job->branch + "' at " + oid12(*git_commit_id(commit.p)) +
               (summary != nullptr ? " (\"" + std::string(summary) + "\")" : std::string()) +
               "\nHEAD stays on '" + repo.branch + "'; no checkout was performed.\n";
    }

    return apply_budget(text, call.call_id, output_token_limit, workspace_root_, {});
}

}  // namespace helix
