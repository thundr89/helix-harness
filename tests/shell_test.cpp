#include "helix/shell_tools.hpp"
#include <iostream>
#include <fstream>
#include <thread>
#include <windows.h>
using namespace helix;
namespace fs = std::filesystem;
using namespace std;
int main() {
    auto root = fs::temp_directory_path() /
                ("helix-test-" + to_string(chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(root))
        return 2;
    ofstream(root / "hello.txt") << "host";
    ofstream(root / ".env") << "not for the runner";
    ofstream(root / "hello.cpp") << "#include <iostream>\nint main(){std::cout<<\"hello\";}\n";
    ofstream(root / "CMakeLists.txt")
        << "cmake_minimum_required(VERSION 3.20)\nproject(example LANGUAGES CXX)\n"
           "add_executable(hello hello.cpp)\nenable_testing()\nadd_test(NAME example COMMAND hello)\n";
    atomic<bool> stop = false;
    ShellTools tools(root);
    int failed = 0;
    auto check = [&](bool ok, const char *name, const ShellExecResult &r) {
        cout << (ok ? "PASS " : "FAIL ") << name << "\n";
        if (!ok) {
            cerr << r.tool_output.content.substr(0, 3200) << "\n";
            ++failed;
        }
    };
    auto shell = [&](string cmd, int timeout = 10) {
        JsonValue args;
        args.type = JsonValue::Type::Object;
        args.obj["cmd"].type = JsonValue::Type::String;
        args.obj["cmd"].s = cmd;
        args.obj["timeout_s"].type = JsonValue::Type::Int;
        args.obj["timeout_s"].i = timeout;
        return tools.execute("run_cmd", args, 1500, stop);
    };
    bool ps = ShellTools::probe_powershell(stop);
    cout << "Script probe: " << (ps ? "powershell" : "cmd fallback") << endl;
    SetEnvironmentVariableW(L"HELIX_CANARY", L"host-secret");
    auto r = shell("type hello.txt & echo modified>hello.txt & type hello.txt & echo %HELIX_CANARY% & if "
                   "exist .env echo leaked");
    check(r.tool_output.ok && r.raw_output.find("host") != string::npos &&
              r.raw_output.find("modified") != string::npos &&
              r.raw_output.find("host-secret") == string::npos &&
              r.raw_output.find("leaked") == string::npos && fs::file_size(root / "hello.txt") == 4,
          "shell, copy, private environment", r);
    r = shell("echo forbidden>\"" + (root / "outside.txt").string() + "\"");
    check(r.launched && !r.tool_output.ok && !fs::exists(root / "outside.txt"), "host write denied", r);
    auto build = [&](string target) {
        JsonValue args;
        args.type = JsonValue::Type::Object;
        args.obj["action"].type = JsonValue::Type::String;
        args.obj["action"].s = "test";
        args.obj["target"].type = JsonValue::Type::String;
        args.obj["target"].s = target;
        return tools.execute("helix_action", args, 2000, stop);
    };
    r = build("hello");
    check(r.tool_output.ok && r.raw_output.find("100% tests passed") != string::npos &&
              !fs::exists(root / "build"),
          "CMake C++ build and CTest", r);
    ofstream(root / "hello.cpp") << "#error deliberate_compile_failure\n";
    r = build("hello");
    check(!r.tool_output.ok && r.raw_output.find("deliberate_compile_failure") != string::npos,
          "compiler diagnostics", r);
    ofstream(root / "CMakeLists.txt")
        << "cmake_minimum_required(VERSION 3.20)\nproject(example LANGUAGES NONE)\nfile(WRITE \""
        << (root / "host-write.txt").generic_string() << "\" bad)\n";
    r = build("hello");
    check(r.launched && !r.tool_output.ok && r.raw_output.find("host-write.txt") != string::npos &&
              !fs::exists(root / "host-write.txt"),
          "configure host write denied", r);
    r = shell("for /L %i in (1,1,100000) do @echo HELIX_OUTPUT_LIMIT");
    check(!r.tool_output.ok && r.tool_output.truncated && r.tool_output.content.find("1 MiB") != string::npos,
          "output cap", r);
    r = shell("echo invalid\nline");
    check(!r.launched && !r.tool_output.ok, "multiline refused", r);
    r = shell("echo \xe2\x80\xae"
              "invalid");
    check(!r.launched && !r.tool_output.ok, "hidden direction override refused", r);
    fs::create_hard_link(root / "hello.txt", root / "alias.txt");
    r = shell("if exist alias.txt exit /b 1");
    check(r.tool_output.ok, "hardlink excluded", r);
    r = build("hello & echo bad");
    check(!r.launched && !r.tool_output.ok, "invalid target", r);
    r = shell("for /L %i in (1,1,2147483647) do @ver >nul", 1);
    check(r.timed_out && !r.tool_output.ok, "timeout", r);
    thread cancel([&] {
        this_thread::sleep_for(chrono::milliseconds(250));
        stop = true;
    });
    r = shell("cmd /d /c \"for /L %i in (1,1,2147483647) do @ver >nul\"");
    cancel.join();
    stop = false;
    check(r.cancelled && !r.tool_output.ok, "cancel", r);
    r = shell("helix_missing_0973 --version");
    check(r.missing_program == "helix_missing_0973","confirmed missing in sandbox",r);
    r = shell("cmd.exe /d /c exit 2");
    check(r.missing_program.empty() && !r.tool_output.ok,"failed program is still present",r);
    r = shell("echo recovered");
    check(r.tool_output.ok && r.raw_output.find("recovered") != string::npos, "recovery", r);

    // CUDA isolated build + explicit artifact export test in AppContainer
    {
        auto cuRoot = root / "cuda_proj";
        fs::create_directory(cuRoot);
        ofstream(cuRoot / "kernel.cu")
            << "#include <cstdio>\n"
               "__global__ void add1(int *p) { *p += 1; }\n"
               "int main() {\n"
               "  int *d = nullptr, h = 41;\n"
               "  if (cudaMalloc(&d, sizeof(int)) != cudaSuccess) { std::printf(\"cuda_compiled_ok\\n\"); return 0; }\n"
               "  cudaMemcpy(d, &h, sizeof(int), cudaMemcpyHostToDevice);\n"
               "  add1<<<1,1>>>(d);\n"
               "  cudaMemcpy(&h, d, sizeof(int), cudaMemcpyDeviceToHost);\n"
               "  cudaFree(d);\n"
               "  std::printf(\"cuda_result=%d\\n\", h);\n"
               "  return h == 42 ? 0 : 1;\n"
               "}\n";
        ofstream(cuRoot / "CMakeLists.txt")
            << "cmake_minimum_required(VERSION 3.24)\n"
               "set(CMAKE_CUDA_ARCHITECTURES 120 CACHE STRING \"\" FORCE)\n"
               "project(cuda_example LANGUAGES CXX CUDA)\n"
               "add_executable(cuda_smoke kernel.cu)\n"
               "enable_testing()\n"
               "add_test(NAME cuda_smoke_test COMMAND cuda_smoke)\n";

        ShellTools cuTools(cuRoot);
        JsonValue args;
        args.type = JsonValue::Type::Object;
        args.obj["action"].type = JsonValue::Type::String;
        args.obj["action"].s = "test";
        args.obj["target"].type = JsonValue::Type::String;
        args.obj["target"].s = "cuda_smoke";
        r = cuTools.execute("helix_action", args, 2000, stop);
        check(r.tool_output.ok && r.raw_output.find("100% tests passed") != string::npos &&
                  !fs::exists(cuRoot / ".helix_sandbox_out"),
              "CUDA AppContainer build + CTest (no auto-export)", r);

        args.obj["export_artifacts"].type = JsonValue::Type::Bool;
        args.obj["export_artifacts"].b = true;
        r = cuTools.execute("helix_action", args, 2000, stop);
        check(r.tool_output.ok && fs::is_regular_file(cuRoot / ".helix_sandbox_out/cuda_smoke.exe") &&
                  fs::is_regular_file(cuRoot / ".helix_sandbox_out/MANIFEST.txt"),
              "CUDA AppContainer explicit artifact export", r);
    }

    fs::remove_all(root);
    return failed ? 1 : 0;
}
