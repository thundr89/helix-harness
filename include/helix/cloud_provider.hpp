#pragma once
#include "llm_backend.hpp"
#include <memory>

namespace helix {
std::unique_ptr<ILlmBackend> compatible_backend(std::string endpoint, bool azure = false, bool review = false);
}
