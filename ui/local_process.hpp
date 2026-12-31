#pragma once
#include "workspace_tools.hpp"

namespace local {
std::string translate(const std::string &text, bool toHungarian);
std::string run(const fs::path &exe, const fs::path &cwd, const std::vector<std::wstring> &args,
                size_t limit);
std::string utf8(const fs::path &);
fs::path wide(const std::string &);
} // namespace local
