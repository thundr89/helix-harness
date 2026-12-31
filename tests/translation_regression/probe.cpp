#include "translation_state.hpp"
#include <windows.h>
#include <psapi.h>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace std::chrono_literals;
namespace fs = std::filesystem;

static void require(bool ok, const char *why) {
    if (!ok) throw std::runtime_error(why);
}

static void lifecycle(const fs::path &scratch) {
    const auto models = local::translationDir();
    const std::string hu = "A tesztek sikeresen lefutottak.";
    const std::string en = "All tests passed.";
    const auto english = local::translateNative(hu, false);
    const auto hungarian = local::translateNative(en, true);
    require(english != hu && hungarian != en, "No translation");

    std::string batch;
    for (int i = 0; i < 80; ++i) batch += hu + "\n";
    TranslationState state;
    require(!state.previewsAvailable(false), "Disabled previews offered");
    std::promise<void> started;
    auto ready = started.get_future();
    std::promise<std::string> late;
    state.translationTask = late.get_future();
    state.draftTask = std::async(std::launch::async, [&] {
        started.set_value();
        return local::translateNative(batch, false, &state.translateCancel);
    });
    ready.wait();
    const auto status = state.draftTask.wait_for(250ms);
    state.stopTranslations();
    require(status == std::future_status::timeout, "Batch ended before cancellation");
    require(!state.previewsAvailable(true), "Re-enabled while old job was pending");
    late.set_exception(std::make_exception_ptr(std::runtime_error("stale error")));
    if (state.draftTask.valid()) state.draftTask.wait();
    state.pollTranslationRelease();
    require(state.draftEnglish.empty() && state.translationPreview.empty() && state.draftError.empty(),
            "Cancellation leaked partial output or stale error");
    require(state.previewsAvailable(true), "Release never completed");

    // A cached model would still translate even with an empty model directory.
    require(_wputenv_s(L"HELIX_TRANSLATION_DIR", scratch.c_str()) == 0, "Cannot redirect models");
    for (bool toHu : {false, true}) {
        try {
            local::translateNative(toHu ? en : hu, toHu);
        } catch (const std::runtime_error &e) {
            if (std::string(e.what()).starts_with("Missing translation")) continue;
            throw;
        }
        throw std::runtime_error("Cached model survived release");
    }
    require(_wputenv_s(L"HELIX_TRANSLATION_DIR", models.c_str()) == 0, "Cannot restore models");
    require(local::translateNative(hu, false) == english, "HU reload mismatch");
    require(local::translateNative(en, true) == hungarian, "EN reload mismatch");
    state.stopTranslations();
    require(state.previewsAvailable(true), "Second toggle failed");
    state.chatEpoch = state.translationEpoch;
    state.translationTask = std::async(std::launch::async, [&] {
        return local::translateNative(en, true, &state.translateCancel);
    });
    state.finishTranslations();
    require(!state.translationTask.valid() && state.translationPreview.empty(), "Shutdown leaked a result");
}

// Only run in a private fixture directory populated by compare.py.
int main() try {
    for (const std::string pair : {"hu-en", "en-hu"}) {
        for (int i = 0; ; ++i) {
            const auto name = pair + "-" + std::to_string(i);
            std::ifstream input(name + ".in", std::ios::binary);
            if (!input) {
                require(i >= 2, "Missing test fixtures");
                break;
            }
            const std::string source(std::istreambuf_iterator<char>{input}, {});
            const auto start = std::chrono::steady_clock::now();
            const auto result = local::translateNative(source, pair == "en-hu");
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start);
            if (i < 2) std::cout << pair << (i ? " warm " : " cold ") << ms.count() << " ms\n";
            std::ofstream out(name + ".out", std::ios::binary);
            out << result;
            out.close();
            require(out.good(), "Cannot write fixture result");
        }
    }
    lifecycle(fs::current_path());
    PROCESS_MEMORY_COUNTERS counters{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)))
        std::cout << "Native peak working set " << counters.PeakWorkingSetSize / 1048576 << " MiB\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
