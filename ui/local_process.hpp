#pragma once
#include <atomic>
#include "workspace_tools.hpp"

namespace local {
// `cancel`, when set, makes the native translator return the original text mid-run.
std::string translate(const std::string &text, bool toHungarian, const std::atomic_bool *cancel = nullptr);
std::string run(const fs::path &exe, const fs::path &cwd, const std::vector<std::wstring> &args,
                size_t limit);
std::string mcpConfig(const fs::path &python, const fs::path &server, const fs::path &workspace,
                      const fs::path &model, const fs::path &cli, const std::wstring &client);
std::string utf8(const fs::path &);
fs::path wide(const std::string &);
} // namespace local
