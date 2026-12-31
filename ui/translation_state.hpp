#pragma once
#include "translator.hpp"
#include "i18n/catalog.hpp"
#include <chrono>
#include <cstdint>
#include <future>
#include <utility>

// Shared by the Agent and IDE previews. Only the cancellation flag crosses threads.
struct TranslationState {
    // Workers borrow this flag. Destroy both futures before the flag.
    std::atomic_bool translateCancel{false};
    std::future<std::string> draftTask;
    std::string draftOriginal, draftEnglish, draftError;
    std::future<std::string> translationTask;
    std::string translationSource, translationPreview;
    int translationIndex = -1;
    bool translationToHu = false;
    // LANG-01: persistent translation switch runtime state. translateCancel is the
    // stable-address flag handed to workers; translationEpoch is bumped when previews
    // are turned off mid-flight so late results are discarded; translateRelease defers
    // releaseTranslators() until in-flight workers finish (keeps the UI thread free).
    uint64_t translationEpoch = 0;
    uint64_t draftEpoch = 0, chatEpoch = 0; // epochs captured when each task started
    bool translateRelease = false;

    bool previewsAvailable(bool enabled) const {
#ifdef HELIX_NATIVE_TRANSLATOR
        return enabled && !translateRelease;
#else
        (void)enabled;
        return false;
#endif
    }

    // LANG-01: turning the switch off cancels in-flight previews, discards their late
    // results (epoch bump) and releases the native sessions/tokenizers/buffers. The
    // coding model is untouched. Release is deferred while a worker still runs; it
    // exits at its next decode step once cancelled, so pollTranslationRelease() frees
    // the sessions off the UI thread's critical path.
    void stopTranslations() {
        translateCancel.store(true);
        ++translationEpoch;
        translationIndex = -1;
        translationSource.clear();
        translationPreview.clear();
        draftEnglish.clear();
        draftError.clear();
        draftOriginal.clear();
#ifdef HELIX_NATIVE_TRANSLATOR
        translateRelease = true;
        pollTranslationRelease();
#endif
    }
    void pollTranslationRelease() {
        // Drain completed work even when its conversation or composer is hidden.
        if (draftTask.valid() && draftTask.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try {
                auto result = draftTask.get(); // get() invalidates the future either way
                if (translationEpoch == draftEpoch) // discard a late result from a cancelled preview
                    draftEnglish = std::move(result);
            } catch (const std::exception &e) { if (translationEpoch == draftEpoch) draftError = e.what(); }
        }
        if (translationTask.valid() &&
            translationTask.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try {
                auto result = translationTask.get();
                if (translationEpoch == chatEpoch) // discard a late result from a cancelled preview
                    translationPreview = std::move(result);
            } catch (const std::exception &e) { if (translationEpoch == chatEpoch) translationPreview = helix::i18n::diagnostic(e.what()); }
        }
#ifdef HELIX_NATIVE_TRANSLATOR
        if (translateRelease && !draftTask.valid() && !translationTask.valid()) {
            local::releaseTranslators();
            translateRelease = false;
            translateCancel.store(false);
        }
#endif
    }

    void finishTranslations() {
        stopTranslations();
        if (draftTask.valid()) draftTask.wait();
        if (translationTask.valid()) translationTask.wait();
        pollTranslationRelease();
    }
};
