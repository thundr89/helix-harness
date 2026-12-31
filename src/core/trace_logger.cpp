#include "helix/guardrails.hpp"
#include "helix/trace_logger.hpp"

#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>

namespace helix {

namespace {

std::string json_str(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 4);
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    out.push_back('"');
    return out;
}

std::string utc_now_iso8601() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm gmt{};
#ifdef _WIN32
    gmtime_s(&gmt, &tt);
#else
    gmtime_r(&tt, &gmt);
#endif
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02dZ",
                  gmt.tm_year + 1900, gmt.tm_mon + 1, gmt.tm_mday,
                  gmt.tm_hour, gmt.tm_min, gmt.tm_sec);
    return std::string(buf);
}

}  // namespace

TraceLogger::TraceLogger(std::filesystem::path trace_file) : trace_file_(std::move(trace_file)) {}

bool TraceLogger::log_turn(const TraceRecord& rec, std::string& err) const {
    std::error_code ec;
    if (!guardrails::writable(trace_file_.parent_path(), trace_file_)) {
        err = "Guardrails: trace path is read-only";
        return false;
    }
    if (trace_file_.has_parent_path()) {
        std::filesystem::create_directories(trace_file_.parent_path(), ec);
    }

    std::ofstream ofs(trace_file_, std::ios::app | std::ios::binary);
    if (!ofs) {
        err = "cannot open trace file: " + trace_file_.generic_string();
        return false;
    }

    std::ostringstream oss;
    oss << "{"
        << "\"schema_version\":" << json_str(rec.schema_version) << ","
        << "\"timestamp_utc\":" << json_str(utc_now_iso8601()) << ","
        << "\"profile\":" << json_str(rec.profile) << ","
        << "\"user_prompt\":" << json_str(rec.user_prompt) << ","
        << "\"final_text\":" << json_str(rec.final_text) << ","
        << "\"stop_reason\":" << json_str(rec.stop_reason) << ","
        << "\"loop_reason\":" << json_str(rec.loop_reason) << ","
        << "\"thinking_enabled\":" << (rec.thinking_enabled ? "true" : "false") << ","
        << "\"thinking_fallback\":" << (rec.thinking_fallback ? "true" : "false") << ","
        << "\"finish_reason\":" << json_str(rec.finish_reason) << ","
        << "\"reasoning_tokens\":" << rec.metrics.reasoning_tokens << ","
        << "\"turn_generated_tokens\":" << rec.total_generated << ","
        << "\"steps\":" << rec.steps << ","
        << "\"tool_calls\":" << rec.tool_calls << ","
        << "\"tool_events\":[";
    for (size_t i = 0; i < rec.tool_events.size(); ++i) {
        if (i) oss << ",";
        oss << json_str(rec.tool_events[i]);
    }
    oss << "],"
        << "\"tx_id\":" << rec.tx_id << ","
        << "\"prompt_tokens\":" << rec.metrics.prompt_tokens << ","
        << "\"reused_prompt_tokens\":" << rec.metrics.reused_prompt_tokens << ","
        << "\"generated_tokens\":" << rec.metrics.generated_tokens << ","
        << "\"tps\":" << rec.metrics.tokens_per_sec.value_or(0.0) << ","
        << "\"vram_free_min_mib\":" << rec.metrics.vram_free_min_mib.value_or(-1)
        << "}\n";

    ofs << oss.str();
    ofs.flush();
    return ofs.good();
}

}  // namespace helix
