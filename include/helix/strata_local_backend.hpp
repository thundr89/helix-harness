#pragma once

#include <memory>
#include <helix/llm_backend.hpp>

// The in-process Strata backend.  Only present when the configure step found a
// Strata checkout and built helix_backend_strata.dll; HELIX_NATIVE_STRATA is
// set by helix_backend_basalt and flows to every target that links it.  The
// adapter lives inside that static library, so a plain declaration is all a
// consumer needs - no export decoration.
#ifdef HELIX_NATIVE_STRATA
namespace helix {
std::unique_ptr<ILlmBackend> make_strata_backend();
}
#endif
