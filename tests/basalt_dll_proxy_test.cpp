#include "helix/basalt_local_backend.hpp"

#include <iostream>

int main() {
    int failed = 0;
    auto check = [&](bool cond, const char* name) {
        if (!cond) {
            std::cerr << "FAIL: " << name << "\n";
            ++failed;
        }
    };

    helix::BasaltLocalBackend backend;
    check(!backend.is_loaded(), "unloaded by default");
    check(backend.get_context_capacity() == 0, "capacity is 0 before load");
    check(!backend.last_metrics().has_value(), "no metrics before load");
    check(!backend.get_telemetry().has_value(), "no telemetry before load");

    // Attempt to load a nonexistent model: must fail cleanly (either DLL missing or model missing) without crashing.
    helix::ModelConfig cfg;
    cfg.model_path = "nonexistent-model-file.basalt";
    const auto st = backend.load_model(cfg);
    check(!st.ok && !st.error.empty(), "load_model returns clear error when DLL or model is absent");
    check(!backend.is_loaded(), "still unloaded after failed load");

    // Safe no-ops on unloaded backend
    backend.reset_session();
    backend.cancel(1);
    backend.unload_model();

    if (failed == 0) {
        std::cout << "BASALT-PROXY PASS (" << st.error << ")\n";
        return 0;
    }
    std::cerr << "BASALT-PROXY FAILED (" << failed << ")\n";
    return 1;
}
