#pragma once
#include <filesystem>

namespace helix::guardrails {
namespace fs = std::filesystem;
fs::path temp();
fs::path sandbox();
bool link(const fs::path &path);
bool within(const fs::path &root, const fs::path &target);
bool writable(const fs::path &workspace, const fs::path &target);
} // namespace helix::guardrails
