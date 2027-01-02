#pragma once
#include <atomic>
#include <chrono>
#include <string>
#include <vector>

namespace helix {
// On failure hits are unchanged. Only the first 20 hits can be reordered.
std::string rank_search_hits(const std::string& question, std::vector<std::string>& hits,
                             const std::atomic<bool>& cancel,
                             std::chrono::steady_clock::time_point deadline);
}
