#pragma once
#include <array>
#include <format>
#include <string>
#include <string_view>

namespace helix::i18n {
enum class Language { English, Hungarian, German };
constexpr Language parse(std::string_view code) {
    if (code == "de") return Language::German;
    return code == "hu" ? Language::Hungarian : Language::English;
}
constexpr const char *code(Language language) {
    if (language == Language::German) return "de";
    return language == Language::Hungarian ? "hu" : "en";
}

// English defines the key set. Translation order is independent.
enum class Key {
#define HELIX_TEXT(id, text) id,
#include "en.inc"
#undef HELIX_TEXT
    Count
};
namespace detail {
using Catalog = std::array<const char *, static_cast<size_t>(Key::Count)>;

// Only numbered fields {0} ... {9} are accepted. Preserve multiplicity while
// allowing translators to reorder arguments. ImGui printf fields are checked separately.
constexpr auto fields(std::string_view text) {
    std::array<unsigned, 10> counts{};
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '}') throw "Unmatched } in UI catalog";
        if (text[i] != '{') continue;
        if (i + 2 >= text.size() || text[i+1] < '0' || text[i+1] > '9' || text[i+2] != '}')
            throw "Expected a numbered UI placeholder";
        ++counts[text[i+1] - '0'];
        i += 2;
    }
    return counts;
}
consteval void add(Catalog &out, Key key, const char *text) {
    auto &entry = out[static_cast<size_t>(key)];
    if (entry || !*text) throw "Duplicate or empty UI translation";
    entry = text;
}
inline constexpr Catalog en = [] {
    Catalog entries{};
#define HELIX_TEXT(id, text) entries[static_cast<size_t>(Key::id)] = text;
#include "en.inc"
#undef HELIX_TEXT
    return entries;
}();
consteval Catalog hungarian() {
    Catalog entries{};
#define HELIX_TEXT(id, text) add(entries, Key::id, text);
#include "hu.inc"
#undef HELIX_TEXT
    return entries;
}
inline constexpr Catalog hu = hungarian();
inline constexpr Catalog de = []() consteval {
    Catalog entries{};
#define HELIX_TEXT(id, text) add(entries, Key::id, text);
#include "de.inc"
#undef HELIX_TEXT
    return entries;
}();

// ImGui and slider labels also use printf-style fields. Require identical
// conversion specifications, including their order, size and precision.
constexpr std::string_view nextSpec(std::string_view &s) {
    while (true) {
        auto at = s.find('%');
        if (at == s.npos) return {};
        s.remove_prefix(at + 1);
        if (s.starts_with(' ')) continue; // plain percentage label
        auto end = s.find_first_not_of("0123456789.+-lz");
        if (end == s.npos) throw "Malformed printf field";
        auto spec = s.substr(0, end + 1);
        s.remove_prefix(end + 1);
        return spec;
    }
}
constexpr bool compatible(std::string_view a, std::string_view b) {
    if (fields(a) != fields(b)) return false;
    while (true) {
        auto first = nextSpec(a);
        if (first != nextSpec(b)) return false;
        if (first.empty()) return true;
    }
}
#define HELIX_TEXT(id, text) \
    static_assert(hu[static_cast<size_t>(Key::id)] && *text && \
        compatible(text, hu[static_cast<size_t>(Key::id)]), "Missing or incompatible Hungarian key " #id);
#include "en.inc"
#undef HELIX_TEXT
#define HELIX_TEXT(id, text) static_assert(de[static_cast<size_t>(Key::id)] && compatible(text, de[static_cast<size_t>(Key::id)]), "Invalid German key " #id);
#include "en.inc"
#undef HELIX_TEXT
} // namespace detail

#ifdef HELIX_LANGUAGE_MODULES
const char *lookup(Language language, Key key);
#else
constexpr const char *lookup(Language language, Key key) {
    const auto i = static_cast<size_t>(key);
    if (i >= detail::en.size()) return "";
    if (language == Language::German) return detail::de[i];
    return language == Language::Hungarian && detail::hu[i] ? detail::hu[i] : detail::en[i];
}
#endif
template<class... Args>
std::string format(Language language, Key key, const Args &...args) {
    return std::vformat(lookup(language, key), std::make_format_args(args...));
}

// Only the UI thread selects a display language. Workers keep returning
// canonical messages, protocol data and command strings.
inline thread_local Language displayLanguage = Language::English;
inline const char *label(Key key) { return lookup(displayLanguage, key); }

// For existing provider and tool diagnostics only. Never pass arbitrary chat,
// code, filenames or model output to this lookup.
inline const char *message(const char *source, Language language = displayLanguage) {
    if (language != Language::English) {
        for (size_t i = 0; i < detail::en.size(); ++i)
            if (std::string_view(source) == lookup(Language::English, Key(i))) return lookup(language, Key(i));
    }
    return source;
}
inline std::string diagnostic(const std::string &source, Language language = displayLanguage) {
    if (language == Language::English) return source;
    for (Key key : {Key::MissingReadFile, Key::NoBinary, Key::NoDirectory,
                    Key::MissingModel, Key::MissingFile, Key::BadModel, Key::BadTokenizer,
                    Key::UiCouldNotRead, Key::UiCouldNotOpen, Key::UiUnknownBuildTarget}) {
        std::string_view prefix = lookup(Language::English, key);
        if (source.starts_with(prefix)) return lookup(language, key) + source.substr(prefix.size());
    }
    for (Key key : {Key::UiIsOverThe256MiB, Key::UiIsOverThe32MiB, Key::UiIsBinaryNotText,
                    Key::UiIsNotValidUTF8, Key::UiHasTooManyLinesTo}) {
        std::string_view suffix = lookup(Language::English, key);
        if (source.ends_with(suffix)) return source.substr(0, source.size() - suffix.size()) + lookup(language, key);
    }
    return message(source.c_str(), language);
}

// Translate the known heading only. Keep URLs, arguments and commands byte-exact.
inline std::string approval(Language language, const std::string &source) {
    for (Key key : {Key::ShellRisk, Key::DownloadRisk}) {
        std::string_view heading = lookup(Language::English, key);
        if (source.starts_with(heading) &&
            (source.size() == heading.size() || source[heading.size()] == '\n'))
            return lookup(language, key) + source.substr(heading.size());
    }
    return source;
}
inline std::string toolError(Language language, const std::string &source) {
    if (language == Language::English) return source;
    for (auto [prefix, key] : {std::pair<std::string_view, Key>{"permission_denied: ", Key::Denied},
                               {"approval_rejected: ", Key::Rejected}}) {
        if (source.starts_with(prefix)) {
            auto reason = source.substr(prefix.size());
            return std::string(lookup(language, key)) + ": " +
                (key == Key::Rejected ? approval(language, reason) : diagnostic(reason, language));
        }
    }
    const auto rendered = diagnostic(source, language);
    if (rendered != source) return rendered;
    return std::string(lookup(language, Key::ToolFailure)) + ": " + source;
}
} // namespace helix::i18n
