#include "helix/agent_core.hpp"
#include "helix/skills.hpp"
#include <chrono>
#include <fstream>
#include <iostream>

using namespace helix;
namespace fs = std::filesystem;
struct Probe : ILlmBackend {
    int calls = 0;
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
                                  const std::vector<ToolSchema> &tools, const SamplingParams &,
                                  StreamCallback emit, RequestMetrics *) override {
        ++calls;
        edit = shell = false;
        for (auto &tool : tools) {
            edit |= tool.name == "edit_block";
            shell |= tool.name == "run_cmd" || tool.name == "helix_action";
        }
        marker = false;
        for (auto &m : messages)
            if (m.content.find("fixture-marker") != std::string::npos)
                marker = true;
        emit({id, StreamEventKind::ContentDelta, "OK"});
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
        AgentCore locked(backend, fs::temp_directory_path().root_path(), {});
        check(locked.run_user_turn("test", {}, {}, {}).ok && !backend.shell && !backend.edit,
              "preflight read-only tools");
    }
#endif
    fs::remove_all(temp);
    std::cout << "Skill tests failed: " << failures << "\n";
    return failures ? 1 : 0;
}
