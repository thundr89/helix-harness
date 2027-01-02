#include "helix/shell_tools.hpp"
#include "helix/build_triage.hpp"
#include "helix/cpu_ranker.hpp"
#include <nlohmann/json.hpp>
#include <numeric>
#include <mutex>
#include "helix/guardrails.hpp"
#include <algorithm>
#include <fstream>
#include <sstream>
#include <map>
#include <set>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <userenv.h>
#include <sddl.h>
#include <shlobj.h>
#endif

namespace helix {
namespace fs = std::filesystem;
namespace {
using namespace std;
using Clock = ShellTools::Clock;
string field(const JsonValue &args, const char *key) {
    auto v = args.get(key);
    return v && v->is_string() ? v->s : string{};
}
#ifdef _WIN32
// The console can emit arbitrary bytes. Never forward terminal controls, invalid
// UTF-8 or text direction overrides to the approval UI, transcript or model.
string displayText(const string &bytes) {
    if (bytes.empty())
        return {};
    wstring text(bytes.size(), 0);
    int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), int(bytes.size()), text.data(), int(text.size()));
    if (!n)
        return {};
    text.resize(n);
    for (auto &c : text) {
        if ((c < 32 && c != L'\n' && c != L'\t') || (c >= 127 && c <= 159) || (c >= 0x200b && c <= 0x200f) ||
            (c >= 0x2028 && c <= 0x202e) || (c >= 0x2060 && c <= 0x206f) || c == 0xfeff || c == 0x061c)
            c = L' ';
    }
    string out(text.size() * 3, 0);
    out.resize(
        WideCharToMultiByte(CP_UTF8, 0, text.data(), n, out.data(), int(out.size()), nullptr, nullptr));
    return out;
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
struct Sid {
    PSID value = nullptr;
    ~Sid() {
        if (value)
            FreeSid(value);
    }
};
struct Local {
    void *value = nullptr;
    ~Local() { LocalFree(value); }
};
struct Attributes {
    vector<unsigned char> data;
    LPPROC_THREAD_ATTRIBUTE_LIST list = nullptr;
    ~Attributes() {
        if (list)
            DeleteProcThreadAttributeList(list);
    }
};
void check(bool ok, const char *operation) {
    if (!ok) {
        auto e = GetLastError();
        throw runtime_error(string(operation) + " (Win32 " + to_string(e) + ")");
    }
}
fs::path known(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    if (FAILED(SHGetKnownFolderPath(id, 0, nullptr, &p)))
        throw runtime_error("Missing Windows folder.");
    fs::path result(p);
    CoTaskMemFree(p);
    return result;
}
fs::path newest(const fs::path &dir, const fs::path &suffix) {
    error_code ec;
    fs::path best;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        auto p = it->path();
        if (p > best && fs::exists(p / suffix, ec))
            best = p;
        ec.clear();
    }
    return best;
}
struct Tools {
    fs::path win = known(FOLDERID_Windows), system = known(FOLDERID_System), cmd = system / "cmd.exe";
    fs::path ps = system / "WindowsPowerShell/v1.0/powershell.exe";
    fs::path pf = known(FOLDERID_ProgramFiles), cmake = pf / "CMake/bin/cmake.exe",
             ctest = pf / "CMake/bin/ctest.exe";
    fs::path sdk = known(FOLDERID_ProgramFilesX86) / "Windows Kits/10";
    fs::path sdkVersion = newest(sdk / "Include", "um/Windows.h").filename();
    fs::path cuda = newest(pf / "NVIDIA GPU Computing Toolkit/CUDA", "bin/nvcc.exe");
    fs::path vulkan = newest(fs::path(L"C:\\VulkanSDK"), "Include/vulkan/vulkan.h");
    fs::path nmake, vc;
    Tools() {
        for (auto year : {"18", "2022"})
            for (auto edition : {"Community", "Professional", "Enterprise", "BuildTools"}) {
                auto vs = pf / "Microsoft Visual Studio" / year / edition;
                auto compiler = newest(vs / "VC/Tools/MSVC", "bin/Hostx64/x64/cl.exe");
                auto bin = compiler / "bin/Hostx64/x64/nmake.exe";
                if (!compiler.empty() && fs::is_regular_file(bin)) {
                    vc = compiler;
                    nmake = bin;
                    return;
                }
            }
    }
    bool ready() const {
        return !vc.empty() && !nmake.empty() && !sdkVersion.empty() && fs::is_regular_file(cmake) &&
               fs::is_regular_file(ctest);
    }
};
const Tools &tools() {
    static const Tools t;
    return t;
}
wstring paths(initializer_list<fs::path> values) {
    wstring out;
    for (auto &p : values) {
        if (p.empty())
            continue;
        if (!out.empty())
            out += L";";
        out += p.native();
    }
    return out;
}
vector<wchar_t> environment(const fs::path &box, wstring* searchPath = nullptr) {
    auto &t = tools();
    auto temp = box / "tmp", home = box / "home";
    auto inc = t.sdk / "Include" / t.sdkVersion, lib = t.sdk / "Lib" / t.sdkVersion;
    map<wstring, wstring> vars{{L"APPDATA", home.native()},
                               {L"COMSPEC", t.cmd.native()},
                               {L"HOME", home.native()},
                               {L"LOCALAPPDATA", home.native()},
                               {L"NUMBER_OF_PROCESSORS", L"4"},
                               {L"PATH", paths({t.system, t.win, t.cmake.parent_path()})},
                               {L"PATHEXT", L".COM;.EXE;.BAT;.CMD"},
                               {L"SYSTEMDRIVE", t.win.root_name().native()},
                               {L"SYSTEMROOT", t.win.native()},
                               {L"TEMP", temp.native()},
                               {L"TMP", temp.native()},
                               {L"USERPROFILE", home.native()},
                               {L"WINDIR", t.win.native()}};
    if (t.ready()) {
        vars[L"PATH"] += L";" + paths({t.vc / "bin/Hostx64/x64", t.sdk / "bin" / t.sdkVersion / "x64"});
        vars[L"INCLUDE"] = paths({t.vc / "include", inc / "ucrt", inc / "shared", inc / "um", inc / "winrt"});
        vars[L"LIB"] = paths({t.vc / "lib/x64", lib / "ucrt/x64", lib / "um/x64"});
        vars[L"CC"] = vars[L"CXX"] = L"cl.exe";
        if (!t.cuda.empty()) {
            vars[L"CUDA_PATH"] = t.cuda.native();
            vars[L"CUDAToolkit_ROOT"] = t.cuda.native();
            vars[L"PATH"] += L";" + (t.cuda / "bin").native();
            vars[L"INCLUDE"] += L";" + (t.cuda / "include").native();
            vars[L"LIB"] += L";" + (t.cuda / "lib/x64").native();
        }
        if (!t.vulkan.empty()) {
            vars[L"VULKAN_SDK"] = t.vulkan.native();
        }
    }
    if (searchPath) *searchPath = vars.at(L"PATH");
    vector<wchar_t> block;
    for (auto &[key, value] : vars) {
        auto pair = key + L"=" + value;
        block.insert(block.end(), pair.begin(), pair.end());
        block.push_back(0);
    }
    block.push_back(0);
    return block;
}
void removeTree(const fs::path &p, int depth = 0) {
    // No traversal through filesystem redirections created by a child.
    if (depth > 100)
        return;
    const auto attr = GetFileAttributesW(p.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES)
        return;
    if (!(attr & FILE_ATTRIBUTE_DIRECTORY)) {
        DeleteFileW(p.c_str());
        return;
    }
    if (!(attr & FILE_ATTRIBUTE_REPARSE_POINT)) {
        error_code ec;
        for (fs::directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec))
            removeTree(it->path(), depth + 1);
    }
    RemoveDirectoryW(p.c_str());
}
struct Box {
    Sid sid;
    fs::path path;
    wstring profile;
    ~Box() {
        if (!path.empty())
            removeTree(path);
        if (!profile.empty())
            DeleteAppContainerProfile(profile.c_str());
    }
    void create() {
        GUID id{};
        wchar_t uuid[40]{};
        if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, uuid, 40))
            throw runtime_error("Sandbox ID unavailable.");
        const auto name = L"Helix.Run." + wstring(uuid + 1, 36);
        auto hr = CreateAppContainerProfile(name.c_str(), L"Helix sandbox", L"Temporary isolated build",
                                            nullptr, 0, &sid.value);
        if (FAILED(hr))
            throw runtime_error("Cannot create AppContainer profile: " + to_string(hr));
        profile = name;
        LPWSTR str = nullptr;
        check(ConvertSidToStringSidW(sid.value, &str), "Sandbox SID");
        Local sidString{str};
        wstring sddl =
            L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;OW)(A;OICI;FA;;;" + wstring(str) + L")S:(ML;OICI;NW;;;LW)";
        Local descriptor;
        check(ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1,
                                                                   &descriptor.value, nullptr),
              "Sandbox ACL");
        SECURITY_ATTRIBUTES sa{sizeof(sa), descriptor.value, FALSE};
        const auto base = guardrails::sandbox();
        if (base.empty() || !guardrails::writable({}, base))
            throw runtime_error("No safe temporary directory.");
        fs::create_directories(base);
        auto p = base / name;
        if (!guardrails::within(base, p))
            throw runtime_error("Unsafe sandbox path.");
        check(CreateDirectoryW(p.c_str(), &sa), "Create sandbox");
        path = p;
        for (auto dir : {"src", "tmp", "home"})
            fs::create_directory(path / dir);
        fs::create_directories(path / "home" / "Packages" / name / "AC" / "Temp");
    }
};
void budget(const atomic<bool> &cancel, Clock::time_point end, ShellExecResult &result) {
    if (cancel.load()) {
        result.cancelled = true;
        throw runtime_error("Cancelled.");
    }
    if (Clock::now() >= end) {
        result.timed_out = true;
        throw runtime_error("Time limit reached.");
    }
}
void snapshot(const fs::path &root, const fs::path &dst, const atomic<bool> &cancel, Clock::time_point end,
              ShellExecResult &result) {
    static const set<wstring> ignored = {L".git",
                                         L".svn",
                                         L".hg",
                                         L".worktrees",
                                         L".venv",
                                         L"venv",
                                         L".vs",
                                         L"node_modules",
                                         L"build",
                                         L"out",
                                         L".helix_tool_logs",
                                         L".helix_traces",
                                         L".helix_sandbox_out",
                                         L".ssh",
                                         L".aws",
                                         L".azure",
                                         L".gnupg",
                                         L".npmrc",
                                         L".netrc",
                                         L"id_rsa",
                                         L"id_ed25519",
                                         L"credentials",
                                         L"helixsandbox"};
    auto prefix = L"\\\\?\\" + fs::canonical(root).make_preferred().wstring();
    size_t files = 0;
    uint64_t remaining = 512ull * 1024 * 1024;
    vector<char> buf(64 * 1024);
    for (fs::recursive_directory_iterator it(root), endIt; it != endIt; ++it) {
        budget(cancel, end, result);
        auto p = it->path();
        wstring name = p.filename().wstring();
        CharLowerBuffW(name.data(), DWORD(name.size()));
        if (ignored.contains(name) || name.starts_with(L".env") || name.starts_with(L"cmake-build-") ||
            name.ends_with(L".pem") || name.ends_with(L".key") || name.ends_with(L".pfx") ||
            name.ends_with(L".p12") || name.ends_with(L".basalt") || name.ends_with(L".gguf") ||
            name.ends_with(L".safetensors") || guardrails::link(p)) {
            it.disable_recursion_pending();
            continue;
        }
        if (++files > 40000 || it.depth() > 64)
            throw runtime_error("Source snapshot exceeds entry or depth limit.");
        auto target = dst / p.lexically_relative(root);
        if (it->is_directory()) {
            fs::create_directory(target);
            continue;
        }
        if (!it->is_regular_file() || fs::hard_link_count(p) != 1)
            continue;
        if (it->file_size() > remaining)
            throw runtime_error("Source snapshot exceeds 512 MiB.");
        Handle in{CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr)};
        check(in.value != INVALID_HANDLE_VALUE, "Open snapshot source");
        BY_HANDLE_FILE_INFORMATION info{};
        check(GetFileInformationByHandle(in.value, &info), "Check snapshot file");
        if (info.nNumberOfLinks != 1 || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            continue;
        // Check the opened file, not just the directory entry observed during enumeration.
        wstring actual(32768, 0);
        auto count = GetFinalPathNameByHandleW(in.value, actual.data(), DWORD(actual.size()), 0);
        if (!count || count >= actual.size())
            throw runtime_error("Unresolved snapshot path.");
        actual.resize(count);
        auto expected = fs::path(prefix) / p.lexically_relative(root);
        if (CompareStringOrdinal(actual.c_str(), -1, expected.make_preferred().c_str(), -1, TRUE) !=
            CSTR_EQUAL)
            throw runtime_error("Snapshot path changed.");
        ofstream out(target, ios::binary);
        if (!out)
            throw runtime_error("Cannot open source snapshot file.");
        for (;;) {
            budget(cancel, end, result);
            DWORD n = 0;
            check(ReadFile(in.value, buf.data(), DWORD(buf.size()), &n, nullptr), "Read source file");
            if (!n)
                break;
            if (uint64_t(n) > remaining)
                throw runtime_error("Source snapshot exceeds 512 MiB.");
            remaining -= uint64_t(n);
            out.write(buf.data(), n);
        }
        out.close();
        if (!out)
            throw runtime_error("Incomplete source snapshot.");
    }
}

struct Job {
    Handle h;
    ~Job() {
        if (!h.value)
            return;
        TerminateJobObject(h.value, 1);
        for (int i = 0; i < 100; ++i) {
            JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info{};
            if (!QueryInformationJobObject(h.value, JobObjectBasicAccountingInformation, &info, sizeof(info),
                                           nullptr) ||
                !info.ActiveProcesses)
                break;
            Sleep(10);
        }
    }
};
void run(const Box &box, const fs::path &exe, const wstring &arguments, const atomic<bool> &cancel,
         Clock::time_point end, ShellExecResult &result, const vector<HANDLE>& mappings = {}) {
    const bool ranking = !mappings.empty();
    budget(cancel, end, result);
    Job job;
    job.h.value = CreateJobObjectW(nullptr, nullptr);
    check(job.h.value != nullptr, "Create job");
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION policy{};
    policy.BasicLimitInformation.LimitFlags =
        JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_ACTIVE_PROCESS | JOB_OBJECT_LIMIT_JOB_MEMORY;
    policy.BasicLimitInformation.ActiveProcessLimit = ranking ? 1 : 64;
    policy.JobMemoryLimit = (ranking ? 1ull : 8ull) << 30;
    check(SetInformationJobObject(job.h.value, JobObjectExtendedLimitInformation, &policy, sizeof(policy)),
          "Limit job");
    Handle reader, writer, input;
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    check(CreatePipe(&reader.value, &writer.value, &sa, 0), "Create pipe");
    check(SetHandleInformation(reader.value, HANDLE_FLAG_INHERIT, 0), "Protect pipe");
    input.value =
        CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    check(input.value != INVALID_HANDLE_VALUE, "Open NUL");
    vector<HANDLE> inherit{input.value, writer.value};
    inherit.insert(inherit.end(), mappings.begin(), mappings.end());
    SECURITY_CAPABILITIES caps{};
    caps.AppContainerSid = box.sid.value;
    Attributes attrs;
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 2, 0, &size);
    attrs.data.resize(size);
    auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrs.data.data());
    check(InitializeProcThreadAttributeList(list, 2, 0, &size), "Initialize process attributes");
    attrs.list = list;
    check(UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES, &caps, sizeof(caps),
                                    nullptr, nullptr),
          "Set AppContainer");
    check(UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit.data(), inherit.size() * sizeof(HANDLE),
                                    nullptr, nullptr),
          "Set inherited handles");
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.lpAttributeList = list;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdOutput = si.StartupInfo.hStdError = writer.value;
    si.StartupInfo.hStdInput = input.value;
    PROCESS_INFORMATION pi{};
    auto line = L"\"" + exe.wstring() + L"\" " + arguments;
    auto env = environment(box.path);
    auto cwd = box.path / "src";
    check(CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, TRUE,
                         EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED | CREATE_NO_WINDOW |
                             CREATE_UNICODE_ENVIRONMENT | (ranking ? BELOW_NORMAL_PRIORITY_CLASS : 0),
                         env.data(), cwd.c_str(), &si.StartupInfo, &pi),
          "Start isolated process");
    Handle proc{pi.hProcess}, thread{pi.hThread}, token;
    writer.close();
    if (!AssignProcessToJobObject(job.h.value, proc.value)) {
        TerminateProcess(proc.value, 1);
        throw runtime_error("Cannot assign job. Execution refused.");
    }
    check(OpenProcessToken(proc.value, TOKEN_QUERY, &token.value), "Open sandbox token");
    DWORD len = 0, isolated = 0;
    check(GetTokenInformation(token.value, TokenIsAppContainer, &isolated, sizeof(isolated), &len),
          "Inspect sandbox token");
    alignas(void *) BYTE info[512]{};
    check(GetTokenInformation(token.value, TokenAppContainerSid, info, sizeof(info), &len),
          "Inspect sandbox SID");
    auto actual = reinterpret_cast<TOKEN_APPCONTAINER_INFORMATION *>(info)->TokenAppContainer;
    if (!isolated || !actual || !EqualSid(actual, box.sid.value))
        throw runtime_error("AppContainer identity mismatch.");
    budget(cancel, end, result);
    check(ResumeThread(thread.value) != DWORD(-1), "Resume isolated process");
    result.launched = true;
    result.exit_code = -1;
    for (;;) {
        budget(cancel, end, result);
        DWORD available = 0;
        if (!PeekNamedPipe(reader.value, nullptr, 0, nullptr, &available, nullptr) &&
            GetLastError() != ERROR_BROKEN_PIPE)
            throw runtime_error("Sandbox pipe failed.");
        if (available) {
            char chunk[16384];
            DWORD n = 0;
            check(ReadFile(reader.value, chunk, min<DWORD>(sizeof(chunk), available), &n, nullptr),
                  "Read sandbox output");
            if (result.raw_output.size() + n > (ranking ? 4096u : 1024u * 1024u))
                throw runtime_error("Sandbox output exceeded 1 MiB.");
            result.raw_output.append(chunk, n);
            continue;
        }
        if (WaitForSingleObject(proc.value, 10) == WAIT_OBJECT_0) {
            if (PeekNamedPipe(reader.value, nullptr, 0, nullptr, &available, nullptr) && available)
                continue;
            break;
        }
    }
    DWORD code = 0;
    check(GetExitCodeProcess(proc.value, &code), "Read process status");
    result.exit_code = int(code);
}
#endif
} // namespace

// Reuse the shell's AppContainer launcher, but without a shell or a workspace
// snapshot. Only the executable, runtime and read-only sections cross over.
string rank_search_hits(const string& question, vector<string>& hits, const atomic<bool>& cancel,
                        chrono::steady_clock::time_point deadline) {
#ifdef _WIN32
    static mutex gate;
    unique_lock lock(gate, try_to_lock);
    if (!lock) return "busy";
    if (hits.size() < 2 || question.empty()) return "skipped";
    const auto started = Clock::now();
    if (cancel.load() || deadline <= started) return "cancelled";
    MEMORYSTATUSEX memory{sizeof(memory)};
    if (!GlobalMemoryStatusEx(&memory) || memory.ullAvailPhys < (2ull << 30)) {
        const auto free_mib = memory.ullAvailPhys >> 20;
        return "low memory (" + to_string(free_mib) + " MiB free)";
    }
    ShellExecResult result;
    try {
        const auto count = min<size_t>(20, hits.size());
        nlohmann::json request;
        request["question"] = question.substr(0, 2048);
        request["hits"] = vector<string>(hits.begin(), hits.begin() + count);
        const auto bytes = request.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
        if (bytes.size() > 262144) return "oversize";
        wchar_t module[32768];
        auto len = GetModuleFileNameW(nullptr, module, DWORD(size(module)));
        if (!len || len >= size(module)) return "missing executable";
        auto dir = fs::path(module).parent_path();
        auto has_ranker = [](const fs::path& d) {
            return fs::is_regular_file(d / "helix_cpu_ranker.exe") &&
                   fs::is_regular_file(d / "ranker" / "model_quint8_avx2.onnx") &&
                   fs::is_regular_file(d / "ranker" / "sentencepiece.bpe.model");
        };
        if (!has_ranker(dir)) {
            auto ui_dir = dir.parent_path() / "ui" / dir.filename();
            if (has_ranker(ui_dir)) dir = std::move(ui_dir);
        }
        auto model = dir / "ranker";
        if (!has_ranker(dir)) return "missing model or worker";

        Handle section{CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, DWORD(bytes.size()), nullptr)};
        check(section.value != nullptr, "Create request");
        auto data = MapViewOfFile(section.value, FILE_MAP_WRITE, 0, 0, bytes.size());
        check(data != nullptr, "Map request");
        memcpy(data, bytes.data(), bytes.size());
        UnmapViewOfFile(data);
        Handle input, tokenizer, weights;
        auto self = GetCurrentProcess();
        check(DuplicateHandle(self, section.value, self, &input.value, FILE_MAP_READ, TRUE, 0), "Read-only input");
        auto map = [](const fs::path& file, Handle& out) {
            Handle h{CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
            check(h.value != INVALID_HANDLE_VALUE, "Model file");
            SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
            out.value = CreateFileMappingW(h.value, &sa, PAGE_READONLY, 0, 0, nullptr);
            check(out.value != nullptr, "Map model");
        };
        map(model / "sentencepiece.bpe.model", tokenizer);
        map(model / "model_quint8_avx2.onnx", weights);
        const vector<HANDLE> handles{input.value, tokenizer.value, weights.value};
        auto args = to_wstring(bytes.size());
        for (auto h : handles) args += L" " + to_wstring(reinterpret_cast<uintptr_t>(h));
        Box box;
        box.create();
        for (const auto* name : {"helix_cpu_ranker.exe", "onnxruntime.dll", "msvcp140.dll",
                                 "msvcp140_1.dll", "msvcp140_atomic_wait.dll", "vcruntime140.dll",
                                 "vcruntime140_1.dll"}) {
            if (fs::exists(dir / name)) fs::copy_file(dir / name, box.path / name);
        }
        run(box, box.path / "helix_cpu_ranker.exe", args, cancel,
            min(deadline, started + chrono::seconds(5)), result, handles);
        if (result.exit_code) return "worker exit " + to_string(result.exit_code);
        const auto scores = nlohmann::json::parse(result.raw_output);
        if (!scores.is_array() || scores.size() != count) return "invalid scores";
        for (auto& score : scores)
            if (!score.is_number() || !isfinite(score.get<double>())) return "invalid score";
        vector<size_t> order(count);
        iota(order.begin(), order.end(), 0);
        stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            return scores[a].get<double>() > scores[b].get<double>();
        });
        if (cancel.load()) return "cancelled";
        vector<string> sorted;
        for (auto i : order) sorted.push_back(hits[i]);
        move(sorted.begin(), sorted.end(), hits.begin());
        return "ranked " + to_string(count) + " in " +
               to_string(chrono::duration_cast<chrono::milliseconds>(Clock::now() - started).count()) + " ms";
    } catch (const exception&) {
        return result.cancelled ? "cancelled" : result.timed_out ? "timeout" : "unavailable";
    }
#else
    return "unsupported";
#endif
}

// Only simple leading executable names are cached. Shell builtins, paths,
// pipelines and script bodies do not prove that a program is missing.
string ShellTools::program(const JsonValue& args) {
    auto line = field(args,"cmd");
    auto first = line.find_first_not_of(" @");
    if (first == string::npos || line.find_first_of("&|<>()%;") != string::npos) return {};
    auto name = line.substr(first, line.find_first_of(" ", first) - first);
    if (name.size() > 96 || name.find_first_not_of(
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.+") != string::npos) return {};
    for (auto& ch : name) ch = char(tolower(static_cast<unsigned char>(ch)));
    if (name.ends_with(".exe")) name.resize(name.size()-4);
    static const set<string> builtins = {"assoc","break","call","cd","chdir","cls","color","copy","date",
        "del","dir","echo","endlocal","erase","exit","for","ftype","goto","if","md","mkdir","mklink",
        "move","path","pause","popd","prompt","pushd","rd","rem","ren","rename","rmdir","set","setlocal",
        "shift","start","time","title","type","ver","verify","vol"};
    return name.empty() || name.front()=='.' || builtins.contains(name) ? string{} : name;
}

bool ShellTools::available(const fs::path &root, bool build) {
#ifdef _WIN32
    try {
        return !root.empty() && root != root.root_path() && fs::is_directory(root) &&
               guardrails::writable(root, root) && !guardrails::sandbox().empty() &&
               !guardrails::within(root, guardrails::sandbox()) &&
               guardrails::writable({}, guardrails::sandbox()) && fs::is_regular_file(tools().cmd) &&
               (!build || tools().ready());
    } catch (...) {
        return false;
    }
#else
    return false;
#endif
}
string ShellTools::invalid(const string &tool, const JsonValue &args) {
    if (tool == "run_cmd") {
        auto cmd = field(args, "cmd");
        if (cmd.empty() || cmd.size() > 2048 || cmd.find_first_of("\r\n\0", 0, 3) != string::npos)
            return "Expected a single command of 1-2048 bytes.";
        for (unsigned char c : cmd)
            if (c < 32 || c == 127)
                return "Control characters are not allowed.";
#ifdef _WIN32
        if (displayText(cmd) != cmd)
            return "Invalid or invisible command characters.";
#endif
        if (auto t = args.get("timeout_s"); t && (!t->is_int() || t->i < 1 || t->i > 300))
            return "Invalid timeout.";
        return {};
    }
    if (tool != "helix_action")
        return "Unknown process tool.";
    auto action = field(args, "action"), target = field(args, "target");
    if (action != "build" && action != "check" && action != "test")
        return "Unsupported build operation.";
    if (target.size() > 100 ||
        (!target.empty() &&
         (target.front() == '-' || target.front() == '.' ||
          target.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") !=
              string::npos)))
        return "Invalid CMake target.";
    if (auto ex = args.get("export_artifacts"); ex && !ex->is_bool())
        return "export_artifacts must be a boolean.";
    return {};
}

namespace {
#ifdef _WIN32
string exportArtifacts(const fs::path &buildDir, const fs::path &workspaceRoot) {
    if (!fs::is_directory(buildDir))
        return {};
    const fs::path outDir = workspaceRoot / ".helix_sandbox_out";
    if (!guardrails::within(workspaceRoot, outDir) || !guardrails::writable(workspaceRoot, outDir))
        throw runtime_error("Guardrails: cannot export artifacts to workspace.");
    fs::create_directories(outDir);
    vector<string> exported;
    uint64_t totalBytes = 0;
    constexpr uint64_t kMaxExportBytes = 256ull * 1024 * 1024;
    error_code ec;
    for (fs::recursive_directory_iterator it(buildDir, ec), endIt; !ec && it != endIt; it.increment(ec)) {
        auto p = it->path();
        wstring fn = p.filename().wstring();
        CharLowerBuffW(fn.data(), DWORD(fn.size()));
        if (fn == L"cmakefiles" || guardrails::link(p)) {
            it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(ec))
            continue;
        auto ext = p.extension().wstring();
        CharLowerBuffW(ext.data(), DWORD(ext.size()));
        if (ext != L".exe" && ext != L".dll" && ext != L".lib")
            continue;
        const auto sz = it->file_size(ec);
        if (ec || sz == 0 || totalBytes + sz > kMaxExportBytes)
            continue;
        auto rel = p.lexically_relative(buildDir);
        auto dst = outDir / rel;
        if (!guardrails::within(outDir, dst))
            continue;
        fs::create_directories(dst.parent_path(), ec);
        if (fs::copy_file(p, dst, fs::copy_options::overwrite_existing, ec)) {
            totalBytes += sz;
            auto u = rel.u8string();
            exported.push_back(string(u.begin(), u.end()) + " (" + to_string(sz) + " B)");
        }
    }
    ofstream man(outDir / "MANIFEST.txt", ios::binary | ios::trunc);
    for (const auto &line : exported)
        man << line << "\n";
    if (exported.empty())
        return "\n[Export: no .exe/.dll/.lib artifacts found in sandbox build.]\n";
    string summary = "\n[Exported " + to_string(exported.size()) + " artifact(s) to .helix_sandbox_out:]\n";
    for (const auto &line : exported)
        summary += "  - " + line + "\n";
    return summary;
}
#endif
} // namespace
#ifdef _WIN32
namespace {
void script(const Box& box, const string& code, const atomic<bool>& cancel, Clock::time_point end,
            ShellExecResult& result) {
    auto path = box.path / "tmp" / "helix.ps1";
    ofstream file(path, ios::binary);
    file << "\xef\xbb\xbf" << "$ErrorActionPreference='Stop'\r\n"
         << "[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false)\r\n"
         << code << "\r\nif ($null -ne $LASTEXITCODE) { exit $LASTEXITCODE }\r\n";
    file.close();
    if (!file) throw runtime_error("Cannot write sandbox script.");
    run(box,tools().ps,L"-NoLogo -NoProfile -NonInteractive -File \"" + path.native() + L"\"",cancel,end,result);
}
}
#endif
bool ShellTools::probe_powershell(const atomic<bool>& cancel) {
#ifdef _WIN32
    try {
        if (cancel || !fs::is_regular_file(tools().ps)) return false;
        Box box;
        box.create();
        ShellExecResult result;
        script(box,"Write-Output 'HELIX_PS_OK'",cancel,Clock::now()+chrono::seconds(6),result);
        return result.exit_code == 0 && result.raw_output.find("HELIX_PS_OK") != string::npos;
    } catch (const exception&) {}
#endif
    return false;
}

ShellExecResult ShellTools::execute(const string &tool, const JsonValue &args, int token_limit,
                                    const atomic<bool> &cancel, Clock::time_point deadline, bool powershell,
                                    bool enable_triage, bool enable_cpu_ranker) const {
    ShellExecResult result;
    string error;
    try {
        error = invalid(tool, args);
        if (!error.empty())
            throw runtime_error(error);
        bool build = tool == "helix_action";
        if (!available(root_, build))
            throw runtime_error("Guardrails: protected workspace or isolated toolchain unavailable.");
#ifdef _WIN32
        int seconds = build ? 600 : 60;
        if (!build && args.get("timeout_s"))
            seconds = int(args.get("timeout_s")->i);
        auto end = min(deadline, Clock::now() + chrono::seconds(seconds));
        budget(cancel, end, result);
        Box box;
        box.create();
        snapshot(root_, box.path / "src", cancel, end, result);
        const auto &t = tools();
        if (!build) {
            auto cmd = field(args, "cmd");
            wstring text(cmd.size(), 0);
            int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, cmd.data(), int(cmd.size()),
                                        text.data(), int(text.size()));
            if (n <= 0)
                throw runtime_error("Invalid UTF-8 command.");
            text.resize(n);
            if (powershell) script(box, cmd, cancel, end, result);
            else run(box, t.cmd, L"/d /s /c \"" + text + L"\"", cancel, end, result);
            auto name = program(args);
            if ((!powershell || result.raw_output.find("CommandNotFoundException") != string::npos) &&
                result.exit_code != 0 && !name.empty() && !cancel && Clock::now() < end) {
                wstring path;
                environment(box.path, &path);
                wistringstream dirs((box.path / "src").native() + L";" + path);
                wstring dir;
                bool absent = true;
                while (absent && getline(dirs, dir, L';')) {
                    for (auto ext : {"", ".exe", ".cmd", ".bat", ".com"}) {
                        error_code ec;
                        if (fs::exists(fs::path(dir) / (name + ext), ec) || ec) {
                            absent = false;
                            break;
                        }
                    }
                }
                if (absent) result.missing_program = name;
            }
        } else {
            auto action = field(args, "action"), target = field(args, "target");
            const bool wantExport = args.get("export_artifacts") && args.get("export_artifacts")->is_bool() &&
                                    args.get("export_artifacts")->b;
            if (!fs::is_regular_file(box.path / "src/CMakeLists.txt"))
                throw runtime_error("Missing CMakeLists.txt at workspace root.");
            run(box, t.cmake,
                L"-S . -B ../build -G \"NMake Makefiles\" -DCMAKE_BUILD_TYPE=Release "
                L"-DCMAKE_TRY_COMPILE_CONFIGURATION=Release \"-DCMAKE_MAKE_PROGRAM:FILEPATH=" +
                    t.nmake.generic_wstring() + L"\"",
                cancel, end, result);
            if (result.exit_code == 0) {
                auto opts = wstring(L"--build ../build --config Release");
                if (!target.empty())
                    opts += L" --target " + wstring(target.begin(), target.end());
                run(box, t.cmake, opts, cancel, end, result);
            }
            if (result.exit_code == 0 && action == "test")
                run(box, t.ctest, L"--test-dir ../build -C Release --output-on-failure --no-tests=error",
                    cancel, end, result);
            if (result.exit_code == 0 && wantExport)
                result.raw_output += exportArtifacts(box.path / "build", root_);
        }
#endif
    } catch (const exception &e) {
        error = e.what();
    }
    for (auto &c : result.raw_output)
        if (static_cast<unsigned char>(c) < 32 && c != '\n' && c != '\t' && c != '\r')
            c = ' ';
    bool ok = error.empty() && result.exit_code == 0;
    string status = error.empty() ? "exit=" + to_string(result.exit_code) : "error: " + error;
    const auto limit = size_t(clamp(token_limit, 128, 10000)) * 3;
    BuildTriageResult triage;
    if (enable_triage && !ok && !result.raw_output.empty()) {
        triage = triage_build_output(result.raw_output, root_);
        if (!triage.groups.empty()) {
            result.triage_status = to_string(triage.groups.size()) + " unique (" +
                                   to_string(triage.total_errors) + " total)";
        } else if (enable_cpu_ranker && !cancel.load() && Clock::now() < deadline) {
            auto candidates = extract_uncertain_error_candidates(result.raw_output, 20);
            if (!candidates.empty()) {
                const auto total = candidates.size();
                const auto rstatus = rank_search_hits(
                    "Which log line shows the root cause error, exception, or failure?",
                    candidates, cancel, deadline);
                if (rstatus.starts_with("ranked ")) {
                    triage.summary = format_ranked_log_triage(candidates, total, 5);
                    triage.signature = candidates.front().substr(0, 120);
                    result.triage_status = "CPU ranked top " + to_string(min<size_t>(5, candidates.size())) +
                                           " (" + rstatus + ")";
                }
            }
        }
    }
    string summary = triage.summary;
    auto data = result.raw_output;
    bool truncated = false;
    if (!summary.empty()) {
        const size_t raw_budget = summary.size() + 64 < limit ? limit - summary.size() - 64 : 0;
        if (raw_budget == 0) {
            truncated = !data.empty();
            data.clear();
            if (summary.size() > limit) {
                summary.resize(limit);
                truncated = true;
            }
        } else if (data.size() > raw_budget) {
            truncated = true;
            data = "[...raw log tail...]\n" + data.substr(data.size() - raw_budget);
        }
    } else {
        truncated = data.size() > limit;
        if (truncated)
            data = data.substr(0, limit / 4) + "\n[...truncated...]\n" + data.substr(data.size() - limit * 3 / 4);
    }
#ifdef _WIN32
    summary = displayText(summary);
    data = displayText(data);
    error = displayText(error);
#endif
    for (size_t p = 0; (p = summary.find("<|", p)) != string::npos; p += 3)
        summary.insert(p + 1, " ");
    for (size_t p = 0; (p = data.find("<|", p)) != string::npos; p += 3)
        data.insert(p + 1, " ");
    if (!ok)
        result.error_signature = !triage.signature.empty() ? (status + " " + triage.signature)
                                                           : (status + " " + data.substr(0, 160));
    string body = summary.empty() ? data : (data.empty() ? summary : (summary + "\n" + data));
    result.tool_output = {ok, "[Isolated operation: " + status + "]\n" + body, truncated, {}};
    return result;
}
} // namespace helix
