#pragma once

#include "helix/llm_backend.hpp"
#include "helix/model_dialect.hpp"

#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

namespace helix {

class BasaltLocalBackend final : public ILlmBackend {
public:
    BasaltLocalBackend();
    ~BasaltLocalBackend() override;

    BackendStatus load_model(const ModelConfig& cfg) override;
    void unload_model() override;
    bool is_loaded() const override;
    void reset_session() override;

    BackendCapabilities get_capabilities() const override;
    int64_t get_context_capacity() const override;
    std::optional<int64_t> count_tokens(const std::vector<Message>& messages,
                                        const std::vector<ToolSchema>& tools,
                                        bool enable_thinking) const override;

    BackendStatus generate_stream(RequestId request_id,
                                  const std::vector<Message>& messages,
                                  const std::vector<ToolSchema>& tools,
                                  const SamplingParams& sampling,
                                  StreamCallback on_event,
                                  RequestMetrics* out_metrics = nullptr) override;

    void cancel(RequestId request_id) override;

    std::optional<RequestMetrics> last_metrics() const override;
    std::optional<EngineTelemetry> get_telemetry() const override;

    /// Helper for 0B token-ID parity verification against Basalt's Python server.
    bool encode_prompt_tokens(const std::vector<Message>& messages,
                              const std::vector<ToolSchema>& tools,
                              bool enable_thinking,
                              std::vector<int32_t>& out_tokens,
                              std::string& out_rendered,
                              std::string& err) const;

private:
    BackendStatus generate_locked(RequestId, const std::vector<Message>&, const std::vector<ToolSchema>&,
                                  const SamplingParams&, StreamCallback, RequestMetrics*);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace helix
