#include "helix/agent_core.hpp"
#include "helix/skills.hpp"
#include <chrono>
#include <fstream>
#include <iostream>

using namespace helix;
namespace fs = std::filesystem;
struct Probe : ILlmBackend {
    int calls = 0;
    bool request = false, force_cap = false, last_thinking = false;
    std::vector<ParsedToolCall> batch;
    int64_t capacity = 32768;
    bool marker = false;
    bool edit = false, shell = false;
    BackendStatus load_model(const ModelConfig &) override { return {}; }
    void unload_model() override {}
    bool is_loaded() const override { return true; }
    void reset_session() override {}
    BackendCapabilities get_capabilities() const override { return {}; }
    int64_t get_context_capacity() const override { return capacity; }
    std::optional<int64_t> count_tokens(const std::vector<Message> &, const std::vector<ToolSchema> &,
                                        bool) const override {
        return 100;
    }
    BackendStatus generate_stream(RequestId id, const std::vector<Message> &messages,
                                  const std::vector<ToolSchema> &tools, const SamplingParams &sampling,
                                  StreamCallback emit, RequestMetrics *) override {
        ++calls;
        last_thinking = sampling.enable_thinking;
        if (force_cap && sampling.enable_thinking) {
            emit({id, StreamEventKind::ReasoningDelta, "hidden"});
            emit({id, StreamEventKind::Finished, {}, {}, "thinking_cap"});
            return {};
        }
        edit = shell = false;
        for (auto &tool : tools) {
            edit |= tool.name == "edit_block";
            shell |= tool.name == "run_cmd" || tool.name == "helix_action";
        }
        marker = false;
        for (auto &m : messages)
            if (m.content.find("fixture-marker") != std::string::npos)
                marker = true;
        if (!batch.empty()) {
            for (const auto& tc : batch) emit({id, StreamEventKind::ToolCallComplete, {}, tc});
            batch.clear();
        } else if (request) {
            request = false;
            emit({id, StreamEventKind::ToolCallComplete, {},
                  ParsedToolCall{"probe", "run_cmd", R"({"cmd":"echo approved-test"})"}});
        } else emit({id, StreamEventKind::ContentDelta, "OK"});
        return {};
    }
    void cancel(RequestId) override {}
    std::optional<RequestMetrics> last_metrics() const override { return {}; }
};

int main() {
    const auto temp =
        fs::temp_directory_path() /
        ("helix-skills-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(temp))
        return 1;
    const auto ws = temp / "project", home = temp / "home";
    auto write = [](fs::path dir, const std::string &data) {
        fs::create_directories(dir);
        std::ofstream(dir / "SKILL.md") << data;
    };
    write(ws / ".helix/skills/sample",
          "---\nname: 'hx-test'\ndescription: >\n  Example\n  skill\n---\nfixture-marker");
    write(home / ".agents/skills/hx-test", "duplicate");
    write(home / ".codex/skills/extra", "\"second\"");
    write(ws / "skills/large", std::string(65537, 'x'));
    int failures = 0;
    auto check = [&](bool ok, const char *name) {
        if (!ok) {
            ++failures;
            std::cerr << "FAIL " << name << "\n";
        }
    };
    {
        Probe backend;
        AgentCore agent(backend, ws, get_builtin_profile("General"));
        std::ofstream(ws / "change.cpp", std::ios::binary) << "before\r\nold\r\nstay\r\nremove\r\nafter\r\n";
        AgentCallbacks cb;
        std::string visible;
        cb.on_content_delta = [&](const std::string& part) { visible += part; };
        cb.on_approval_request = [](const auto&, const auto&) { return true; };
        backend.batch = {{"edit", "edit_block",
            R"({"path":"change.cpp","target":"before\r\nold\r\nstay\r\nremove\r\nafter\r\n","replacement":"before\r\nnew\r\nstay\r\nafter\r\n"})"}};
        const auto turn = agent.run_user_turn("edit", {}, {}, cb);
        check(turn.ok && turn.final_text == visible && visible.find("change.cpp (-2) (+1)") != visible.npos &&
              visible.find("-old\n+new\n") != visible.npos && visible.find("-remove\n") != visible.npos &&
              visible.find("-stay") == visible.npos && visible.find("@@ -2,1 +2,1 @@") != visible.npos,
              "successful edits stream and persist the actual changed lines");
        visible.clear();
        backend.batch = {{"same", "edit_block", R"({"path":"change.cpp","target":"new","replacement":"new"})"},
                         {"bad", "edit_block", R"({"path":"change.cpp","target":"missing","replacement":"new"})"}};
        check(agent.run_user_turn("test", {}, {}, cb).final_text == "OK" && visible == "OK",
              "no edit report for failed or unchanged writes");
    }
    Skills skills(ws, home);
    check(skills.list().size() == 3, "unique catalog");
    std::string s = " $hx-test $extra $hx-test task", out, err;
    check(skills.expand(s, out, err) && out.find("fixture-marker") != out.npos &&
              out.find("duplicate") == out.npos && out.find("\"second\"") != out.npos &&
              out.find("description:") == out.npos,
          "precedence and metadata");
    check(Skills::take_prefix(s) == std::vector<std::string>{"hx-test", "extra"} && s == "task", "prefix");
    check(skills.expand("plain $extra", out, err) && out == "plain $extra", "plain message");
    check(!Skills::requested("$../extra task"), "path");
    check(!skills.expand("$unknown task", out, err), "unknown");
    check(!skills.expand("$large task", out, err), "size");
    {
        Probe backend;
        AgentCore agent(backend, ws, {});
        auto run = [&](std::string text) { return agent.run_user_turn(text, {}, {}, {}).ok; };
        check(run("$hx-test task") && backend.marker, "active");
        check(backend.edit && !backend.shell, "preflight workspace tools");
        check(agent.history().at(1).content == "$hx-test task", "history");
        check(run("next") && !backend.marker, "turn isolation");
        backend.capacity = 99;
        auto before = agent.history().size();
        check(!run("$hx-test task") && backend.calls == 2 && agent.history().size() == before,
              "context limit");
    }
#ifdef _WIN32
    {
        Probe backend;
        AgentCore agent(backend, ws, get_builtin_profile("General"));
        AgentCallbacks cb;
        int approvals = 0;
        bool success = false;
        cb.on_approval_request = [&](const auto&, const PermissionResult& p) {
            ++approvals;
            return approvals == 1 && p.reason.find("echo approved-test") != std::string::npos;
        };
        cb.on_tool_result = [&](const auto&, const ToolOutput& o) {
            success = o.ok && o.content.find("approved-test") != std::string::npos;
        };
        backend.request = true;
        check(agent.run_user_turn("approve", {}, {}, cb).ok && backend.shell && success && approvals == 1,
              "approved command");
        backend.request = true;
        check(agent.run_user_turn("deny", {}, {}, cb).ok && !success && approvals == 2,
              "approval not reused");
        backend.request = true;
        check(agent.run_user_turn("no callback", {}, {}, {}).tool_calls_executed == 0 && !backend.shell,
              "missing approval");
        AgentCore locked(backend, fs::temp_directory_path().root_path(), {});
        check(locked.run_user_turn("test", {}, {}, cb).ok && !backend.shell && !backend.edit,
              "preflight read-only tools");
    }
#endif
    {
        Probe backend;
        AgentCore agent(backend, ws, get_builtin_profile("General"));
        fs::create_directories(ws / ".worktrees/other");
        std::ofstream(ws / ".worktrees/other/sample.cpp") << "needle-other";
        std::ofstream source(ws / "sample.cpp");
        source << "needle-main\n";
        for (int i = 2; i <= 250; ++i) source << i << "\n";
        source.close();
        backend.batch = {{"a", "search_code", R"({"query":"needle-"})"},
                         {"b", "search_code", R"({"query":"needle-","path":".worktrees/other"})"},
                         {"c", "read_lines", R"({"path":"sample.cpp","start":1,"end":250})"}};
        AgentCallbacks cb;
        std::vector<ToolOutput> output;
        cb.on_tool_result = [&](const auto&, const ToolOutput& o) { output.push_back(o); };
        const auto result = agent.run_user_turn("inspect", {}, {}, cb);
        check(result.ok && result.tool_calls_executed == 3 && output.size() == 3 &&
              output[0].content.find("needle-main") != std::string::npos &&
              output[0].content.find("needle-other") == std::string::npos &&
              output[1].content.find("needle-other") != std::string::npos &&
              output[2].content.find("L200:") != std::string::npos &&
              output[2].content.find("L201:") == std::string::npos, "ordered reads, scope and paging");
        backend.batch = {{"d", "list_dir", "{}"}, {"e", "list_dir", "{}"}};
        const auto recovery = agent.run_user_turn("repeat", {}, {}, cb);
        check(recovery.ok && recovery.final_text == "OK" && !recovery.loop_reason.empty() &&
              !backend.edit && recovery.tool_calls_executed == 1, "duplicate blocked, final answer without tools");
        ExecutionBudget one;
        one.max_steps = 1;
        backend.batch = {{"f", "list_dir", "{}"}};
        auto summary = agent.run_user_turn("last step", {}, one, cb);
        check(summary.ok && summary.steps_taken == 2 && summary.final_text == "OK" && !backend.edit,
              "last read gets a tool-free summary");
        backend.batch = {{"g", "list_dir", "{}"}, {"h", "list_dir", "{}"}};
        summary = agent.run_user_turn("last duplicate", {}, one, cb);
        check(summary.ok && summary.steps_taken == 2 && summary.final_text == "OK" && !backend.edit &&
              !summary.loop_reason.empty(), "duplicate on last step gets a summary");
        LoopGuard guard;
        const std::string path = ".worktrees/runtime-multimodal-sandbox/src/core/read_tools.cpp";
        guard.feed_stream_text("Read " + path);
        guard.feed_stream_text(" and search " + path);
        check(!guard.feed_stream_text(" then inspect " + path).triggered, "recurring filename");
    }
    {
        Probe backend;
        AgentCore agent(backend, ws, get_builtin_profile("General"));
        agent.restore_chat({{Role::User,"old"}, {Role::Assistant,"discard this"}});
        agent.restore_chat({{Role::User,"current"}, {Role::Assistant,"remember this"}});
        auto root = fs::weakly_canonical(ws).generic_u8string();
        check(agent.history().size() == 3 && agent.history()[1].content == "current" &&
              agent.history()[0].content.find(std::string(root.begin(), root.end())) != std::string::npos,
              "workspace and selected chat");
        backend.force_cap = true;
        ExecutionBudget one;
        one.max_steps = 1;
        auto r = agent.run_user_turn("question", {}, one, {});
        check(r.ok && r.thinking_fallback && backend.calls == 2 && !backend.last_thinking &&
              r.final_text == "OK" && agent.history().size() == 5, "one bounded thinking recovery");
        backend.force_cap = false;
        check(agent.run_user_turn("next", {}, one, {}).ok && backend.last_thinking,
              "thinking setting retained for next turn");
    }
    {
        Probe backend;
        AgentCore worker(backend, ws, get_builtin_profile("General"));
        ExecutionBudget budget;
        budget.local_read_only = true;
        backend.batch = {{"x","web_search",R"({"query":"forbidden"})"},
                         {"y","run_cmd",R"({"cmd":"echo forbidden"})"}};
        auto delegated = worker.run_user_turn("$unknown read", {}, budget, {});
        check(delegated.ok && !backend.shell && !backend.edit && delegated.tool_calls_executed == 0,
              "MCP local reads only, no skill expansion");
    }
    fs::remove_all(temp);
    std::cout << "Skill tests failed: " << failures << "\n";
    return failures ? 1 : 0;
}
