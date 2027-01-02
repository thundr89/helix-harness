// LANG-01: translation-switch persistence. Simulates restarts by round-tripping
// Preferences through its settings.txt stream format (write -> read).
#include "../ui/preferences.hpp"
#include <iostream>
#include <sstream>

int main() {
    int failed = 0, checks = 0;
    const auto check = [&](bool ok, const char *name) {
        ++checks;
        if (!ok) {
            ++failed;
            std::cerr << "FAIL " << name << "\n";
        }
    };
    // Default: previews on.
    Preferences base;
    check(base.translatePreviews, "default on");

    // Restart with the switch off: it survives, other fields are untouched.
    using helix::i18n::Language;
    using helix::i18n::Key;
    base.uiLanguage = Language::Hungarian;
    base.activeTranslation = local::TranslationPack::French;
    check(!base.cpuRanker, "CPU ranker defaults off");
    check(base.buildTriage && base.changeReview && base.gitTriage, "build triage, change review and git triage default on");
    base.cpuRanker = true;
    base.buildTriage = false;
    base.changeReview = false;
    base.gitTriage = false;
    base.translatePreviews = false;
    base.fontSize = 20;
    base.profile = "General";
    base.mcp = {"a b.basalt","D:\\workspace","helix_agent_cli.exe","python.exe",3};
    base.models.at("compatible").values["endpoint"] = "https://example.test/v1/chat/completions";
    std::ostringstream out;
    base.write(out);
    Preferences restarted;
    std::istringstream in(out.str());
    restarted.read(in);
    check(restarted.cpuRanker, "CPU ranker persists");
    check(!restarted.buildTriage && !restarted.changeReview && !restarted.gitTriage, "subagent switches persist off");
    check(restarted.mcp == base.mcp, "MCP configuration round trip");
    check(restarted.models.at("compatible") == base.models.at("compatible"), "compatible endpoint round trip");
    check(!restarted.translatePreviews, "off survives restart");
    check(restarted.fontSize == 20 && restarted.profile == "General", "other fields survive");

    check(restarted.uiLanguage == Language::Hungarian &&
          std::string_view(restarted.tr(Key::Settings)) == "Beállítások", "Hungarian persists");
    check(helix::i18n::format(restarted.uiLanguage, Key::WorkingIn, "C:/árvíz/{0}") ==
          "Munkaterület – C:/árvíz/{0}", "path preserved verbatim");
    check(helix::i18n::format(restarted.uiLanguage, Key::Range, 10, 15, 20) ==
          "10–15. sor, összesen 20", "format numbered fields");
    std::string unknown = out.str();
    unknown.replace(unknown.find(" hu fr\n"), 3, " zz");
    std::istringstream unsupported(unknown);
    Preferences fallback = restarted;
    fallback.read(unsupported);
    check(fallback.uiLanguage == Language::English && !fallback.translatePreviews &&
          std::string_view(fallback.tr(Key::Settings)) == "Settings", "locale fallback");
    // Repeated toggling: back on round-trips independently of the other fields.
    restarted.translatePreviews = true;
    std::ostringstream out2;
    restarted.write(out2);
    Preferences again;
    std::istringstream in2(out2.str());
    again.read(in2);
    check(again.activeTranslation == local::TranslationPack::French, "Independent translator choice");
    check(helix::i18n::parse("de") == Language::German, "German locale");
    check(again.translatePreviews, "on survives restart");

    check(again.uiLanguage == Language::Hungarian, "preview switch independent of language");
    // A settings.txt written before the switch existed keeps the default (on).
    Preferences legacy;
    std::istringstream legacyIn("ui-v1 1 1 1 1 0 1 18 4 8 180 2048 4096 0.20 HELIX-Engine basalt 0 0\n");
    legacy.read(legacyIn);
    check(legacy.translatePreviews, "legacy file defaults on");
    check(legacy.buildTriage && legacy.changeReview && legacy.gitTriage && !legacy.cpuRanker, "legacy subagent defaults");

    check(legacy.uiLanguage == Language::English, "legacy UI language defaults to English");
    // A corrupt first line leaves the current values untouched.
    Preferences garbage;
    std::istringstream garbageIn("not a settings line\n");
    garbage.read(garbageIn);
    check(garbage.translatePreviews, "garbage keeps default");

    namespace lang = helix::i18n;
    constexpr auto hu = Language::Hungarian;
    static_assert(!lang::detail::compatible("%s: %d", "%d: %s"));
    static_assert(!lang::detail::compatible("{0} {1}", "{0} {0}"));
    static_assert(lang::detail::compatible("{0} {1}", "{1} {0}"));
    check(lang::format(hu, Key::ModelsOne, 1) == "1 modellfájl található" &&
          lang::format(hu, Key::ModelsMany, 0) == "0 modellfájl található" &&
          lang::format(hu, Key::ModelsMany, 3) == "3 modellfájl található", "Hungarian counts");
    check(lang::format(Language::English, Key::ModelsOne, 1) == "1 model file found" &&
          lang::format(Language::English, Key::ModelsMany, 2) == "2 model files found", "English plural");
    const std::string args = "\nC:\\Árvíztűrő tükörfúrógép\n\ncmd.exe /d /s /c echo %PATH% {0}";
    const std::string shell = lang::lookup(Language::English, Key::ShellRisk) + args;
    check(lang::approval(hu, shell) == lang::lookup(hu, Key::ShellRisk) + args,
          "approval keeps command, accents and path");
    const std::string url = "\nhttps://example.org/a?b=%20\nsub/test";
    check(lang::approval(hu, lang::lookup(Language::English, Key::DownloadRisk) + url) ==
          lang::lookup(hu, Key::DownloadRisk) + url, "download approval keeps URL and destination");
    check(lang::approval(hu, "Unknown reason" + args) == "Unknown reason" + args, "unknown approval untouched");
    check(lang::toolError(hu, "error: file not found: árvíz.cpp") == "A fájl nem található: árvíz.cpp",
          "localized tool error preserves filename");
    check(lang::toolError(hu, "approval_rejected: " + shell).ends_with(args), "rejection preserves command");
    check(lang::toolError(hu, "E123: diagnostic").ends_with("E123: diagnostic"), "keep unknown diagnostics");
    check(lang::diagnostic("missing.cpp is not valid UTF-8.", hu) == "missing.cpp nem érvényes UTF-8 szöveg.",
          "file diagnostic suffix");
    check(lang::lookup(hu, Key::About) == std::string_view("Névjegy"), "About label");
    std::cout << (failed ? "FAILURES: " : "PASS ") << (checks - failed) << '/' << checks << '\n';
    return failed ? 1 : 0;
}
