#include <helix/agent_core.hpp>
#include <helix/build_triage.hpp>
#include <helix/cpu_ranker.hpp>
#include <iostream>
#include <helix/read_tools.hpp>
#include <fstream>

namespace {
struct SearchProbe : helix::ILlmBackend {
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
    using namespace std;
    auto end = chrono::steady_clock::now() + chrono::seconds(10);
    atomic<bool> cancel{true};
    vector<string> hits{"static void set_window_color()", "WebTools::download(url, file_path)"};
    for (int i = 2; i < 21; ++i) hits.push_back("ui/theme.cpp:" + to_string(i) + ": button_color();");
    auto original = hits;
    string query = "Where is a file downloaded from the web?";
    auto run = [&] { return helix::rank_search_hits(query, hits, cancel, end); };
    if (run() != "cancelled" || hits != original) return 1;
    cancel = false;
    auto status = run();
    cout << status << " first=" << hits.front() << endl;
    if (!status.starts_with("ranked 20") || hits.front() != original[1] ||
        hits.back() != original.back()) return 2;
    hits = original;
    end = chrono::steady_clock::now() + chrono::milliseconds(1);
    status = run();
    cout << status << endl;
    if ((status != "timeout" && status != "cancelled") || hits != original) return 3;
    const auto root = filesystem::temp_directory_path() /
        ("helix-ranker-" + to_string(chrono::steady_clock::now().time_since_epoch().count()));
    if (!filesystem::create_directory(root)) return 4;
    ofstream(root / "test.cpp") << "void sample_theme_color();\nvoid sample_download_file_from_web_url();\n";
    helix::ReadTools tools(root, {});
    helix::JsonValue args;
    string err;
    if (!helix::parse_json_strict(R"({"query":"sample_"})", args, err)) return 5;
    helix::ParsedToolCall call{"test", "search_code", "{}"};
    auto plain = tools.execute(call, args, root, 500);
    auto ranked = tools.execute(call, args, root, 500, [&](auto& rows) {
        status = helix::rank_search_hits(query, rows, cancel, chrono::steady_clock::now()+chrono::seconds(5));
    });
    cout << status << " " << ranked.content << endl;
    if (!plain.content.starts_with("test.cpp:1:") || !ranked.content.starts_with("test.cpp:2:") ||
        ranked.content.find("test.cpp:1:") == string::npos) return 6;

    // End-to-end AgentCore integration: cpu_ranker=true vs cpu_ranker=false
    {
        SearchProbe backend;
        helix::AgentCore agent(backend, root, helix::get_builtin_profile("General"));
        helix::ExecutionBudget budget;
        budget.cpu_ranker = true;
        budget.local_read_only = true;
        helix::AgentCallbacks cb;
        string rank_status, sub_agent, sub_status;
        cb.on_ranking = [&](const string& s) { rank_status = s; };
        cb.on_subagent = [&](const string& a, const string& s) { sub_agent = a; sub_status = s; };
        backend.batch = {{"c1", "search_code", R"({"query":"sample_"})"}};
        auto turn = agent.run_user_turn(query, {}, budget, cb);
        cout << "agent(on): " << rank_status << " -> " << backend.last_tool_output << endl;
        if (!turn.ok || !rank_status.starts_with("ranked 2") ||
            sub_agent != "CPU ranker" || sub_status != rank_status ||
            !backend.last_tool_output.starts_with("test.cpp:2:")) {
            filesystem::remove_all(root);
            return 7;
        }

        agent.reset();
        rank_status.clear();
        backend.last_tool_output.clear();
        budget.cpu_ranker = false;
        backend.batch = {{"c2", "search_code", R"({"query":"sample_"})"}};
        turn = agent.run_user_turn(query, {}, budget, cb);
        cout << "agent(off): " << (rank_status.empty() ? "not-called" : rank_status)
             << " -> " << backend.last_tool_output << endl;
        if (!turn.ok || !rank_status.empty() ||
            !backend.last_tool_output.starts_with("test.cpp:1:")) {
            filesystem::remove_all(root);
            return 8;
        }
    }

    // Uncertain build/script failure log ranking via AppContainer CPU ranker
    {
        string noisy_log;
        for (int i = 1; i <= 14; ++i) {
            noisy_log += "INFO step " + to_string(i) + ": checking workspace cache entry\n";
        }
        noisy_log += "INFO loading environment settings from local profile\n";
        noisy_log += "RuntimeError: database connection refused on port 5432\n";
        noisy_log += "INFO flushing telemetry buffer before exit\n";
        auto cands = helix::extract_uncertain_error_candidates(noisy_log, 20);
        if (cands.size() < 5) return 9;
        auto rstat = helix::rank_search_hits(
            "Which log line shows the root cause error, exception, or failure?",
            cands, cancel, chrono::steady_clock::now() + chrono::seconds(5));
        auto formatted = helix::format_ranked_log_triage(cands, cands.size(), 5);
        cout << "triage_rank: " << rstat << " -> " << cands.front() << endl;
        bool in_top3 = false;
        for (size_t i = 0; i < min<size_t>(3, cands.size()); ++i) {
            if (cands[i].find("RuntimeError: database connection refused") != string::npos) in_top3 = true;
        }
        if (!rstat.starts_with("ranked ") || !in_top3 ||
            formatted.find("[Build error triage (CPU ranked):") == string::npos) {
            filesystem::remove_all(root);
            return 10;
        }
    }
    filesystem::remove_all(root);
    return 0;
}
