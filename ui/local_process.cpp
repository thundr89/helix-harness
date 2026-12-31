#include <windows.h>
#include <shlobj.h>
#include "local_process.hpp"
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
    auto bundled = bundledExe(L"7zip\\7z.exe");
    return !bundled.empty() ? bundled : installed(L"7-Zip\\7z.exe");
}
fs::path gitExe() { return installed(L"Git\\cmd\\git.exe"); }

static string runProcess(const fs::path &exe, const fs::path &cwd, const vector<wstring> &args,
                         size_t limit, const string *input = nullptr) {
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
    policy.JobMemoryLimit = (input ? 2048ull : 1024ull) * 1024 * 1024;
    if (!job.value ||
        !SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &policy, sizeof(policy)))
        throw runtime_error("Cannot limit helper process.");
    STARTUPINFOW si{sizeof(si)};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = writer.value;
    si.hStdInput = sink.value;
    Handle reader, sender;
    if (input) {
        DWORD written = 0;
        if (input->size() > 8192 || !CreatePipe(&reader.value, &sender.value, &sa, 16384) ||
            !WriteFile(sender.value, input->data(), DWORD(input->size()), &written, nullptr) ||
            written != input->size())
            throw runtime_error("Cannot prepare the local translation input.");
        sender.close();
        si.hStdInput = reader.value;
    }
    si.hStdError = sink.value;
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
        if (GetTickCount64() - start > 20000)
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
        throw runtime_error(input ? "Local translator failed (" + to_string(code) + "). Check dev/translation/README.md." : exe == sevenZip()
                                ? "7-Zip cannot read this archive or member. Check encryption and format."
                                : "Git failed. Check repository, identity and permissions.");
    return result;
}

string run(const fs::path &exe, const fs::path &cwd, const vector<wstring> &args, size_t limit) {
    if (exe.empty() || (exe != gitExe() && exe != sevenZip()))
        throw runtime_error("Install Git for Windows or 7-Zip in Program Files.");
    return runProcess(exe, cwd, args, limit);
}

string translate(const string &text, bool toHungarian) {
#ifdef HELIX_TRANSLATOR_PYTHON
    auto script = bundledExe(L"helix_translate.py");
    if (!script.empty())
        return runProcess(wide(HELIX_TRANSLATOR_PYTHON), script.parent_path(),
                          {L"-I", script.native(), toHungarian ? L"en-hu" : L"hu-en"}, 65536, &text);
#endif
    throw runtime_error("Rebuild with Python 3 and install the local translation models.");
}
} // namespace local
