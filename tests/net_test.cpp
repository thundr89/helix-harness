#include <helix/connectors.hpp>
#include <helix/cloud_privacy.hpp>
#include <helix/cloud_provider.hpp>
#include <iostream>

int main(int argc, char **argv) {
    using namespace helix;
    if (allowed_endpoint("http://example.test/chat/completions") ||
        allowed_endpoint("https://a@b/chat/completions") ||
        allowed_endpoint("http://127.0.0.1.evil/chat/completions") ||
        !allowed_endpoint("http://127.0.0.1:1234/v1/chat/completions")) return 1;
    for (auto s : {R"({"Authorization":"secret"})",R"({"Authorization": "Bearer secret"})",
                   R"({"api-key":"secret"})","secret"})
        if (safe_headers(s).find("secret") != std::string::npos) return 2;
    for (auto name : {"ftp","ssh","comfyui","blender"}) {
        ParsedToolCall call{"no",name,R"({"profile":"missing","action":"upload","path":"../outside"})"};
        auto perm = connectors::preview(std::filesystem::current_path(),call);
        if (perm.decision != PermissionDecision::Deny) return 3;
        if (connectors::run(std::filesystem::current_path(),call,perm,false,std::chrono::steady_clock::now()).ok)
            return 4;
    }
    if (argc == 3 && std::string(argv[1]) == "--mock") {
        auto backend = compatible_backend(std::string("http://127.0.0.1:")+argv[2]+"/v1/chat/completions");
        if (!backend->load_model({"test"}).ok) return 7;
        for (int i=1;i<=7;++i) {
            std::string visible;
            int calls = 0;
            auto status = backend->generate_stream(i,{{Role::User,"fixture"}},{{"probe","inspect","{}"}},{},
                [&](const StreamEvent &ev) {
                    if (ev.kind == StreamEventKind::ContentDelta) visible += ev.text;
                    if (ev.tool_call && ev.tool_call->arguments_json == "{}") ++calls;
                    return i != 3;
                });
            if (status.ok != (i == 1) || calls != (i == 1 ? 1 : 0)) return 8;
            if (i == 1 && visible != "hello") return 9;
            if (i == 7 && status.error.find("rate limit") == std::string::npos) return 10;
        }
    }
    if (argc == 2) {
        auto root = std::filesystem::canonical(argv[1]);
        for (auto action : {"version", "inspect", "preview"}) {
            ParsedToolCall call{"test","blender",std::string(R"({"profile":"blender","path":"fixture.blend","action":")")+action+"\"}"};
            auto approval = connectors::preview(root,call);
            if (approval.decision != PermissionDecision::RequireApproval) {
                std::cerr << approval.reason;
                return 5;
            }
            auto reply = connectors::run(root,call,approval,false,std::chrono::steady_clock::now()+std::chrono::seconds(90));
            std::cout << reply.content << '\n';
            if (!reply.ok) return 6;
        }
    }
    std::cout << "Endpoint, credential and connector denial checks passed\n";
}
