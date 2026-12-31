#pragma once
#include "read_tools.hpp"
#include <atomic>
#include <chrono>

namespace helix::connectors {
bool available();
std::string profiles(const std::string &tool);
PermissionResult preview(const std::filesystem::path&, const ParsedToolCall&);
ToolOutput run(const std::filesystem::path&, const ParsedToolCall&, const PermissionResult&,
               const std::atomic<bool>&, std::chrono::steady_clock::time_point);
}
