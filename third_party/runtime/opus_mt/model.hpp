#pragma once
#include <atomic>
#include <filesystem>
#include <memory>
#include <string>

namespace opus_mt {
// HELIX adapter for the pinned Xenova OPUS-MT INT8 exports.
class Model {
public:
    Model(const std::filesystem::path &directory, bool toHungarian);
    ~Model();
    std::string sentence(const std::string &text, const std::atomic_bool *cancel);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace opus_mt
