#pragma once
#include <helix/llm_backend.hpp>
#include <helix/cloud_provider_impl.hpp>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace helix::ui_backend {
struct Option {
    std::string key, label;
    std::vector<std::string> choices; // first choice is the default
};
struct Selection {
    std::string model;
    int context = 32768;
    std::map<std::string, std::string> values;
    bool operator==(const Selection &) const = default;
};
struct Provider {
    std::string id, name, modelHint;
    const wchar_t *fileFilter; // null for a model identifier instead of a file
    std::string defaultModel;
    std::vector<Option> options;
    std::unique_ptr<ILlmBackend> (*create)();
    ModelConfig (*configuration)(const Selection &);
    std::string (*displayName)(const std::string &);
    Selection defaults() const {
        Selection result;
        result.model = defaultModel;
        for (const auto &option : options)
            result.values[option.key] = option.choices.front();
        return result;
    }
};

// Cloud provider factory (no file filter - uses model ID instead)
struct CloudProvider {
    std::string id, name, modelHint;
    const wchar_t *fileFilter = nullptr;  // null for API key/model ID
    std::string defaultModel;             // Model identifier from config
    std::vector<std::string> cloud_options; // e.g., API endpoint selection
    std::unique_ptr<ILlmBackend> (*create)();
    ModelConfig (*configuration)(const Selection &);
    std::string (*displayName)(const std::string &);

    bool is_cloud() const { return true; }  // Distinguish from file-based backends
};

// Register cloud providers with the UI (Azure/OpenAI API for cloud inference)
extern "C" const std::vector<CloudProvider> g_cloud_providers[] = {
    {
        .id = "azure",
        .name = "Azure/OpenAI",
        .fileFilter = nullptr,
        .defaultModel = "",  // User specifies in config
        .cloud_options = {}, // Will be populated from model endpoint catalog if available
        .create = create_azure_backend,
        .configuration = nullptr, // Cloud uses inline ModelConfig from API response
        .displayName = [](const std::string &id) { return id; }
    }
};

// Helper function for provider selection in settings UI (local + cloud combined)
const std::vector<Provider> &providers();
const std::vector<CloudProvider> &cloud_providers();
} // namespace helix::ui_backend
