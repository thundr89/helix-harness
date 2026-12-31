#include "helix/web_tools.hpp"
#include <iostream>

int main(int argc, char** argv) {
    using namespace helix;
    using Clock = std::chrono::steady_clock;
    const ParsedToolCall request{"search", "web_search", R"({"query":"Visual Studio 2022","max_results":3})"};
    SchemaValidator validator(builtin_helix_tools());
    auto valid = validator.validate(request);
    if (!valid.ok) return 1;
    WebTools web;
    auto start = Clock::now();
    std::atomic<bool> stop{true};
    auto result = web.execute(request, valid.parsed_args, 1200, &stop);
    if (result.ok || result.content.find("cancelled") == std::string::npos) return 2;
    stop = false;
    result = web.execute(request, valid.parsed_args, 1200, &stop, start);
    if (result.ok || result.content.find("timeout") == std::string::npos) return 3;
    auto big = valid.parsed_args;
    big.obj["query"].s.assign(513, 'a');
    if (web.execute(request, big, 1200).ok) return 4;
    std::cout << "PASS schema, cancellation, deadline and query limit\n";
    if (argc != 2 || std::string(argv[1]) != "--live") return 0;
    result = web.execute(request, valid.parsed_args, 1200);
    std::cout << result.content << "\nElapsed ms: "
              << std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-start).count() << "\n";
    return result.ok && result.content.find("https://") != std::string::npos ? 0 : 5;
}
