#include "helix/build_triage.hpp"

#include <iostream>
#include <string>

int main() {
    using namespace helix;
    int failed = 0;
    auto check = [&](bool cond, const char* name) {
        if (!cond) {
            std::cerr << "FAIL: " << name << "\n";
            ++failed;
        }
    };

    const std::filesystem::path ws = "F:/HELIX/TOOL";

    // 1. MSVC + MSBuild deduplication, path normalization, note suppression
    {
        const std::string log =
            "  Compiling...\n"
            "  1>F:\\HELIX\\TOOL\\include\\helix\\foo.hpp(42,12): error C2065: 'missing_sym': undeclared identifier [F:\\HELIX\\TOOL\\build\\helix_core.vcxproj]\n"
            "  1>F:\\HELIX\\TOOL\\include\\helix\\foo.hpp(42,12): note: see declaration of 'foo'\n"
            "  1>    see reference to function template instantiation 'void bar<int>()' being compiled\n"
            "  2>C:\\Temp\\helix-box-1234\\src\\include\\helix\\foo.hpp(42,12): error C2065: 'missing_sym': undeclared identifier [C:\\Temp\\helix-box-1234\\build\\helix_core.vcxproj]\n"
            "  3>F:\\HELIX\\TOOL\\include\\helix\\foo.hpp(42,12): error C2065: 'missing_sym': undeclared identifier [F:\\HELIX\\TOOL\\build\\ui\\Helix.vcxproj]\n"
            "  agent_core.obj : error LNK2019: unresolved external symbol \"void __cdecl missing_fn(void)\" referenced in function main [F:\\HELIX\\TOOL\\build\\Helix.vcxproj]\n"
            "  NMAKE : fatal error U1077: 'cl.exe' : return code '0x2'\n";

        auto res = triage_build_output(log, ws);
        check(res.groups.size() == 3, "deduplicated into 3 unique errors");
        check(res.total_errors == 5, "total_errors counts all 5 occurrences");
        check(res.suppressed_notes >= 2, "suppressed template/note lines");
        if (res.groups.size() == 3) {
            check(res.groups[0].kind == "msvc" && res.groups[0].code == "C2065", "compile error prioritized first");
            check(res.groups[0].file == "include/helix/foo.hpp", "workspace and sandbox paths normalized to same rel path");
            check(res.groups[0].line == 42 && res.groups[0].column == 12, "line and column parsed");
            check(res.groups[0].count == 3, "3 duplicate header errors merged into count=3");
            check(res.groups[1].kind == "linker" && res.groups[1].code == "LNK2019", "linker error second");
            check(res.groups[2].kind == "nmake" && res.groups[2].code == "U1077", "nmake error third");
        }
        check(res.summary.find("[Build error triage: 3 unique (5 total") != std::string::npos, "summary header present");
        check(res.summary.find("(x3)") != std::string::npos, "duplicate count formatted");
        check(res.summary.find("raw: ") != std::string::npos, "original log line preserved as evidence");
        check(res.signature == "C2065@include/helix/foo.hpp:42; LNK2019@agent_core.obj", "stable LoopGuard signature");
    }

    // 2. NVCC + ptxas errors
    {
        const std::string log =
            "F:/HELIX/TOOL/third_party/basalt/src/kernels/cuda/gdn_window.cu(128): error: identifier \"warp_mask\" is undefined\n"
            "F:/HELIX/TOOL/third_party/basalt/src/kernels/cuda/gdn_window.cu(128): error: identifier \"warp_mask\" is undefined\n"
            "ptxas error   : Entry function '_Z6kernelv' uses too much shared data\n"
            "nvcc fatal   : Failed to compile kernel\n";

        auto res = triage_build_output(log, ws);
        check(res.groups.size() == 3, "nvcc + ptxas + nvcc fatal grouped into 3 unique errors");
        check(res.total_errors == 4, "nvcc total_errors == 4");
        if (!res.groups.empty()) {
            check(res.groups[0].kind == "nvcc" && res.groups[0].file == "third_party/basalt/src/kernels/cuda/gdn_window.cu" &&
                  res.groups[0].line == 128 && res.groups[0].count == 2, "nvcc file/line/dedup");
        }
    }

    // 3. CMake + CTest + Clang/GCC priority ordering
    {
        const std::string log =
            "The following tests FAILED:\n"
            "\t  2 - helix_cpu_ranker_test (Failed)\n"
            "src/core/read_tools.cpp:88:5: error: expected ';' before 'return'\n"
            "CMake Error at CMakeLists.txt:42 (target_link_libraries):\n"
            "  Cannot specify link libraries for target \"foo\" which is not built by this project.\n"
            "Call Stack (most recent call first):\n"
            "  CMakeLists.txt:10\n";

        auto res = triage_build_output(log, ws);
        check(res.groups.size() == 3, "cmake + clang + ctest parsed");
        if (res.groups.size() == 3) {
            check(res.groups[0].kind == "cmake" && res.groups[0].file == "CMakeLists.txt" && res.groups[0].line == 42,
                  "cmake error prioritized first");
            check(res.groups[1].kind == "clang" && res.groups[1].file == "src/core/read_tools.cpp" &&
                  res.groups[1].line == 88 && res.groups[1].column == 5, "clang/gcc error second");
            check(res.groups[2].kind == "ctest" && res.groups[2].message.find("helix_cpu_ranker_test") != std::string::npos,
                  "ctest failure third");
        }
    }

    // 4. Non-build command output should produce zero groups (no false positives)
    {
        const std::string log =
            "Hello world\n"
            "Everything ran fine.\n"
            "No compiler diagnostics here.\n";
        auto res = triage_build_output(log, ws);
        check(res.groups.empty() && res.summary.empty() && res.signature.empty(), "no false positives on plain output");
        check(extract_uncertain_error_candidates(log).empty(), "short log skips CPU ranker candidate extraction");
    }

    // 5. Uncertain unstructured failure log candidate extraction & formatting
    {
        std::string log;
        for (int i = 1; i <= 15; ++i) {
            log += "INFO step " + std::to_string(i) + ": preparing build step artifact\n";
        }
        log += "----------------------------------------\n";
        log += "Traceback (most recent call last):\n";
        log += "  File \"scripts/gen.py\", line 44, in main\n";
        log += "RuntimeError: schema validation failed for widget_v2\n";
        log += "RuntimeError: schema validation failed for widget_v2\n";  // duplicate
        log += "Cleanup finished with status 1\n";

        auto res = triage_build_output(log, ws);
        check(res.groups.empty(), "unstructured Python log yields 0 rule-based build groups");
        auto cands = extract_uncertain_error_candidates(log, 20);
        check(cands.size() >= 3 && cands.size() <= 20, "extracted bounded deduplicated candidates");
        bool has_runtime_err = false;
        int runtime_err_count = 0;
        for (const auto& c : cands) {
            if (c.find("RuntimeError: schema validation failed") != std::string::npos) {
                has_runtime_err = true;
                ++runtime_err_count;
            }
        }
        check(has_runtime_err && runtime_err_count == 1, "root cause line extracted once without duplicates");
        auto formatted = format_ranked_log_triage(cands, cands.size(), 5);
        check(formatted.find("[Build error triage (CPU ranked): top 5 of ") != std::string::npos,
              "ranked triage summary header formatted");
    }

    if (failed == 0) {
        std::cout << "BUILD-TRIAGE PASS\n";
        return 0;
    }
    std::cerr << "BUILD-TRIAGE FAILED (" << failed << ")\n";
    return 1;
}
