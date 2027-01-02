#include "helix/git_triage.hpp"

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

    // 1. Multi-file unified diff with hunks, binary file, churn ranking
    {
        const std::string diff =
            "diff --git a/src/small.cpp b/src/small.cpp\n"
            "--- a/src/small.cpp\n"
            "+++ b/src/small.cpp\n"
            "@@ -10,2 +10,3 @@\n"
            " int a = 1;\n"
            "+int b = 2;\n"
            "diff --git a/src/big.cpp b/src/big.cpp\n"
            "--- a/src/big.cpp\n"
            "+++ b/src/big.cpp\n"
            "@@ -42,3 +42,5 @@\n"
            "-old1();\n"
            "+new1();\n"
            "+new2();\n"
            "+new3();\n"
            "@@ -100,1 +102,2 @@\n"
            "+tail();\n"
            "diff --git a/assets/icon.png b/assets/icon.png\n"
            "Binary files a/assets/icon.png and b/assets/icon.png differ\n";

        auto r = summarize_git_output("diff", diff);
        check(r.files.size() == 3, "3 files parsed");
        check(r.total_added == 5 && r.total_removed == 1 && r.total_hunks == 3, "totals accurate");
        if (r.files.size() == 3) {
            check(r.files[0].path == "src/big.cpp" && r.files[0].added == 4 && r.files[0].removed == 1 &&
                  r.files[0].hunks == 2 && r.files[0].first_line == 42, "largest churn file ranked first");
            check(r.files[1].path == "src/small.cpp" && r.files[1].first_line == 10, "second file ranked second");
            check(r.files[2].path == "assets/icon.png" && r.files[2].binary, "binary file detected");
        }
        check(r.summary.find("[Git diff triage: 3 files (+5/-1, 3 hunks)]") != std::string::npos,
              "summary header formatted");
        check(r.summary.find("assets/icon.png (binary)") != std::string::npos, "binary marker shown");
        check(r.status == "3 files (+5/-1)", "compact UI status");
    }

    // 2. Small single-file diff produces zero overhead / empty summary
    {
        const std::string tiny =
            "diff --git a/src/one.cpp b/src/one.cpp\n"
            "--- a/src/one.cpp\n"
            "+++ b/src/one.cpp\n"
            "@@ -1,1 +1,1 @@\n"
            "-x\n"
            "+y\n";
        auto r = summarize_git_output("diff", tiny);
        check(r.summary.empty() && r.status.empty(), "small single-file diff skipped");
    }

    // 3. Large git status output summarized by category
    {
        std::string st = "## main\n";
        for (int i = 0; i < 6; ++i) st += " M src/file" + std::to_string(i) + ".cpp\n";
        for (int i = 0; i < 4; ++i) st += "M  include/hdr" + std::to_string(i) + ".hpp\n";
        for (int i = 0; i < 5; ++i) st += "?? notes" + std::to_string(i) + ".txt\n";
        st += " D old.cpp\n";
        auto r = summarize_git_output("status", st);
        check(r.summary.find("[Git status triage: 16 entries (staged=4, modified=6, untracked=5, deleted=1)]") != std::string::npos,
              "large status counts accurate");
        check(!r.status.empty(), "status triage emits UI status");
    }

    // 4. Unsupported operation (e.g. branches) ignored
    {
        auto r = summarize_git_output("branches", "* main\n  strata\n");
        check(r.summary.empty(), "branches operation untouched");
    }

    if (failed == 0) {
        std::cout << "GIT-TRIAGE PASS\n";
        return 0;
    }
    std::cerr << "GIT-TRIAGE FAILED (" << failed << ")\n";
    return 1;
}
