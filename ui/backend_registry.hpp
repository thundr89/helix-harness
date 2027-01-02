#pragma once
#include <helix/llm_backend.hpp>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace helix::ui_backend {
struct Option {
    std::string key, label;
    std::vector<std::string> choices; // first choice is the default
    bool checkbox = false;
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
    std::unique_ptr<ILlmBackend> (*create)(const Selection &);
    ModelConfig (*configuration)(const Selection &);
    std::string (*displayName)(const std::string &);
    Selection defaults() const {
        Selection result;
        result.model = defaultModel;
        if (!fileFilter) result.values["endpoint"] = "http://127.0.0.1:1234/v1/chat/completions";
        for (const auto &option : options)
            result.values[option.key] = option.choices.front();
        return result;
    }
};
const std::vector<Provider> &providers();
} // namespace helix::ui_backend
