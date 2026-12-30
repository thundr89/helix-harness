#include "helix/shell_tools.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace helix {

namespace {

std::string to_rel_posix(const std::filesystem::path& p, const std::filesystem::path& root) {
    std::error_code ec;
    auto rel = std::filesystem::relative(p, root, ec);
    return ec ? p.generic_string() : rel.generic_string();
}

bool is_error_line(std::string_view line) {
    std::string lower(line);
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower.find("error") != std::string::npos ||
           lower.find("fatal") != std::string::npos ||
           lower.find("failed") != std::string::npos ||
           lower.find("undefined reference") != std::string::npos ||
           lower.find("unresolved external") != std::string::npos;
}

std::string filter_error_output(const std::string& raw, size_t byte_limit, std::string& out_sig) {
    std::vector<std::string> lines;
    std::istringstream iss(raw);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(std::move(line));
    }

    std::vector<bool> keep(lines.size(), false);
    for (size_t i = 0; i < lines.size(); ++i) {
        if (is_error_line(lines[i])) {
            if (out_sig.empty()) out_sig = lines[i].substr(0, 160);
            const size_t lo = (i >= 2) ? (i - 2) : 0;
            const size_t hi = std::min(lines.size(), i + 3);
            for (size_t k = lo; k < hi; ++k) keep[k] = true;
        }
    }

    std::ostringstream oss;
    size_t kept_count = 0;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (keep[i]) {
            oss << lines[i] << "\n";
            ++kept_count;
            if (oss.str().size() >= byte_limit) break;
        }
    }
    if (kept_count == 0) {
        // Fallback: keep the tail of the output
        const size_t start = raw.size() > byte_limit ? (raw.size() - byte_limit) : 0;
        return raw.substr(start);
    }
    std::string out = oss.str();
    if (out.size() > byte_limit) out.resize(byte_limit);
    return out;
}

#ifdef _WIN32
std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
#endif

}  // namespace

ShellTools::ShellTools(std::filesystem::path workspace_root, std::filesystem::path log_dir)
    : workspace_root_(std::move(workspace_root)), log_dir_(std::move(log_dir)) {}

ShellExecResult ShellTools::run_process(const std::string& call_id,
                                        const std::string& cmd,
                                        int timeout_s,
                                        int output_token_limit) const {
    ShellExecResult res;
    timeout_s = std::clamp(timeout_s, 1, 300);

#ifdef _WIN32
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (!CreatePipe(&read_pipe, &write_pipe, &sa, 0)) {
        res.tool_output = {false, "error: CreatePipe failed", false, {}};
        return res;
    }
    SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = write_pipe;
    si.hStdError = write_pipe;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi{};
    std::wstring cmdline = L"cmd.exe /C " + utf8_to_wide(cmd);
    const std::wstring cwd = workspace_root_.wstring();

    const BOOL ok = CreateProcessW(
        nullptr,
        cmdline.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        cwd.c_str(),
        &si,
        &pi);

    CloseHandle(write_pipe);
    if (!ok) {
        CloseHandle(read_pipe);
        res.tool_output = {false, "error: CreateProcessW failed (win32 " + std::to_string(GetLastError()) + ")", false, {}};
        return res;
    }

    res.launched = true;
    const DWORD deadline = GetTickCount() + static_cast<DWORD>(timeout_s) * 1000U;
    char buf[4096];
    while (true) {
        DWORD avail = 0;
        if (PeekNamedPipe(read_pipe, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            DWORD got = 0;
            if (ReadFile(read_pipe, buf, sizeof(buf), &got, nullptr) && got > 0) {
                res.raw_output.append(buf, got);
            }
            continue;
        }
        const DWORD wait_res = WaitForSingleObject(pi.hProcess, 25);
        if (wait_res == WAIT_OBJECT_0) {
            // Drain any remaining pipe bytes
            while (PeekNamedPipe(read_pipe, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
                DWORD got = 0;
                if (ReadFile(read_pipe, buf, sizeof(buf), &got, nullptr) && got > 0) {
                    res.raw_output.append(buf, got);
                } else {
                    break;
                }
            }
            break;
        }
        if (static_cast<int32_t>(GetTickCount() - deadline) >= 0) {
            res.timed_out = true;
            TerminateProcess(pi.hProcess, 124);
            WaitForSingleObject(pi.hProcess, 1000);
            break;
        }
    }

    DWORD exit_code = 1;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    res.exit_code = res.timed_out ? 124 : static_cast<int>(exit_code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(read_pipe);
#else
    res.tool_output = {false, "error: non-Windows shell execution not implemented", false, {}};
    return res;
#endif

    // Apply token/byte budget with error-focused filtering on non-zero exit
    const size_t byte_limit = static_cast<size_t>(std::max(128, output_token_limit)) * 7 / 2;
    std::string header = "CMD exit=" + std::to_string(res.exit_code) +
                         (res.timed_out ? " (TIMED OUT)" : "") + "\n";

    std::string body;
    bool truncated = false;
    std::string full_log;
    if (res.raw_output.size() <= byte_limit) {
        body = res.raw_output;
        if (res.exit_code != 0) {
            filter_error_output(res.raw_output, byte_limit, res.error_signature);
        }
    } else {
        truncated = true;
        std::error_code ec;
        std::filesystem::create_directories(log_dir_, ec);
        const auto lp = log_dir_ / (call_id + ".log");
        std::ofstream ofs(lp, std::ios::binary | std::ios::trunc);
        if (ofs) {
            ofs.write(res.raw_output.data(), static_cast<std::streamsize>(res.raw_output.size()));
            full_log = to_rel_posix(lp, workspace_root_);
        }
        if (res.exit_code != 0) {
            body = filter_error_output(res.raw_output, byte_limit, res.error_signature);
        } else {
            body = res.raw_output.substr(0, byte_limit);
        }
        body += "\n[TRUNCATED: full output (" + std::to_string(res.raw_output.size()) + " bytes) saved at " + full_log + "]";
    }

    res.tool_output.ok = (res.exit_code == 0 && !res.timed_out);
    res.tool_output.content = header + body;
    res.tool_output.truncated = truncated;
    res.tool_output.full_log_path = full_log;
    return res;
}

ShellExecResult ShellTools::execute_run_cmd(const std::string& call_id,
                                            const JsonValue& parsed_args,
                                            int output_token_limit) const {
    const JsonValue* cv = parsed_args.get("cmd");
    if (!cv || !cv->is_string() || cv->s.empty()) {
        ShellExecResult r;
        r.tool_output = {false, "error: missing cmd", false, {}};
        return r;
    }
    int timeout_s = 60;
    if (const JsonValue* tv = parsed_args.get("timeout_s"); tv && tv->is_int()) {
        timeout_s = static_cast<int>(tv->i);
    }
    return run_process(call_id, cv->s, timeout_s, output_token_limit);
}

ShellExecResult ShellTools::execute_helix_action(const std::string& call_id,
                                                 const JsonValue& parsed_args,
                                                 int output_token_limit) const {
    const JsonValue* av = parsed_args.get("action");
    if (!av || !av->is_string()) {
        ShellExecResult r;
        r.tool_output = {false, "error: missing action", false, {}};
        return r;
    }
    std::string target;
    if (const JsonValue* tv = parsed_args.get("target"); tv && tv->is_string()) {
        // Basic safety check: allow only simple target characters
        for (char c : tv->s) {
            if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-' && c != '.') {
                ShellExecResult r;
                r.tool_output = {false, "error: invalid character in target name", false, {}};
                return r;
            }
        }
        target = tv->s;
    }

    std::string cmd;
    if (av->s == "build") {
        cmd = "cmake --build build --config Release --parallel";
        if (!target.empty()) cmd += " --target " + target;
    } else if (av->s == "check") {
        cmd = "cmake --build build --config Release --target " + (target.empty() ? std::string("helix_core") : target);
    } else if (av->s == "test") {
        cmd = "ctest --test-dir build -C Release --output-on-failure";
        if (!target.empty()) cmd += " -R " + target;
    } else if (av->s == "clean") {
        cmd = "cmake --build build --config Release --target clean";
    } else {
        ShellExecResult r;
        r.tool_output = {false, "error: unsupported helix_action '" + av->s + "'", false, {}};
        return r;
    }
    return run_process(call_id, cmd, 120, output_token_limit);
}

}  // namespace helix
