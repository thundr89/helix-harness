#include <helix/cpu_ranker.hpp>
#include <iostream>
#include <helix/read_tools.hpp>
#include <fstream>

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
    filesystem::remove(root / "test.cpp");
    filesystem::remove(root);
    cout << status << " " << ranked.content << endl;
    if (!plain.content.starts_with("test.cpp:1:") || !ranked.content.starts_with("test.cpp:2:") ||
        ranked.content.find("test.cpp:1:") == string::npos) return 6;
    return 0;
}
