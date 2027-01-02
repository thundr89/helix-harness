#include "helix/agent_core.hpp"
#include "helix/change_review.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace {
struct EditProbe : helix::ILlmBackend {
    std::vector<helix::ParsedToolCall> batch;
    std::string last_tool_output;
    helix::BackendStatus load_model(const helix::ModelConfig&) override { return {}; }
    void unload_model() override {}
    bool is_loaded() const override { return true; }
    void reset_session() override {}
    helix::BackendCapabilities get_capabilities() const override { return {}; }
    int64_t get_context_capacity() const override { return 32768; }
    std::optional<int64_t> count_tokens(const std::vector<helix::Message>&,
                                        const std::vector<helix::ToolSchema>&, bool) const override {
        return 100;
    }
    helix::BackendStatus generate_stream(helix::RequestId id,
                                         const std::vector<helix::Message>& messages,
                                         const std::vector<helix::ToolSchema>&,
                                         const helix::SamplingParams&,
                                         helix::StreamCallback emit,
                                         helix::RequestMetrics*) override {
        for (const auto& m : messages) {
            if (m.role == helix::Role::Tool) last_tool_output = m.content;
        }
        if (!batch.empty()) {
            for (const auto& tc : batch) emit({id, helix::StreamEventKind::ToolCallComplete, {}, tc});
            batch.clear();
        } else {
            emit({id, helix::StreamEventKind::ContentDelta, "OK"});
        }
        return {};
    }
    void cancel(helix::RequestId) override {}
    std::optional<helix::RequestMetrics> last_metrics() const override { return {}; }
};
}  // namespace

int main() {
    using namespace helix;
    int failed = 0;
    auto check = [&](bool cond, const char* name) {
        if (!cond) {
            std::cerr << "FAIL: " << name << "\n";
            ++failed;
        }
    };

    // 1. Secret detection only on newly added lines (not pre-existing lines)
    {
        const std::string old_b = "const char* kept = \"ghp_1234567890abcdef123456\";\nint x = 1;";
        const std::string new_b = "const char* kept = \"ghp_1234567890abcdef123456\";\nconst char* leaked = \"sk-proj-abcdef0123456789XYZ\";";
        auto r = review_edit_change("src/config.cpp", old_b, new_b, 10);
        check(r.findings.size() == 1, "only newly introduced secret flagged");
        if (r.findings.size() == 1) {
            check(r.findings[0].severity == "high" && r.findings[0].category == "secret" &&
                  r.findings[0].line == 11, "secret finding anchored to exact line 11");
        }
    }

    // 2. Unbalanced delimiters caught, but braces inside strings/comments ignored
    {
        const std::string clean_old = "int a() { return 1; }";
        const std::string clean_new = "int a() { /* { */ const char* s = \"{\"; return 2; }";
        auto r_clean = review_edit_change("src/a.cpp", clean_old, clean_new, 5);
        check(r_clean.findings.empty(), "braces inside strings and comments do not trigger syntax finding");

        const std::string broken_new = "int a() { if (true) { return 2; }";
        auto r_broken = review_edit_change("src/a.cpp", clean_old, broken_new, 5);
        check(r_broken.findings.size() == 1 && r_broken.findings[0].category == "syntax" &&
              r_broken.findings[0].severity == "high", "unbalanced curly brace detected");
    }

    // 3. Cap at 3 findings and sort high severity before medium
    {
        const std::string old_b = "void f() { return; }";
        const std::string new_b =
            "void f() {\n"
            "  // TODO: clean up\n"
            "  try { strcpy(dst, src); } catch (...) {}\n"
            "  system(cmd);\n"
            "  assert(false);\n"
            "}";
        auto r = review_edit_change("src/f.cpp", old_b, new_b, 20);
        check(r.findings.size() == 3, "findings capped at 3");
        if (r.findings.size() == 3) {
            check(r.findings[0].severity == "high" && r.findings[1].severity == "high",
                  "high-severity safety findings ranked ahead of medium findings");
        }
    }

    // 4. Large pure deletion check
    {
        std::string old_b;
        for (int i = 0; i < 22; ++i) old_b += "int v" + std::to_string(i) + " = 0;\n";
        auto r = review_edit_change("src/big.cpp", old_b, "", 100);
        check(r.findings.size() == 1 && r.findings[0].category == "scope" && r.findings[0].line == 100,
              "large pure deletion flagged at start line");
    }

    // 5. End-to-end AgentCore + edit_block integration
    {
        const auto root = std::filesystem::temp_directory_path() /
            ("helix-review-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(root);
        std::ofstream(root / "sample.cpp") << "int safe_fn() {\n    return 1;\n}\n";

        EditProbe backend;
        AgentCore agent(backend, root, get_builtin_profile("General"));
        AgentCallbacks cb;
        std::string visible;
        std::string last_agent, last_status;
        cb.on_content_delta = [&](const std::string& s) { visible += s; };
        cb.on_subagent = [&](const std::string& a, const std::string& st) {
            last_agent = a;
            last_status = st;
        };
        cb.on_approval_request = [](const auto&, const auto&) { return true; };

        // Suspicious edit -> tool output includes [Change review:], user visible diff stays clean
        backend.batch = {{"e1", "edit_block",
            R"({"path":"sample.cpp","target":"    return 1;","replacement":"    system(\"dir\");\n    return 1;"})"}};
        auto turn = agent.run_user_turn("update sample", {}, {}, cb);
        check(turn.ok, "agent turn with suspicious edit succeeded");
        check(backend.last_tool_output.find("[Change review:") != std::string::npos &&
              backend.last_tool_output.find("sample.cpp:2") != std::string::npos,
              "model tool output contains line-anchored change review");
        check(last_agent == "Change review" && last_status == "1 item to verify",
              "on_subagent reports Change review finding count");
        check(visible.find("[Change review:") == std::string::npos,
              "user-facing edit diff remains clean without internal review block");

        // Clean edit -> no [Change review:] noise, on_subagent reports "clean"
        agent.reset();
        backend.last_tool_output.clear();
        last_agent.clear();
        last_status.clear();
        backend.batch = {{"e2", "edit_block",
            R"({"path":"sample.cpp","target":"    return 1;","replacement":"    return 2;"})"}};
        turn = agent.run_user_turn("clean update", {}, {}, cb);
        check(turn.ok && backend.last_tool_output.find("[Change review:") == std::string::npos,
              "clean edit emits zero change-review noise");
        check(last_agent == "Change review" && last_status == "clean",
              "on_subagent reports clean edit");

        // Disabled via ExecutionBudget::change_review = false -> skipped completely
        agent.reset();
        backend.last_tool_output.clear();
        last_agent.clear();
        last_status.clear();
        ExecutionBudget off_budget;
        off_budget.change_review = false;
        backend.batch = {{"e3", "edit_block",
            R"({"path":"sample.cpp","target":"    return 2;","replacement":"    system(\"calc\");\n    return 2;"})"}};
        turn = agent.run_user_turn("disabled review", {}, off_budget, cb);
        check(turn.ok && backend.last_tool_output.find("[Change review:") == std::string::npos && last_agent.empty(),
              "change_review=false skips review and emits no subagent event");

        std::filesystem::remove_all(root);
    }

    if (failed == 0) {
        std::cout << "CHANGE-REVIEW PASS\n";
        return 0;
    }
    std::cerr << "CHANGE-REVIEW FAILED (" << failed << ")\n";
    return 1;
}
