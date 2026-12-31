#include <helix/connectors.hpp>
#include <helix/guardrails.hpp>
#include <nlohmann/json.hpp>
#include <fstream>
#include <set>
#include <regex>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#endif

namespace helix::connectors {
using namespace std;
namespace fs = std::filesystem;
using Json = nlohmann::json;
namespace {
fs::path location() {
#ifdef _WIN32
    PWSTR data = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&data))) {
        fs::path dir(data);
        CoTaskMemFree(data);
        return dir/"HelixUI"/"connectors";
    }
#endif
    throw runtime_error("Connector runtime unavailable");
}
#ifdef _WIN32
// No shell or workspace lookup. The trusted interpreter and worker live alongside
// the user-installed profiles, outside every writable workspace.
struct Handle {
    HANDLE value{};
    ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};
wstring quote(wstring_view s) {
    wstring out = L"\"";
    size_t slash = 0;
    for (auto c : s) {
        if (c == L'\\') { ++slash; continue; }
        out.append(c == L'"' ? 2*slash+1 : slash,L'\\');
        slash = 0;
        out += c;
    }
    return out.append(2*slash,L'\\') + L'"';
}
string invoke(const fs::path &root,const Json &args,const atomic<bool> &cancel,
              chrono::steady_clock::time_point deadline) {
    auto dir = location(), python = dir/"venv/Scripts/python.exe";
    auto request = args.dump(-1,' ',true);
    if (request.size()>12000) throw runtime_error("Request too large");
    wstring cmd = quote(python.native()) + L" -I -X utf8 " + quote((dir/"worker.py").native()) +
        L" " + quote(root.native()) + L" " + quote(wstring(request.begin(),request.end()));
    Handle job{CreateJobObjectW(nullptr,nullptr)},reader,writer;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};
    lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    Handle sink{CreateFileW(L"NUL",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                            &sa,OPEN_EXISTING,0,nullptr)};
    if (!job.value || !SetInformationJobObject(job.value,JobObjectExtendedLimitInformation,&lim,sizeof(lim)) ||
        sink.value == INVALID_HANDLE_VALUE || !CreatePipe(&reader.value,&writer.value,&sa,0) ||
        !SetHandleInformation(reader.value,HANDLE_FLAG_INHERIT,0))
        throw runtime_error("Worker setup failed");
    STARTUPINFOW start{sizeof(start)};
    start.dwFlags = STARTF_USESTDHANDLES;
    start.hStdOutput = writer.value;
    start.hStdInput = start.hStdError = sink.value;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(python.c_str(),cmd.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW|CREATE_SUSPENDED,
                        nullptr,dir.c_str(),&start,&pi)) throw runtime_error("Cannot launch connector");
    Handle process{pi.hProcess},thread{pi.hThread};
    if (!AssignProcessToJobObject(job.value,pi.hProcess) || ResumeThread(pi.hThread)==DWORD(-1)) {
        TerminateProcess(pi.hProcess,1);
        throw runtime_error("Cannot supervise worker");
    }
    CloseHandle(writer.value);
    writer.value = nullptr;
    string result;
    bool exited = false;
    for (;;) {
        if (cancel || chrono::steady_clock::now() >= deadline) throw runtime_error("Cancelled or timed out");
        DWORD available = 0, count = 0;
        if (!PeekNamedPipe(reader.value,nullptr,0,nullptr,&available,nullptr)) break;
        if (!available) {
            if (exited) break;
            exited = WaitForSingleObject(pi.hProcess,25)==WAIT_OBJECT_0;
            continue;
        }
        char buf[4096];
        if (!ReadFile(reader.value,buf,min<DWORD>(sizeof(buf),available),&count,nullptr)) break;
        result.append(buf,count);
        if (result.size()>16384) throw runtime_error("Worker result too large");
    }
    DWORD code = 1;
    if (WaitForSingleObject(pi.hProcess,1000)!=WAIT_OBJECT_0 || !GetExitCodeProcess(pi.hProcess,&code) ||
        code || result.empty()) throw runtime_error("Connector failed");
    return result;
}
#endif
}
bool available() {
    try {
        auto dir = location();
        return fs::is_regular_file(dir/"profiles.json") && fs::is_regular_file(dir/"worker.py") &&
            fs::is_regular_file(dir/"venv/Scripts/python.exe");
    } catch (...) { return false; }
}

string profiles(const string &tool) {
    try {
        if (!available()) return {};
        auto data = Json::parse(ifstream(location()/"profiles.json"));
        string names;
        static const regex valid("[A-Za-z0-9_-]{1,48}");
        for (auto &[id,cfg] : data.items()) {
            auto kind = cfg.value("type","");
            if (kind=="ftps") kind = "ftp";
            if (kind==tool && regex_match(id,valid) && !cfg.at("allow").empty())
                names += (names.empty() ? "" : ", ") + id;
        }
        return names;
    } catch (...) { return {}; }
}

PermissionResult preview(const fs::path &root,const ParsedToolCall &call) {
    try {
        if (!available() || !guardrails::writable(root,root) || guardrails::within(root,location()) ||
            guardrails::writable(root,location())) return {PermissionDecision::Deny,"Untrusted connector location",{}};
        auto args = Json::parse(call.arguments_json);
        auto profiles = Json::parse(ifstream(location()/"profiles.json"));
        auto p = profiles.at(args.at("profile").get<string>());
        string type = p.at("type"), action = args.at("action");
        if (call.name != (type=="ssh" ? "ssh" : type=="ftp" || type=="ftps" ? "ftp" : type) ||
            !p.at("allow").is_array() || find(p.at("allow").begin(),p.at("allow").end(),action)==p.at("allow").end())
            return {PermissionDecision::Deny,"Operation disabled in profile",{}};
        if (type=="ftp" && !p.value("allow_plain",false)) return {PermissionDecision::Deny,"Plain FTP disabled",{}};
        if (args.contains("path")) {
            auto name = args.at("path").get<string>();
            auto path = fs::path(u8string_view(reinterpret_cast<const char8_t*>(name.data()),name.size()));
            if (path.empty() || !path.is_relative() || path.has_root_path() || path.native().find(':')!=string::npos ||
                !guardrails::within(root,root/path) || !guardrails::writable(root,root/path))
                return {PermissionDecision::Deny,"Invalid workspace path",{}};
        }
        // Only non-secret configuration is accepted. Credentials live in the
        // OS key store or SSH agent, never in the request or approval.
        for (auto &[key,value] : p.items()) {
            static const set<string> keys{"type","host","port","user","root","allow","allow_plain",
                "credential","commands","executable","url","nodes"};
            if (!keys.contains(key)) return {PermissionDecision::Deny,"Invalid profile key",{}};
        }
        string warning = type=="ftp" ? "WARNING: plaintext credentials and data!\n" :
            type=="blender" ? "Open only trusted .blend files. Blender runs outside the shell sandbox.\n" :
            type=="comfyui" ? "Workflows and custom nodes run on the configured service.\n" : "";
        return {PermissionDecision::RequireApproval,warning + action + "\n" + p.dump(2) + "\n" + args.dump(),{}};
    } catch (...) { return {PermissionDecision::Deny,"Invalid connector profile or arguments",{}}; }
}
ToolOutput run(const fs::path &root,const ParsedToolCall &call,const PermissionResult &approved,
               const atomic<bool> &cancel,chrono::steady_clock::time_point deadline) {
    try {
#ifdef _WIN32
        auto current = preview(root,call);
        if (cancel || approved.decision != PermissionDecision::RequireApproval ||
            current.decision != approved.decision || current.reason != approved.reason)
            return {false,"Approval expired",false,{}};
        auto args = Json::parse(call.arguments_json);
        auto config = Json::parse(ifstream(location()/"profiles.json")).at(args.at("profile").get<string>());
        if (approved.reason.find("\n"+config.dump(2)+"\n")==string::npos)
            return {false,"Profile changed",false,{}};
        args["config"] = config;
        auto reply = Json::parse(invoke(root,args,cancel,min(deadline,chrono::steady_clock::now()+chrono::seconds(120))));
        return {reply.at("ok").get<bool>(),reply.at("result").get<string>(),false,{}};
#endif
    } catch (...) {}
    return {false,"Connector unavailable, timed out or cancelled",false,{}};
}
}
