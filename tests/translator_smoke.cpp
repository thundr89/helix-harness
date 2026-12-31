// LANG-04: native translator smoke test, mirrors dev/translation/smoke.py.
// usage: helix_translator_test.exe [hu-en|en-hu]
// Prints one line per sample (same order as the Python harness) so the first
// three stdout lines can be diffed against `python -I -X utf8 dev/translation/smoke.py <pair>`.
#include "../ui/translator.hpp"
#include <windows.h>
#include <psapi.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <iostream>
#include <string>
#include <stdexcept>
#include <string_view>
#include <vector>

int main(int argc, char **argv) {
    using namespace std::chrono;
    const std::string pair = argc > 1 ? argv[1] : "hu-en";
    if (pair == "--expect-missing" || pair == "--expect-corrupt") {
        const std::string source = "A program nem találja a fájlt.";
        std::atomic_bool cancelled{true};
        if (local::translateNative(source, false, &cancelled) != source) return 1;
        try {
            local::translateNative(source, false);
        } catch (const std::runtime_error &e) {
            const std::string_view message(e.what());
            const bool missing = pair == "--expect-missing";
            return message.starts_with(missing ? "Missing translation" : "Corrupt translation model") ? 0 : 1;
        }
        return 1;
    }
    if (pair != "hu-en" && pair != "en-hu") {
        std::cerr << "usage: helix_translator_test.exe hu-en|en-hu\n";
        return 2;
    }
    const bool toHungarian = pair == "en-hu";
    const std::vector<std::string> samples = pair == "hu-en"
        ? std::vector<std::string>{"Kérlek, ellenőrizd a fájlt és magyarázd el a hibát.",
                                   "A tesztek sikeresen lefutottak.",
                                   "A program nem találja a fájlt."}
        : std::vector<std::string>{"Please check the file and explain the error.",
                                   "All tests passed.",
                                   "The program cannot find the file."};
    int failed = 0;
    const auto check = [&](bool ok, const std::string &name) {
        if (!ok) {
            ++failed;
            std::cerr << "FAIL " << name << "\n";
        }
    };
    const auto start = steady_clock::now();
    std::vector<double> times;
    double coldMs = 0;
    for (const auto &sentence : samples) {
        const auto t0 = steady_clock::now();
        const std::string result = local::translateNative(sentence, toHungarian, nullptr);
        const auto elapsed = duration<double, std::milli>(steady_clock::now() - t0);
        std::cout << result << "\n";
        std::cout.flush();
        check(!result.empty() && result != sentence, "sample: " + sentence);
        if (sentence == "All tests passed.")
            check(result.find("sikeresen") != std::string::npos, "sikeresen");
        if (times.empty())
            coldMs = duration<double, std::milli>(steady_clock::now() - start).count();
        times.push_back(elapsed.count());
    }
    const std::vector<std::string> literals = {
        "```cpp\nreturn 42;\n```", "`main.cpp`", "{\"id\":77}", "https://example.com",
        "## Header", "Version 3.14", std::string(8193, 'a')};
    for (const auto &literal : literals)
        check(local::translateNative(literal, toHungarian, nullptr) == literal, "literal");
    // A cancelled translation keeps the original text.
    {
        std::atomic_bool cancelled{true};
        check(local::translateNative(samples.back(), toHungarian, &cancelled) == samples.back(), "cancel");
    }
    PROCESS_MEMORY_COUNTERS pmc{};
    double peakMiB = 0;
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)))
        peakMiB = static_cast<double>(pmc.PeakWorkingSetSize) / (1024 * 1024);
    const auto stats = local::translatorStats();
    std::sort(times.begin(), times.end());
    const double medianMs = times.empty() ? 0 : times[times.size() / 2];
    std::cout << pair << " cold ms " << static_cast<long>(coldMs)
              << " median ms " << static_cast<long>(medianMs)
              << " peak MiB " << static_cast<long>(peakMiB)
              << " load ms " << static_cast<long>(stats.lastLoadMs)
              << " last run ms " << static_cast<long>(stats.lastRunMs) << "\n";
    // LANG-01: releasing sessions (switch off) and switching direction reloads cleanly.
    // Checks only, no extra stdout lines, so the diff contract above is preserved.
    local::releaseTranslators();
    const bool otherHu = pair != "en-hu";
    const std::string otherSample = otherHu ? "All tests passed." : "A tesztek sikeresen lefutottak.";
    const std::string otherResult = local::translateNative(otherSample, otherHu, nullptr);
    check(!otherResult.empty() && otherResult != otherSample, "direction switch after release");
    if (otherHu)
        check(otherResult.find("sikeresen") != std::string::npos, "sikeresen (reloaded)");
    return failed ? 1 : 0;
}
