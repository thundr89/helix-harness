#include <helix/cloud_provider.hpp>
#include <helix/cloud_privacy.hpp>
#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <map>
#include <mutex>
#include <set>

namespace helix {
namespace {
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;

Json payload(const std::string &model, const std::vector<Message> &messages,
             const std::vector<ToolSchema> &tools, const SamplingParams &params) {
    Json body{{"model",model},{"stream",true},{"temperature",params.temperature},
              {"max_tokens",params.max_tokens},{"messages",Json::array()}};
    for (auto &m : messages) {
        if (!m.images.empty()) throw std::invalid_argument("Images unsupported");
        static constexpr const char *roles[]{"system","user","assistant","tool"};
        Json item{{"role",roles[int(m.role)]},{"content",m.content}};
        if (m.role == Role::Tool) item["tool_call_id"] = m.tool_call_id;
        for (auto &call : m.tool_calls)
            item["tool_calls"].push_back({{"id",call.call_id},{"type","function"},
                {"function",{{"name",call.name},{"arguments",call.arguments_json}}}});
        body["messages"].push_back(std::move(item));
    }
    for (auto &tool : tools)
        body["tools"].push_back({{"type","function"},{"function",{{"name",tool.name},
            {"description",tool.description},{"parameters",Json::parse(tool.parameters_json_schema)}}}});
    return body;
}

struct Stream {
    RequestId id;
    StreamCallback callback;
    std::atomic<RequestId> &cancelled;
    std::string buffer, finish;
    std::map<int, ParsedToolCall> calls;
    bool done = false, stopped = false, bad = false;
    size_t bytes = 0;
    bool emit(StreamEvent ev) {
        if (cancelled == id || !callback(ev)) stopped = true;
        return !stopped;
    }
    void line(std::string s) {
        if (!s.empty() && s.back() == '\r') s.pop_back();
        if (!s.starts_with("data:")) return;
        s.erase(0, s.find_first_not_of(" \t", 5));
        if (s == "[DONE]") { done = true; return; }
        auto event = Json::parse(s);
        if (event.contains("error") || done) throw std::runtime_error("provider");
        auto &choices = event.at("choices");
        if (choices.empty()) return;
        auto &choice = choices.at(0);
        auto &d = choice.at("delta");
        if (d["content"].is_string())
            emit({id,StreamEventKind::ContentDelta,d["content"].get<std::string>()});
        for (auto &call : d["tool_calls"]) {
            auto &out = calls[call.at("index").get<int>()];
            if (call["id"].is_string()) out.call_id += call["id"].get<std::string>();
            auto &f = call["function"];
            if (f["name"].is_string()) out.name += f["name"].get<std::string>();
            if (f["arguments"].is_string()) out.arguments_json += f["arguments"].get<std::string>();
        }
        if (choice["finish_reason"].is_string()) finish = choice["finish_reason"].get<std::string>();
    }
    static size_t receive(char *ptr, size_t size, size_t count, void *ctx) noexcept {
        auto &s = *static_cast<Stream *>(ctx);
        try {
            auto n = size * count;
            if ((s.bytes += n) > 8 * 1024 * 1024) return 0;
            s.buffer.append(ptr,n);
            for (size_t pos; (pos = s.buffer.find('\n')) != std::string::npos;) {
                s.line(s.buffer.substr(0,pos));
                s.buffer.erase(0,pos+1);
                if (s.stopped) return 0;
            }
            return n;
        } catch (...) { s.bad = true; return 0; }
    }
    static int progress(void *ctx, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
        auto &s = *static_cast<Stream *>(ctx);
        return s.cancelled == s.id;
    }
};

class Compatible final : public ILlmBackend {
    std::string endpoint, model;
    bool azure, review;
    int64_t capacity = 0;
    std::atomic<RequestId> cancelled{UINT64_MAX};
    mutable std::mutex mu;
    std::optional<RequestMetrics> last;
    Clock::time_point retry_after{};
public:
    Compatible(std::string url, bool useAzure, bool delegate) : endpoint(std::move(url)), azure(useAzure), review(delegate) {}
    BackendStatus load_model(const ModelConfig &cfg) override {
        static const auto init = curl_global_init(CURL_GLOBAL_DEFAULT);
        if (init || !allowed_endpoint(endpoint) || cfg.model_path.empty())
            return BackendStatus::fail("Check the completions URL and model identifier.");
        model = cfg.model_path;
        capacity = cfg.max_context;
        return BackendStatus::success();
    }
    void unload_model() override { model.clear(); }
    void reset_session() override {}
    bool is_loaded() const override { return !model.empty(); }
    BackendCapabilities get_capabilities() const override {
        BackendCapabilities caps;
        caps.supports_cancel_before_first_token = true;
        return caps;
    }
    int64_t get_context_capacity() const override { return capacity; }
    std::optional<int64_t> count_tokens(const std::vector<Message>&,const std::vector<ToolSchema>&,bool) const override {
        return std::nullopt;
    }
    void cancel(RequestId id) override { cancelled = id; }
    std::optional<RequestMetrics> last_metrics() const override { std::lock_guard lock(mu); return last; }
    BackendStatus generate_stream(RequestId id, const std::vector<Message> &messages,
            const std::vector<ToolSchema> &tools, const SamplingParams &params, StreamCallback cb,
            RequestMetrics *metrics) override {
        if (!is_loaded()) return BackendStatus::fail("Provider not configured.");
        auto started = Clock::now();
        if (started < retry_after) return BackendStatus::fail("Provider rate limit. Retry later.");
        std::string body;
        try {
            auto data = payload(model,messages,tools,params);
            if (review && !tools.empty() && !messages.empty() && messages.back().role == Role::User)
                data["tool_choice"] = "required";
            body = data.dump();
        }
        catch (...) { return BackendStatus::fail("Unsupported attachment or invalid request."); }
        if (body.size() > 4*1024*1024) return BackendStatus::fail("Request exceeds 4 MiB.");
        std::unique_ptr<CURL,decltype(&curl_easy_cleanup)> h(curl_easy_init(),curl_easy_cleanup);
        if (!h) return BackendStatus::fail("HTTP unavailable.");
        Stream stream{id,std::move(cb),cancelled};
        std::unique_ptr<curl_slist,decltype(&curl_slist_free_all)> headers(
            curl_slist_append(nullptr,"Content-Type: application/json"),curl_slist_free_all);
        if (!headers) return BackendStatus::fail("HTTP header allocation failed.");
        if (endpoint.starts_with("https://")) {
            auto bound = std::getenv(azure ? "HELIX_AZURE_ENDPOINT" : "HELIX_CLOUD_ENDPOINT");
            if (!bound || endpoint != bound) return BackendStatus::fail("Credential endpoint does not match URL.");
            auto key = std::getenv(azure ? "HELIX_AZURE_API_KEY" : "HELIX_CLOUD_API_KEY");
            if (!key || !*key || std::string_view(key).find_first_of("\r\n") != std::string_view::npos)
                return BackendStatus::fail("Missing or invalid provider credential.");
            std::string auth = std::string(azure ? "api-key: " : "Authorization: Bearer ") + key;
            if (!curl_slist_append(headers.get(),auth.c_str())) return BackendStatus::fail("HTTP header allocation failed.");
        }
        auto c = h.get();
        curl_easy_setopt(c,CURLOPT_URL,endpoint.c_str());
        curl_easy_setopt(c,CURLOPT_PROTOCOLS_STR,"http,https");
        curl_easy_setopt(c,CURLOPT_NOPROXY,"127.0.0.1");
        curl_easy_setopt(c,CURLOPT_HTTPHEADER,headers.get());
        curl_easy_setopt(c,CURLOPT_POSTFIELDS,body.c_str());
        curl_easy_setopt(c,CURLOPT_CONNECTTIMEOUT,10L);
        curl_easy_setopt(c,CURLOPT_TIMEOUT,120L);
        curl_easy_setopt(c,CURLOPT_FAILONERROR,1L);
        curl_easy_setopt(c,CURLOPT_WRITEFUNCTION,Stream::receive);
        curl_easy_setopt(c,CURLOPT_WRITEDATA,&stream);
        curl_easy_setopt(c,CURLOPT_NOPROGRESS,0L);
        curl_easy_setopt(c,CURLOPT_XFERINFOFUNCTION,Stream::progress);
        curl_easy_setopt(c,CURLOPT_XFERINFODATA,&stream);
        auto code = curl_easy_perform(c);
        long status = 0;
        curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&status);
        if (stream.stopped || cancelled == id) {
            stream.callback({id,StreamEventKind::Cancelled});
            return BackendStatus::fail("Cancelled");
        }
        if (status == 429) {
            retry_after = Clock::now()+std::chrono::seconds(30);
            return BackendStatus::fail("Rate limited. Wait 30 seconds.");
        }
        if (status == 401 || status == 403) return BackendStatus::fail("Provider rejected credentials.");
        if (code == CURLE_OPERATION_TIMEDOUT) return BackendStatus::fail("Provider timeout.");
        if (code || status != 200 || !stream.done || stream.finish.empty() || stream.bad)
            return BackendStatus::fail("Invalid or incomplete provider stream (HTTP "+std::to_string(status)+").");
        std::set<std::string> seen;
        for (auto &[index,call] : stream.calls) {
            if (stream.finish != "tool_calls" || call.call_id.empty() || !seen.insert(call.call_id).second ||
                call.name.empty() || !Json::parse(call.arguments_json,nullptr,false).is_object())
                return BackendStatus::fail("Incomplete tool call.");
        }
        for (auto &[index,call] : stream.calls)
            if (!stream.emit({id,StreamEventKind::ToolCallComplete,{},call})) return BackendStatus::fail("Cancelled");
        RequestMetrics m;
        m.request_id = id;
        m.total_ms = std::chrono::duration<double,std::milli>(Clock::now()-started).count();
        if (metrics) *metrics = m;
        { std::lock_guard lock(mu); last = m; }
        stream.emit({id,StreamEventKind::Finished,{},std::nullopt,stream.finish});
        return BackendStatus::success();
    }
};
}
std::unique_ptr<ILlmBackend> compatible_backend(std::string endpoint,bool azure,bool review) {
    return std::make_unique<Compatible>(std::move(endpoint),azure,review);
}
}
