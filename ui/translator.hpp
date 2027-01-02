#pragma once
// LANG-04: in-process offline bidirectional translator (OPUS-MT INT8 via ONNX Runtime + SentencePiece).
// No Python and no helper process. Models are read from <translation dir>/<hu-en|en-hu>/.
#include <atomic>
#include <filesystem>
#include <string>

#include <string_view>
namespace local {
enum class TranslationPack { Hungarian, German, French };
constexpr const char *translationCode(TranslationPack pack) {
    return pack == TranslationPack::French ? "fr" : pack == TranslationPack::German ? "de" : "hu";
}
constexpr TranslationPack translationPack(std::string_view code) {
    return code == "fr" ? TranslationPack::French : code == "de" ? TranslationPack::German : TranslationPack::Hungarian;
}
bool translationInstalled(TranslationPack pack);
void downloadTranslation(TranslationPack pack, const std::atomic_bool &cancel);

struct TranslatorStats {
    double lastLoadMs = 0, lastRunMs = 0; // most recent session load and translate call
};
// Translates a short plain-text message (<= 8192 bytes). Technical lines, code fences, JSON and
// text whose digit groups would change are returned verbatim. Throws std::runtime_error when the
// models are missing or broken. When `cancel` becomes true the original text is returned.
std::string translateNative(const std::string &text, bool toLocal, const std::atomic_bool *cancel = nullptr,
                            TranslationPack pack = TranslationPack::Hungarian);
// Directory that contains both model directions (HELIX_TRANSLATION_DIR, HELIX/models/translation, then <dir>/translation
// walking up from the executable). Empty when none exists.
std::filesystem::path translationDir(TranslationPack pack = TranslationPack::Hungarian);
// Drops cached sessions, tokenizers and vocabularies (used by the translation preference).
void releaseTranslators();
TranslatorStats translatorStats();
} // namespace local
