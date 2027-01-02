#include <windows.h>
#include "translator.hpp"
#include "../include/helix/local_data.hpp"
#include <opus_mt/model.hpp>
#include <chrono>
#include <mutex>
#include <stdexcept>

namespace local {
namespace fs = std::filesystem;
using namespace std;

namespace {
using opus_mt::Model;
wstring widen(const string &s) {
    if (s.empty()) return {};
    wstring w(size_t(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0)), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), int(w.size()));
    return w;
}
bool isWord(wchar_t c) {
    WORD t = 0;
    return c == L'_' || (GetStringTypeW(CT_CTYPE1, &c, 1, &t) && (t & (C1_ALPHA | C1_DIGIT)));
}
string stripWs(const string &s) {
    size_t a = s.find_first_not_of(" \t\r\n\v\f"), b = s.find_last_not_of(" \t\r\n\v\f");
    return a == string::npos ? string() : s.substr(a, b - a + 1);
}

string preview(Model &model, const string &text, const atomic_bool *cancel) {
    if (text.size() > 8192 || text.find_first_of("{}") != string::npos) return text;
    const auto started = chrono::steady_clock::now();
    string result, fence;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        string line = text.substr(pos, nl == string::npos ? string::npos : nl - pos + 1);
        pos = nl == string::npos ? text.size() : nl + 1;
        const string clean = stripWs(line);
        if (!fence.empty()) {
            if (clean.starts_with(fence) && clean.find_first_not_of(fence[0]) == string::npos) fence.clear();
        } else if (clean.starts_with("```") || clean.starts_with("~~~")) {
            fence = clean.substr(0, 3);
        } else if (!clean.empty() && !line.starts_with("    ") && !line.starts_with("\t") &&
                   chrono::steady_clock::now() - started < chrono::seconds(8)) {
            const wstring w = widen(clean);
            bool ok = !w.empty();
            for (wchar_t c : w)
                if (!(isWord(c) || c == L' ' || c == L'.' || c == L',' || c == L'?' || c == L'!' || c == L'\'' ||
                      c == 0x2013 || c == 0x2014 || c == L'-')) { ok = false; break; }
            if (ok) {
                if (w.find(L'_') != wstring::npos || w[0] == L'-') ok = false;
                for (size_t i = 0; ok && i < w.size(); ++i) {
                    if (i + 2 < w.size() && isWord(w[i]) && w[i + 1] == L'.' && isWord(w[i + 2])) ok = false;
                    if (i + 1 < w.size() && w[i] >= L'a' && w[i] <= L'z' && w[i + 1] >= L'A' && w[i + 1] <= L'Z') ok = false;
                }
            }
            if (ok) {
                const string tr = model.sentence(clean, cancel);
                if (cancel && cancel->load()) return text;
                auto at = line.find(clean);
                if (at != string::npos) line.replace(at, clean.size(), tr);
            }
        }
        result += line;
    }
    return result;
}

mutex gate;
unique_ptr<Model> models[2];
TranslatorStats stats;
} // namespace

fs::path translationDir(TranslationPack pack) {
    const string lang = translationCode(pack);
    error_code ec;
    wchar_t envBuf[32768]{};
    size_t envLen = 0;
    if (_wgetenv_s(&envLen, envBuf, 32768, L"HELIX_TRANSLATION_DIR") == 0 && envBuf[0] &&
        fs::is_directory(envBuf, ec))
        return fs::path(envBuf);
    const auto shared = helix::local_data_dir() / "models" / "translation";
    if (fs::is_directory(shared / (lang + "-en"), ec) && fs::is_directory(shared / ("en-" + lang), ec))
        return shared;
    wchar_t buf[32768]{};
    const DWORD n = GetModuleFileNameW(nullptr, buf, 32768);
    if (!n || n >= 32768) return {};
    // Walk up from the executable (build/ui/Release -> build) looking for translation/.
    fs::path dir = fs::path(buf).parent_path();
    for (int up = 0; up < 4 && !dir.empty(); ++up) {
        if (fs::is_directory(dir / L"translation" / (lang + "-en"), ec) &&
            fs::is_directory(dir / L"translation" / ("en-" + lang), ec))
            return dir / L"translation";
        dir = dir.parent_path();
    }
    return {};
}

string translateNative(const string &text, bool toLocal, const atomic_bool *cancel, TranslationPack pack) {
    lock_guard lock(gate);
    if (cancel && cancel->load()) return text;
    static auto cachedPack = TranslationPack::Hungarian;
    if (pack != cachedPack) {
        for (auto &model : models) model.reset();
        cachedPack = pack;
    }
    auto &slot = models[toLocal ? 1 : 0];
    const auto t0 = chrono::steady_clock::now();
    if (!slot) {
        const auto root = translationDir(pack);
        if (root.empty()) throw runtime_error("Local translation models not found. See dev/translation/README.md.");
        const string lang = translationCode(pack);
        slot = make_unique<Model>(root / (toLocal ? "en-" + lang : lang + "-en"),
                                  toLocal && pack == TranslationPack::Hungarian);
        stats.lastLoadMs = chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count();
    }
    const auto t1 = chrono::steady_clock::now();
    string result = preview(*slot, text, cancel);
    stats.lastRunMs = chrono::duration<double, milli>(chrono::steady_clock::now() - t1).count();
    return result;
}
void releaseTranslators() {
    lock_guard lock(gate);
    models[0].reset();
    models[1].reset();
}
TranslatorStats translatorStats() {
    lock_guard lock(gate);
    return stats;
}
} // namespace local
