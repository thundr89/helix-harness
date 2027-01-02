#include <windows.h>
#include <shlobj.h>
#include "local_process.hpp"
#include "translator.hpp"
#include <stdexcept>
#include <algorithm>
#include <memory>

namespace local {
using namespace std;
string utf8(const fs::path &p) {
    auto u = p.u8string();
    return {u.begin(), u.end()};
}
fs::path wide(const string &s) {
    return fs::path(u8string_view(reinterpret_cast<const char8_t *>(s.data()), s.size()));
}
namespace {
fs::path installed(const wchar_t *name) {
    PWSTR p = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &p)))
        return {};
    fs::path file = fs::path(p) / name;
    CoTaskMemFree(p);
    error_code ec;
    return fs::is_regular_file(file, ec) ? file : fs::path{};
}
wstring quote(const wstring &s) {
    if (s.find(L'\0') != s.npos)
        throw runtime_error("Invalid argument.");
    wstring out = L"\"";
    size_t slash = 0;
    for (wchar_t c : s) {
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
struct Handle {
    HANDLE value = nullptr;
    ~Handle() { close(); }
    void close() {
        if (value && value != INVALID_HANDLE_VALUE)
            CloseHandle(value);
        value = nullptr;
    }
};
fs::path bundledExe(const wchar_t *rel) {
    wchar_t buf[32768]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, 32768);
    if (!n || n >= 32768)
        return {};
    fs::path file = fs::path(buf).parent_path() / rel;
    error_code ec;
    return fs::is_regular_file(file, ec) ? file : fs::path{};
}
} // namespace
fs::path sevenZip() {
    return bundledExe(L"7zip\\7z.dll");
}
fs::path gitExe() { return installed(L"Git\\cmd\\git.exe"); }

static string runProcess(const fs::path &exe, const fs::path &cwd, const vector<wstring> &args,
                         size_t limit) {
    wstring cmd = quote(exe.native());
    for (auto &a : args)
        cmd += L" " + quote(a);
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    Handle output, writer, sink, job;
    if (!CreatePipe(&output.value, &writer.value, &sa, 0) ||
        !SetHandleInformation(output.value, HANDLE_FLAG_INHERIT, 0))
        throw runtime_error("Cannot create output pipe.");
    sink.value = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                             OPEN_EXISTING, 0, nullptr);
    job.value = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION policy{};
    policy.BasicLimitInformation.LimitFlags =
        JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_JOB_MEMORY;
    policy.JobMemoryLimit = 1024ull * 1024 * 1024;
    if (!job.value ||
        !SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &policy, sizeof(policy)))
        throw runtime_error("Cannot limit helper process.");
    STARTUPINFOW si{sizeof(si)};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = writer.value;
    si.hStdInput = sink.value;
    const bool pushing = exe == gitExe() && std::find(args.begin(), args.end(), L"push") != args.end();
    si.hStdError = pushing ? writer.value : sink.value;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED,
                        nullptr, cwd.c_str(), &si, &pi))
        throw runtime_error("Cannot start installed tool.");
    Handle process{pi.hProcess}, thread{pi.hThread};
    if (!AssignProcessToJobObject(job.value, pi.hProcess) || ResumeThread(pi.hThread) == DWORD(-1)) {
        TerminateProcess(pi.hProcess, 1);
        throw runtime_error("Cannot start confined process.");
    }
    writer.close();
    string result;
    auto start = GetTickCount64();
    for (;;) {
        if (GetTickCount64() - start > (pushing ? 900000 : 20000))
            throw runtime_error("Tool timed out.");
        DWORD available = 0, n = 0;
        if (!PeekNamedPipe(output.value, nullptr, 0, nullptr, &available, nullptr))
            break;
        if (!available) {
            if (WaitForSingleObject(pi.hProcess, 8) == WAIT_OBJECT_0) {
                if (!PeekNamedPipe(output.value, nullptr, 0, nullptr, &available, nullptr) || !available)
                    break;
            } else
                continue;
        }
        char buffer[32768];
        if (!ReadFile(output.value, buffer, min<DWORD>(sizeof(buffer), available), &n, nullptr) || !n)
            break;
        if (result.size() + n > limit)
            throw runtime_error("Output exceeds the preview limit.");
        result.append(buffer, n);
    }
    DWORD code = 0;
    if (WaitForSingleObject(pi.hProcess, 1000) != WAIT_OBJECT_0 || !GetExitCodeProcess(pi.hProcess, &code) ||
        code)
        throw runtime_error(exe.filename() == L"python.exe" ? "MCP failed. Check dev/mcp/requirements.txt and paths." :
                            exe == sevenZip()
                                ? "7-Zip cannot read this archive or member. Check encryption and format."
                                : pushing && !result.empty() ? result
                                : "Git failed. Check repository, identity and permissions.");
    return result;
}

string run(const fs::path &exe, const fs::path &cwd, const vector<wstring> &args, size_t limit) {
#ifdef HELIX_ARCHIVE_FIXTURE_WRITER
    if (!exe.empty() && exe == installed(L"7-Zip\\7z.exe")) return runProcess(exe,cwd,args,limit);
#endif
    if (exe.empty() || exe != gitExe())
        throw runtime_error("Install Git for Windows in Program Files.");
    return runProcess(exe, cwd, args, limit);
}

string mcpConfig(const fs::path &python, const fs::path &server, const fs::path &workspace,
                 const fs::path &model, const fs::path &cli, const wstring &client) {
    if (!model.native().starts_with(L"lmstudio:") && (!model.is_absolute() || !fs::is_regular_file(model)))
        throw runtime_error("Select a Basalt model or enter lmstudio:MODEL_ID.");
    for (auto &path : {python,server,cli})
        if (!path.is_absolute() || !fs::is_regular_file(path))
            throw runtime_error("Select existing absolute paths for Python, server, model and CLI.");
    if (!workspace.is_absolute() || !fs::is_directory(workspace) || workspace == workspace.root_path())
        throw runtime_error("Select a project directory.");
    if (python.filename() != L"python.exe" || cli.filename() != L"helix_agent_cli.exe")
        throw runtime_error("Select python.exe and helix_agent_cli.exe.");
    return runProcess(python,server.parent_path(),{L"-I",L"-X",L"utf8",server.native(),
        L"--workspace",workspace.native(),L"--model",model.native(),L"--cli",cli.native(),
        L"--config",client},65536);
}

string translate(const string &text, bool toLocal, const atomic_bool *cancel, TranslationPack pack) {
#ifdef HELIX_NATIVE_TRANSLATOR
    return translateNative(text, toLocal, cancel, pack);
#else
    throw runtime_error("Install the native translation dependencies and the local translation models (see dev/translation/README.md).");
#endif
}
} // namespace local
