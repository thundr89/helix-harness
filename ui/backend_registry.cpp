#include "backend_registry.hpp"
#include <helix/cloud_provider.hpp>
#include <helix/basalt_local_backend.hpp>
#ifdef HELIX_NATIVE_STRATA
#include <helix/strata_local_backend.hpp>
#endif

namespace helix::ui_backend {
namespace {
ModelConfig basaltConfig(const Selection &s) {
    ModelConfig cfg;
    cfg.model_path = s.model;
    cfg.max_context = s.context;
    cfg.kv_format = s.values.at("kv");
    cfg.kv_pool_full = s.values.at("pool") == "Full";
    cfg.spec = std::stoi(s.values.at("spec"));
    cfg.vram_reserve_mib = std::stoi(s.values.at("reserve"));
    return cfg;
}
std::string basaltName(const std::string &path) {
    const auto name = path.substr(path.find_last_of("/\\") + 1);
    return name.starts_with("Gemma-4-12B") ? "Gemma 4 12B" : name;
}
#ifdef HELIX_NATIVE_STRATA
// The Strata backend fixes its own engine arguments (int8 KV, draft window 2,
// direct PLE I/O); only the model, the context and the VRAM reserve come from
// the selection.  Non-ASCII model paths are a documented limitation: the
// engine receives its argv as UTF-8, ASCII paths always work.
ModelConfig strataConfig(const Selection &s) {
    ModelConfig cfg;
    cfg.model_path = s.model;
    cfg.max_context = s.context;
    cfg.vram_reserve_mib = std::stoi(s.values.at("reserve"));
    return cfg;
}
std::string strataName(const std::string &path) {
    const auto name = path.substr(path.find_last_of("/\\") + 1);
    const auto dot = name.find_last_of('.');
    return dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
}
#endif
} // namespace

const std::vector<Provider> &providers() {
    static const std::vector<Provider> entries{
        {"basalt",
         "Basalt",
         "Gemma 4 / Qwen 3.5 / Qwen 4 model pack",
         L"Basalt models\0*.basalt\0",
         R"(E:\basalt-v0.11.0-windows-x64\bin\models\Gemma-4-12B-it-NVFP4-F8.basalt)",
         {{"kv", "KV precision", {"fp8", "fp16", "nvfp4"}},
          {"pool", "KV allocation", {"Full", "Dynamic"}},
          {"spec", "Draft window (0 = off)", {"7", "0", "2", "4"}},
          {"reserve", "VRAM reserve (MiB)", {"1024", "1536", "2048", "3072", "4096"}}},
         [](const Selection &) -> std::unique_ptr<ILlmBackend> { return std::make_unique<BasaltLocalBackend>(); },
         basaltConfig,
         basaltName},
#ifdef HELIX_NATIVE_STRATA
        {"strata",
         "Strata",
         "Prepared Qwen4 model (.strata, run config or .gguf)",
         L"Strata models\0*.strata;*.json;*.gguf\0",
         "",
         {{"reserve", "VRAM reserve (MiB)", {"1536", "2048", "3072", "4096"}}},
         [](const Selection &) -> std::unique_ptr<ILlmBackend> { return make_strata_backend(); },
         strataConfig,
         strataName},
#endif
        {"compatible", "OpenAI compatible / LM Studio", "Model ID", nullptr, "", {},
         [](const Selection &s) { return compatible_backend(s.values.at("endpoint")); },
         [](const Selection &s) { ModelConfig cfg; cfg.model_path = s.model; cfg.max_context = s.context; return cfg; },
         [](const std::string &name) { return name; }},
        {"azure", "Azure OpenAI v1", "Deployment ID", nullptr, "", {},
         [](const Selection &s) { return compatible_backend(s.values.at("endpoint"),true); },
         [](const Selection &s) { ModelConfig cfg; cfg.model_path = s.model; cfg.max_context = s.context; return cfg; },
         [](const std::string &name) { return name; }}};
    return entries;
}
} // namespace helix::ui_backend
