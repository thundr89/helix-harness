#pragma once
#include "workspace_tools.hpp"
#include <helix/agent_core.hpp>
#include <helix/skills.hpp>
#include <helix/guardrails.hpp>
#include "preferences.hpp"
#include <helix/local_data.hpp>
#include "history.hpp"
#include <TextEditor.h>
#include "syntax_pack.hpp"
#include <condition_variable>
#include <chrono>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <cstring>
#include <thread>
#include <algorithm>
#include <sstream>
#include <commdlg.h>
#include <shlobj.h>
#include "workspace.hpp"
#include "image_store.hpp"
namespace fs = std::filesystem;
using namespace helix;
using UiKey = helix::i18n::Key;
inline const char *uiText(UiKey key) { return helix::i18n::label(key); }
using namespace std;
inline fs::path fromUtf(const string &s) {
    return fs::path(u8string(reinterpret_cast<const char8_t *>(s.data()), s.size()));
}
inline string utf(const fs::path &p) {
    auto u = p.u8string();
    return string((char *)u.data(), u.size());
}
inline string readFile(const fs::path &p) {
    ifstream in(p, ios::binary);
    return {istreambuf_iterator<char>(in), {}};
}
inline string shortName(const fs::path &p) { return utf(p.has_filename() ? p.filename() : p); }
// IDE-02 size tiers. Up to IDE_EDIT_MAX bytes open in the full TextEditor
// (its undo buffer is diff-based, so even 8 MiB stays memory-sane). Files
// above IDE_VIEW_MAX are rejected outright. A file with any line longer than
// IDE_LONG_LINE_MAX gets the paged read-only viewer regardless of total size,
// because TextEditor's per-frame cost is O(line length) per visible line.
// Highlighting is capped at IDE_HL_MAX because Colorize() scans the whole
// file on every edit.
inline constexpr uint64_t IDE_EDIT_MAX = 8ull * 1024 * 1024;
inline constexpr uint64_t IDE_VIEW_MAX = 256ull * 1024 * 1024;
inline constexpr int IDE_LONG_LINE_MAX = 16 * 1024;
inline constexpr uint64_t IDE_HL_MAX = 2ull * 1024 * 1024;
inline constexpr size_t IDE_MAX_LINES = 20000000;
// IDE-03: image tabs reuse the Artifact decoder's limits — 32 MiB files,
// the WIC format whitelist and a 16 M-pixel budget per open/reload. The
// texture cache itself is bounded and LRU-evicted inside imgstore.
inline constexpr uint64_t IDE_IMAGE_MAX = 32ull * 1024 * 1024;
inline constexpr size_t IDE_IMAGE_PIXELS = 16 * 1024 * 1024;
// The image formats the shared WIC decoder supports (same list as Artifact
// previews). Extension comparison is case-insensitive.
inline bool isImageFile(const fs::path &p) {
    auto ext = p.extension().wstring();
    CharLowerBuffW(ext.data(), DWORD(ext.size()));
    return ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".bmp" || ext == L".gif";
}
// Strict UTF-8 validation (rejects overlongs, surrogates, > U+10FFFF and
// stray continuation bytes), matching MultiByteToWideChar(CP_UTF8,
// MB_ERR_INVALID_CHARS) without building a wide buffer per chunk.
inline bool validUtf8(const char *data, size_t len) {
    size_t i = 0;
    while (i < len) {
        unsigned char b = (unsigned char)data[i];
        if (b < 0x80) {
            ++i;
            continue;
        }
        int need;
        unsigned char lo = 0x80, hi = 0xBF;
        if ((b & 0xE0) == 0xC0) need = 1;
        else if ((b & 0xF0) == 0xE0) need = 2;
        else if ((b & 0xF8) == 0xF0) need = 3;
        else return false;
        if (b == 0xC0 || b == 0xC1) return false; // overlong 2-byte form
        if (b == 0xE0) lo = 0xA0;                 // overlong 3-byte form
        if (b == 0xED) hi = 0x9F;                 // UTF-16 surrogates
        if (b == 0xF0) lo = 0x90;                 // overlong 4-byte form
        if (b == 0xF4) hi = 0x8F;                 // above U+10FFFF
        if (i + (size_t)need >= len) return false; // truncated at EOF
        for (int k = 1; k <= need; ++k) {
            unsigned char c = (unsigned char)data[i + k];
            if (c < 0x80 || c > 0xBF) return false;
            if (k == 1 && (c < lo || c > hi)) return false;
        }
        i += (size_t)need + 1;
    }
    return true;
}
inline fs::path pick(HWND window, const wchar_t *filter = nullptr) {
    wchar_t name[32768] = {};
    OPENFILENAMEW dialog{sizeof(OPENFILENAMEW)};
    dialog.hwndOwner = window;
    dialog.lpstrFile = name;
    dialog.nMaxFile = 32768;
    const wchar_t *filters =
        filter ? filter
              : L"Text files\0*.cpp;*.hpp;*.c;*.h;*.md;*.txt;*.json;*.py;*.glsl;*.gsc;*.menu;*.arena;*.shader;*.efx;*.map;*.str;*.csv;*.cfg;*.atr;*.sun;*.shock;*.camera\0Images\0*.png;*.jpg;*.jpeg;*.bmp;*.gif\0Archives\0*.7z;*.zip;*.rar;*.tar;*.gz;*.xz;*.bz2;*.zst;*.cab;*.iso;*.jar;*.apk;*.nupkg\0All files\0*.*\0";
    // Win32 filters are pairs of NUL-terminated display names and patterns.
    std::wstring localized;
    while (*filters) {
        const auto filterName = utf(filters);
        localized.append(fromUtf(i18n::message(filterName.c_str())).native());
        localized.push_back(L'\0');
        filters += wcslen(filters) + 1;
        localized.append(filters);
        localized.push_back(L'\0');
        filters += wcslen(filters) + 1;
    }
    dialog.lpstrFilter = localized.c_str();
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&dialog) ? fs::path(name) : fs::path{};
}
struct DiffTab {
    fs::path repository;
    local::Task task;
    uint64_t request;
    bool loading = true;
    string patch, error;
};

struct Document {
    fs::path path;
    string original;
    optional<DiffTab> diff;
    TextEditor editor;
    fs::path workspaceRoot;
    bool dirty = false, archived = false, markdownPreview = false;
    // IDE-02: paged read-only mode for very large files. lineStarts indexes
    // into original (BOM included); maxLine is the longest display line in
    // characters. The TextEditor is left empty; the paged viewer draws the
    // visible lines itself and never writes, so CRLF and BOM survive.
    bool paged = false;
    vector<int> lineStarts;
    int maxLine = 0;
    // IDE-03: image documents. The editor stays unused; img carries the
    // decoded texture (or the decode error) and zoom is the viewer zoom
    // (0 = fit to the viewport). Text edits and saving do not apply.
    bool image = false;
    imgstore::Image img;
    float zoom = 0;
    Document(fs::path p, string bytes, bool pagedMode = false, vector<int> starts = {}, int longest = 0)
        : path(p), original(bytes), paged(pagedMode), lineStarts(move(starts)), maxLine(longest) {
        if (bytes.starts_with("\xef\xbb\xbf"))
            bytes.erase(0, 3);
        editor.SetShowWhitespaces(false);
        editor.SetTabSize(4);
        applySyntax();
        if (pagedMode)
            editor.SetReadOnly(true);
        else
            editor.SetText(bytes);
    }
    int languageId = -1;
    void applySyntax() {
        editor.SetLanguageDefinition(syntax_pack::get(languageId < 0 ? syntax_pack::detect(path) : languageId));
    }
    void reloadIfClean() {
        if (diff || markdownPreview || archived || dirty || paged || image || !fs::exists(path))
            return;
        auto bytes = readFile(path);
        if (bytes == original)
            return;
        original = bytes;
        if (bytes.starts_with("\xef\xbb\xbf"))
            bytes.erase(0, 3);
        editor.SetText(bytes);
        dirty = false;
    }
    string contents() {
        string out;
        auto lines = editor.GetTextLines();
        string eol = original.find("\r\n") != string::npos ? "\r\n" : "\n";
        for (size_t i = 0; i < lines.size(); ++i) {
            if (i)
                out += eol;
            out += lines[i];
        }
        return out;
    }
    void saveAs(HWND win) {
        wchar_t name[32768]{};
        OPENFILENAMEW dialog{sizeof(dialog)};
        dialog.hwndOwner = win;
        dialog.lpstrFile = name;
        dialog.nMaxFile = 32768;
        dialog.lpstrInitialDir = workspaceRoot.c_str();
        dialog.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_NOREADONLYRETURN;
        if (!GetSaveFileNameW(&dialog)) return;
        if (!guardrails::within(workspaceRoot,name) || !guardrails::writable(workspaceRoot, name) || fs::exists(name)) {
            MessageBoxW(win, fromUtf(uiText(UiKey::IdeNewPath)).c_str(), L"Helix", MB_ICONWARNING);
            return;
        }
        auto bytes = (original.starts_with("\xef\xbb\xbf") ? "\xef\xbb\xbf" : "") + contents();
        if (!writeNewFile(name,bytes))
            MessageBoxW(win, fromUtf(uiText(UiKey::UiCouldNotSaveThisFile)).c_str(), L"Helix", MB_ICONERROR);
    }
    bool writeNewFile(const wchar_t *name, const string &bytes) {
        if (!guardrails::within(workspaceRoot,name) || !guardrails::writable(workspaceRoot,name)) return false;
        HANDLE f = CreateFileW(name, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        DWORD written = 0;
        bool ok = f != INVALID_HANDLE_VALUE && WriteFile(f, bytes.data(), DWORD(bytes.size()), &written, nullptr)
                  && written == bytes.size() && FlushFileBuffers(f);
        if (f != INVALID_HANDLE_VALUE) {
            CloseHandle(f);
            if (!ok) DeleteFileW(name);
        }
        if (!ok) return false;
        path = name;
        applySyntax();
        original = bytes;
        dirty = false;
        return true;
    }
    bool save(HWND win) {
        if (!dirty)
            return true;
        if (archived) return false;
        if (!guardrails::writable(workspaceRoot, path)) {
            MessageBoxW(win, fromUtf(uiText(UiKey::UiThisFileIsReadOnly)).c_str(), fromUtf(uiText(UiKey::Guardrails)).c_str(), MB_ICONWARNING);
            return false;
        }
        if (!fs::exists(path) || readFile(path) != original) {
            MessageBoxW(win, fromUtf(uiText(UiKey::UiTheFileChangedOnDisk)).c_str(), L"Helix",
                        MB_ICONWARNING);
            return false;
        }
        string bytes = (original.starts_with("\xef\xbb\xbf") ? "\xef\xbb\xbf" : "") + contents();
        auto tmp = path;
        tmp += L".helix-" + to_wstring(GetCurrentProcessId()) + L".tmp";
        HANDLE f =
            CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        DWORD written = 0;
        bool ok = false;
        if (f != INVALID_HANDLE_VALUE) {
            ok =
                WriteFile(f, bytes.data(), DWORD(bytes.size()), &written, nullptr) && written == bytes.size();
            CloseHandle(f);
            if (ok)
                ok = ReplaceFileW(path.c_str(), tmp.c_str(), nullptr, 0, nullptr, nullptr) != 0;
            if (!ok)
                DeleteFileW(tmp.c_str());
        }
        if (!ok) {
            MessageBoxW(win, fromUtf(uiText(UiKey::UiCouldNotSaveThisFile)).c_str(), L"Helix", MB_ICONERROR);
            return false;
        }
        original = bytes;
        dirty = false;
        return true;
    }
    bool confirm(HWND win) {
        if (!dirty)
            return true;
        int answer = MessageBoxW(win, fromUtf(i18n::format(i18n::displayLanguage, UiKey::SaveFileQuestion, utf(path.filename()))).c_str(),
                                 L"Helix", MB_YESNOCANCEL | MB_ICONQUESTION);
        return answer == IDNO || (answer == IDYES && save(win));
    }
};
// IDE-02: open() spawns a worker that reads, validates and indexes the file
// off the UI thread; pollLoads() collects the result. The cancel flag is
// shared_ptr-owned so retiring a load can never dangle the worker's
// reference to it.
struct LoadOutcome {
    bool cancelled = false; // user hit Cancel; show nothing
    string error;           // rejection reason; shown when non-empty
    unique_ptr<Document> doc;
};
struct PendingLoad {
    fs::path path;
    shared_ptr<atomic_bool> cancel;
    future<LoadOutcome> done;
};
// Reads a file in 1 MiB chunks, rejecting binaries early, validating UTF-8
// and building a line-start index for the paged viewer. Cancel is checked
// between chunks and throughout the index scan.
inline LoadOutcome loadFile(fs::path path, atomic_bool &cancel) {
    LoadOutcome out;
    error_code ec;
    auto size = fs::file_size(path, ec);
    if (ec) {
        out.error = "Could not read " + shortName(path) + ": " + ec.message();
        return out;
    }
    if (size == 0) {
        out.doc = make_unique<Document>(path, string{});
        return out;
    }
    if (size > IDE_VIEW_MAX) {
        out.error = shortName(path) + " is over the 256 MiB open limit.";
        return out;
    }
    string bytes;
    bytes.resize(size_t(size));
    {
        ifstream in(path, ios::binary);
        if (!in) {
            out.error = "Could not open " + shortName(path) + ".";
            return out;
        }
        size_t done = 0;
        constexpr size_t chunk = 1ull << 20;
        while (done < size_t(size)) {
            if (cancel.load()) {
                out.cancelled = true;
                return out;
            }
            auto take = min(chunk, size_t(size) - done);
            in.read(bytes.data() + done, streamsize(take));
            if (!in) {
                out.error = "Could not read " + shortName(path) + ".";
                return out;
            }
            if (memchr(bytes.data() + done, '\0', take)) {
                out.error = shortName(path) + " is binary, not text.";
                return out;
            }
            done += take;
        }
    }
    if (!validUtf8(bytes.data(), bytes.size())) {
        out.error = shortName(path) + " is not valid UTF-8.";
        return out;
    }
    // Line-start index (offsets into bytes, BOM included) plus the longest
    // display line; display length excludes a trailing CR of a CRLF pair.
    vector<int> starts;
    int maxLine = 0;
    size_t lineStart = 0;
    for (size_t i = 0; i < bytes.size(); ++i) {
        if (bytes[i] != '\n')
            continue;
        auto len = i - lineStart;
        if (len && bytes[i - 1] == '\r')
            --len;
        maxLine = max(maxLine, int(len));
        if (starts.size() >= IDE_MAX_LINES) {
            out.error = shortName(path) + " has too many lines to page.";
            return out;
        }
        starts.push_back(int(i + 1));
        lineStart = i + 1;
        if ((starts.size() & 0x3FFFF) == 0 && cancel.load()) {
            out.cancelled = true;
            return out;
        }
    }
    {
        auto len = bytes.size() - lineStart;
        if (len && bytes.back() == '\r')
            --len;
        maxLine = max(maxLine, int(len));
    }
    bool paged = size > IDE_EDIT_MAX || maxLine > IDE_LONG_LINE_MAX;
    out.doc = make_unique<Document>(path, move(bytes), paged, move(starts), maxLine);
    return out;
}
// UI-only turn details never become part of the next model prompt.
struct TurnDetails {
    string reasoning;
    vector<pair<string,string>> tools;
    bool requested = false;
    ULONGLONG start=0, elapsed=0;
    void append(const string &part) {
        if (reasoning.size()+part.size()<=65536) reasoning+=part;
    }
    void event(const string &label,const string &value) {
        if (tools.size()>=48) return;
        auto limited=value.substr(0,16384);
        if (limited.size()<value.size()) {
            while(!limited.empty() && (static_cast<unsigned char>(value[limited.size()])&192)==128) limited.pop_back();
            limited+="\n[...]";
        }
        auto folded=limited;
        for(auto &c:folded)c=char(tolower(static_cast<unsigned char>(c)));
        for(auto key:{"authorization","bearer ","api_key","apikey","api-key","access_token","password","secret","private key","sk-","ghp_","cookie:"})
            if(folded.find(key)!=string::npos){ limited="[redacted]"; break; }
        tools.emplace_back(label,move(limited));
    }
};
struct Chat : helix::history::Conversation {
    map<size_t,TurnDetails> details;
    string draft, attachment, filename;
    optional<string> draftBeforeEnglish;
    string draftTranslationNotice;
    uint64_t draftTranslationRequest = 0;
    vector<ImageInput> pendingImages;
};
struct Runtime {
    unique_ptr<ILlmBackend> engine;
    unique_ptr<AgentCore> agent;
    atomic_bool stop = false, done = false, loaded = false, filesChanged = false;
    atomic_bool vision = false;
    static constexpr const char *noVision = "This model is text-only. Choose a vision-capable model or remove the image.";
    mutex gate;
    string pending, error;
    TurnDetails detail;
    thread worker;
    bool busy = false;
    RequestId id = 0;
    RequestMetrics metrics{};
    Preferences request;
    helix::history::Recorder recording;
    string outcome;
    void recordInput(const vector<Message> &messages, const vector<ToolSchema> &tools, const SamplingParams &params) {
        recording.capture(messages,tools,params,request.provider().configuration(request.model()),request.provider().id);
    }
    fs::path workspace;
    string activeProfile = "HELIX-Engine";

    // Live backend monitor telemetry & history
    struct RequestRecord {
        string timeStr;
        string mode;
        int64_t promptTok = 0;
        int64_t cachedTok = 0;
        int64_t genTok = 0;
        double tps = 0.0;
        double ttftMs = 0.0;
        double totalMs = 0.0;
    };
    mutex monitorMu;
    EngineTelemetry telemetry{};
    deque<float> decodeHist;
    deque<float> prefillHist;
    deque<RequestRecord> recentRequests;
    deque<string> logLines;
    chrono::steady_clock::time_point lastTelemPoll{};

    static string nowClock() {
        time_t t = time(nullptr);
        tm lt{};
        localtime_s(&lt, &t);
        char buf[16];
        snprintf(buf, sizeof(buf), "%02d:%02d:%02d", lt.tm_hour, lt.tm_min, lt.tm_sec);
        return buf;
    }

    void pushLog(const string &msg) {
        lock_guard lk(monitorMu);
        const string line = "[" + nowClock() + "] " + msg;
        logLines.push_back(line);
        while (logLines.size() > 128)
            logLines.pop_front();
        try {
            static const fs::path logDir = [] {
                fs::path d = helix::local_data_dir() / "logs";
                error_code ec;
                fs::create_directories(d, ec);
                return d;
            }();
            static ofstream logFile(logDir / "session.log", ios::app);
            if (logFile.is_open()) {
                logFile << line << '\n';
                logFile.flush();
            }
        } catch (...) {
        }
    }

    void recordRequest(const string &mode, const RequestMetrics &m) {
        if (m.prompt_tokens <= 0 && m.generated_tokens <= 0)
            return;
        RequestRecord rec;
        rec.timeStr = nowClock();
        rec.mode = mode;
        rec.promptTok = m.prompt_tokens;
        rec.cachedTok = m.reused_prompt_tokens;
        rec.genTok = m.generated_tokens;
        rec.tps = m.tokens_per_sec.value_or(0.0);
        rec.ttftMs = m.ttft_first_visible_ms.value_or(m.ttft_first_generated_ms.value_or(0.0));
        rec.totalMs = m.total_ms.value_or(0.0);
        if (m.prefill_tokens_per_sec) {
            pushLog("Strata " + mode + " | prompt " + to_string(rec.promptTok) +
                    " | cached " + to_string(rec.cachedTok) + " | output " + to_string(rec.genTok) +
                    " | prefill " + to_string(int(*m.prefill_tokens_per_sec)) +
                    " tok/s | decode " + to_string(rec.tps) + " tok/s");
        }
        lock_guard lk(monitorMu);
        if (m.prefill_tokens_per_sec.value_or(0) > 0) {
            prefillHist.push_back(float(*m.prefill_tokens_per_sec));
            if (prefillHist.size() > 60) prefillHist.pop_front();
        }
        recentRequests.push_front(rec);
        while (recentRequests.size() > 32)
            recentRequests.pop_back();
        if (rec.tps > 0.0) {
            decodeHist.push_back(float(rec.tps));
            while (decodeHist.size() > 60)
                decodeHist.pop_front();
        }
    }

    void pollTelemetry(bool force = false) {
        auto now = chrono::steady_clock::now();
        if (!force && lastTelemPoll.time_since_epoch().count() != 0 &&
            chrono::duration_cast<chrono::milliseconds>(now - lastTelemPoll).count() < 250)
            return;
        lastTelemPoll = now;
        if (!loaded || !engine) {
            lock_guard lk(monitorMu);
            telemetry.loaded = false;
            telemetry.is_prefilling = false;
            telemetry.is_decoding = false;
            return;
        }
        auto t = engine->get_telemetry();
        if (!t)
            return;
        lock_guard lk(monitorMu);
        telemetry = *t;
        if (t->is_decoding && t->live_decode_tps > 0.0) {
            decodeHist.push_back(float(t->live_decode_tps));
            while (decodeHist.size() > 60)
                decodeHist.pop_front();
        }
        if (t->is_prefilling && t->live_prefill_tps > 0.0) {
            prefillHist.push_back(float(t->live_prefill_tps));
            while (prefillHist.size() > 60)
                prefillHist.pop_front();
        }
    }

    // Thread-safe tool approval handshake between worker thread and ImGui UI thread
    mutex approvalMu;
    condition_variable approvalCv;
    bool approvalPending = false;
    bool approvalAnswered = false;
    bool approvalResult = false;
    string approvalTool;
    string approvalArgs;
    string approvalReason;

    void respondApproval(bool approve) {
        {
            lock_guard lk(approvalMu);
            approvalResult = approve;
            approvalAnswered = true;
            approvalPending = false;
        }
        approvalCv.notify_all();
    }

    bool hasApprovalPending() {
        lock_guard lk(approvalMu);
        return approvalPending;
    }

    bool hasUndo() const {
        return !busy && agent && agent->snapshots().has_transactions();
    }

    bool undoLast(RollbackReport &rep, string &err) {
        if (busy || !agent) {
            err = "Agent is busy or not initialized";
            return false;
        }
        return agent->undo_last_turn(rep, err);
    }

    void resetSession() {
        if (busy)
            return;
        if (agent)
            agent->reset();
        else if (engine)
            engine->reset_session();
    }

    void setProfile(const string &name) {
        activeProfile = name;
        if (!busy && agent)
            agent->set_profile(request.resolveProfile(name));
    }

    void cancel() {
        if (busy) {
            stop = true;
            respondApproval(false);
            if (agent)
                agent->cancel_active();
            else if (loaded && engine)
                engine->cancel(id);
        }
    }
    ~Runtime() {
        cancel();
        if (worker.joinable())
            worker.join();
    }
    void unload() {
        if (busy)
            return;
        loaded = false;
        vision = false;
        agent.reset();
        engine.reset();
        metrics = {};
        {
            lock_guard lk(monitorMu);
            telemetry = EngineTelemetry{};
            decodeHist.clear();
            prefillHist.clear();
        }
        pushLog("Model unloaded.");
    }

    void ensureLoaded(const fs::path &ws, const string &profileName) {
        if (!loaded) {
            const auto &backend = request.provider();
            pushLog("Loading model: " + shortName(fromUtf(request.model().model)) + " (" + backend.name + ")");
            engine = backend.create(request.model());
            ModelConfig cfg = backend.configuration(request.model());
#ifdef HELIX_CPU_RANKER
            cfg.reserve_cpu_ranker_ram = request.cpuRanker;
#endif
            auto r = engine->load_model(cfg);
            if (!r.ok) {
                pushLog("Load failed: " + r.error);
                throw runtime_error(r.error);
            }
            workspace = ws;
            activeProfile = profileName;
            agent = make_unique<AgentCore>(*engine, ws, request.resolveProfile(profileName));
            vision = engine->get_capabilities().supports_vision;
            loaded = true;
            pushLog(vision ? "Input: text and images." : "Input: text only.");
            pushLog("Model ready (ctx=" + to_string(engine->get_context_capacity()) + ")");
        } else if (!agent || workspace != ws) {
            workspace = ws;
            activeProfile = profileName;
            agent = make_unique<AgentCore>(*engine, ws, request.resolveProfile(profileName));
        }
    }

    void startAgent(vector<Message> previous, const string &userPrompt, const fs::path &ws, const string &profileName, bool thinking,
                    vector<ImageInput> userImages = {}) {
        if (busy)
            return;
        busy = true;
        done = false;
        stop = false;
        filesChanged = false;
        pending.clear();
        detail = {};
        outcome.clear();
        error.clear();
        metrics = {};
        ++id;
        worker = thread([this, previous = move(previous), userPrompt, ws, profileName, thinking, userImages = move(userImages)]() mutable {
            try {
                ensureLoaded(ws, profileName);
                {
                    lock_guard lock(gate);
                    detail.start = GetTickCount64();
                    detail.requested = thinking && !stop;
                }
                if (!stop) {
                    if (!userImages.empty() && !vision) throw runtime_error(noVision);
                    if (!previous.empty()) agent->restore_chat(previous);
                    SamplingParams sp;
                    sp.enable_thinking = thinking;
                    sp.max_tokens = request.agentTokens;
                    sp.temperature = request.temperature;
                    sp.max_thinking_tokens = min(1200, sp.max_tokens - 128);

                    ExecutionBudget budget;
                    budget.max_steps = request.steps;
#ifdef HELIX_CPU_RANKER
                    budget.cpu_ranker = request.cpuRanker;
#endif
                    budget.build_triage = request.buildTriage;
                    budget.change_review = request.changeReview;
                    budget.git_triage = request.gitTriage;
                    budget.max_wall_seconds = request.timeout;

                    AgentCallbacks cb;
                    cb.on_context = [this](const auto &messages,const auto &tools,const auto &params) {
                        recordInput(messages,tools,params);
                    };
                    cb.on_retry = [this](const string &partial) { recording.event("attempt",partial,"retry"); };
                    cb.on_reasoning_delta = [this](const string &s) {
                        lock_guard lock(gate);
                        detail.append(s);
                    };
                    cb.on_content_delta = [this](const string &s) {
                        lock_guard lock(gate);
                        pending += s;
                    };
                    cb.on_subagent = [this](const string& agent, const string& status) {
                        pushLog(agent + ": " + status);
                        lock_guard lock(gate);
                        detail.event(agent, status);
                    };
                    cb.on_tool_call = [this](const ParsedToolCall &tc) {
                        recording.event("tool_call",tc.arguments_json,"requested",tc.name,tc.call_id);
                        pushLog("tool_call: " + tc.name);
                        lock_guard lock(gate);
                        detail.event("> " + tc.name,tc.arguments_json);
                    };
                    cb.on_tool_result = [this](const ParsedToolCall &tc, const ToolOutput &out) {
                        if ((tc.name == "edit_block" || tc.name == "download_file") && out.ok)
                            filesChanged = true;
                        recording.event("tool",out.content,out.ok ? (out.truncated ? "truncated" : "complete") : "error",
                                        tc.name,tc.call_id);
                        pushLog("tool_result: " + tc.name + (out.ok ? " ok " : " err ") +
                                to_string(out.content.size()) + "B");
                        lock_guard lock(gate);
                        detail.event((out.ok ? "< " : "! ") + tc.name + (out.truncated ? " […]" : ""),out.content);
                    };
                    cb.on_loop_detected = [this](const string &reason) {
                        pushLog("loop_guard: " + reason);
                        lock_guard lock(gate);
                        pending += "\n[LoopGuard: " + reason + "]\n";
                    };
                    cb.on_step_metrics = [this](int step, const RequestMetrics &m) {
                        recordRequest("agent#" + to_string(step), m);
                        lock_guard lock(gate);
                        metrics = m;
                    };
                    cb.on_approval_request = [this](const ParsedToolCall &tc, const PermissionResult &pr) -> bool {
                        unique_lock lk(approvalMu);
                        if (stop.load()) return false;
                        approvalTool = tc.name;
                        approvalArgs = tc.arguments_json;
                        approvalReason = pr.reason;
                        approvalAnswered = false;
                        approvalResult = false;
                        approvalPending = true;
                        approvalCv.wait(lk, [&] { return approvalAnswered || stop.load(); });
                        return !stop.load() && approvalResult;
                    };

                    agent->prefer_powershell(request.powershell);
                    auto res = agent->run_user_turn(userPrompt, sp, budget, cb, move(userImages));
                    outcome = res.stop_reason;
                    if (!res.final_text.empty())
                        recording.event("completion",res.final_text,res.stop_reason);
                    if (request.powershell && !agent->using_powershell())
                        pushLog("PowerShell unavailable. Using cmd.exe.");
                    if (res.thinking_fallback)
                        pushLog("Thinking limit reached. Retried without thinking.");
                    {
                        lock_guard lock(gate);
                        metrics = res.last_metrics;
                        if (res.stop_reason.starts_with("budget_"))
                            pending += "\n[Agent stopped: " + res.stop_reason + "]\n";
                    }
                    if (!res.ok && !res.error.empty())
                        error = res.error;
                }
            } catch (const exception &e) {
                error = e.what();
            }
            done = true;
        });
    }

    void startChatOnly(vector<Message> input, const fs::path &ws, const string &profileName, bool thinking) {
        if (busy)
            return;
        busy = true;
        done = false;
        stop = false;
        filesChanged = false;
        pending.clear();
        detail = {};
        outcome.clear();
        error.clear();
        metrics = {};
        ++id;
        worker = thread([this, input = move(input), ws, profileName, thinking]() mutable {
            try {
                ensureLoaded(ws, profileName);
                {
                    lock_guard lock(gate);
                    detail.start = GetTickCount64();
                    detail.requested = thinking && !stop;
                }
                if (!stop) {
                    if (!vision && !input.empty()) {
                        if (!input.back().images.empty()) throw runtime_error(noVision);
                        // Preserve the visible chat and its attachments for a later model switch.
                        for (auto &message : input) message.images.clear();
                    }
                    agent->reset(); // A subsequent agent turn must import this chat's visible history.
                    SamplingParams p;
                    p.enable_thinking = thinking;
                    p.max_tokens = request.chatTokens;
                    p.temperature = request.temperature;
                    p.max_thinking_tokens = min(1500, p.max_tokens - 128);
                    if (!input.empty() && Skills::requested(input.back().content)) {
                        string expanded, issue;
                        if (!Skills(ws).expand(input.back().content, expanded, issue))
                            throw runtime_error(issue);
                        input.back().content = move(expanded);
                        if (!check_skill_budget(*engine, input, {}, p, issue))
                            throw runtime_error(issue);
                    }
                    string finish;
                    bool visible = false;
                    auto stream = [&](const StreamEvent &e) {
                            if (e.kind == StreamEventKind::ReasoningDelta) {
                                lock_guard lock(gate);
                                detail.append(e.text);
                            }
                            if (e.kind == StreamEventKind::Finished) finish = e.finish_reason;
                            if (e.kind == StreamEventKind::ContentDelta &&
                                e.text.find_first_not_of(" \t\n\r") != string::npos) visible = true;
                            if (e.kind == StreamEventKind::ContentDelta) {
                                lock_guard lock(gate);
                                pending += e.text;
                            }
                            if (e.kind == StreamEventKind::Error)
                                error = e.error_message;
                            return !stop;
                    };
                    recordInput(input,{},p);
                    RequestMetrics result{};
                    auto r = engine->generate_stream(id, input, {}, p, stream, &result);
                    if (r.ok && !stop && !visible && p.enable_thinking && error.empty() &&
                        (finish == "thinking_cap" || (finish == "length" && result.reasoning_tokens))) {
                        pushLog("Thinking limit reached. Retrying without thinking.");
                        p.enable_thinking = false;
                        recording.event("attempt","","retry");
                        recordInput(input,{},p);
                        if (result.generated_tokens) recordRequest("chat retry", result);
                        result = {};
                        r = engine->generate_stream(id, input, {}, p, stream, &result);
                    }
                    if (!r.ok)
                        error = r.error;
                    else
                        recordRequest("chat", result);
                    lock_guard lock(gate);
                    metrics = result;
                }
            } catch (const exception &e) {
                error = e.what();
            }
            done = true;
        });
    }

    bool poll(Chat &row) {
        auto &output=row.messages.back().content;
        if (!busy)
            return false;
        bool end = done.load();
        if (end)
            worker.join();
        {
            lock_guard lock(gate);
            if (detail.start && !detail.elapsed && (end || !pending.empty() || !detail.tools.empty()))
                detail.elapsed=max<ULONGLONG>(1, GetTickCount64()-detail.start);
            auto &details=row.details;
            if(details.size()>=16 && !details.contains(row.messages.size()-1))details.erase(details.begin());
            auto &visible=details[row.messages.size()-1];
            if (visible.reasoning.size()!=detail.reasoning.size() || visible.tools.size()!=detail.tools.size() ||
                visible.start!=detail.start || visible.requested!=detail.requested || visible.elapsed!=detail.elapsed) visible=detail;
            output += pending;
            pending.clear();
        }
        if (end) {
            busy = false;
            if (stop)
                output += uiText(UiKey::UiNStopped);
            else if (!error.empty())
                output += "\n" + i18n::diagnostic(error);
            else if (output.empty())
                output = uiText(UiKey::UiNoVisibleOutputTryTurning);
        }
        return end;
    }
};
struct State : Preferences {
    HWND win{};
    fs::path root, storage, home, historyStorage;
    helix::history::Store histories;
    bool historyReady = false;
    void historyError(const exception &e) {
        MessageBoxW(win, fromUtf(string(tr(TextKey::HistoryError)) + "\n" + e.what()).c_str(), L"Helix", MB_ICONERROR);
    }
    vector<unique_ptr<Document>> docs;
    int active = 0, chat = 0;
    vector<Chat> chats{Chat{}};
    Runtime llm;
    bool ide = false, preview = false;
    string search;
    // IDE-02: in-flight file reads. open() retires the previous load before
    // starting a new one, so loading holds at most one entry; retired
    // futures wait in drain until their worker exits (destroying a
    // non-ready std::future would block).
    vector<PendingLoad> loading;
    vector<future<LoadOutcome>> drain;
    ~State() {
        // Never destroy a pending future before its worker exits: signal
        // every in-flight read, then wait for it to retire. The cancel
        // flags keep the worker's exits prompt.
        for (auto &p : loading) {
            p.cancel->store(true);
            if (p.done.valid())
                p.done.wait();
        }
        for (auto &f : drain)
            if (f.valid())
                f.wait();
    }
    void pollLoads() {
        auto ready = [](auto &f) { return f.valid() && f.wait_for(chrono::seconds(0)) == future_status::ready; };
        for (auto it = loading.begin(); it != loading.end();) {
            if (!ready(it->done)) {
                ++it;
                continue;
            }
            auto outcome = it->done.get();
            if (outcome.cancelled)
                it = loading.erase(it);
            else if (!outcome.error.empty()) {
                MessageBoxW(win, fromUtf(i18n::diagnostic(outcome.error)).c_str(), L"Helix", MB_ICONWARNING);
                it = loading.erase(it);
            } else {
                docs.push_back(move(outcome.doc));
                docs.back()->workspaceRoot = root;
                docs.back()->editor.SetReadOnly(!guardrails::writable(root, docs.back()->path) || docs.back()->paged);
                active = int(docs.size()) - 1;
                ide = true;
                it = loading.erase(it);
            }
        }
        for (auto it = drain.begin(); it != drain.end();)
            if (ready(*it))
                it = drain.erase(it);
            else
                ++it;
    }
    void init(HWND hwnd, bool test) {
        win = hwnd;
        preview = test;
        wchar_t module[32768];
        GetModuleFileNameW(nullptr, module, 32768);
        root = fs::path(module).parent_path();
        while (!root.empty() && root != root.root_path() &&
               !fs::exists(root / L"include/helix/llm_backend.hpp"))
            root = root.parent_path();
        if (root == root.root_path())
            root = fs::current_path();
        home = root;
        storage = helix::local_data_dir();
        if (!preview) {
            error_code ec;
            fs::create_directories(storage, ec);
            ifstream prefs(storage / "settings.txt");
            string path;
            prefs >> dark >> thinking;
            getline(prefs >> ws, path);
            if (!path.empty())
                model().model = path;
            historyStorage = storage;
            string last;
            if (getline(prefs, last) && !last.empty()) {
                auto folder = fromUtf(last);
                if (folder.is_absolute() && fs::is_directory(folder, ec)) {
                    auto dir = workspace::historyDir(storage, home, folder);
                    if (!dir.empty()) {
                        root = folder;
                        historyStorage = dir;
                    }
                }
            }
            read(prefs);
            loadHistory();
        }
        if (!preview && root == home && fs::exists(root / "include/helix/llm_backend.hpp"))
            open(root / "include/helix/llm_backend.hpp");
        ide = false;
    }
    void loadHistory() {
        historyReady = false;
        try {
            histories.open(historyStorage);
            auto stored = histories.load();
            for (auto &row : stored) {
                Chat c;
                static_cast<helix::history::Conversation &>(c) = move(row);
                chats.push_back(move(c));
            }
            historyReady = true;
        } catch (const exception &e) { historyError(e); }
    }
    bool saveSettings(const Preferences &settings) {
        if (preview)
            return true;
        auto tmp = storage / "settings.tmp";
        ofstream prefs(tmp);
        prefs << settings.dark << " " << settings.thinking << "\n" << settings.model().model
              << "\n" << utf(root) << "\n";
        settings.write(prefs);
        prefs.close();
        return prefs && MoveFileExW(tmp.c_str(), (storage / "settings.txt").c_str(), MOVEFILE_REPLACE_EXISTING);
    }
    bool saveSettings() { return saveSettings(*this); }
    bool persist() {
        if (preview)
            return true;
        try {
            if (historyReady && !llm.busy) {
                for (auto &c : chats) {
                    if (!c.pending) continue;
                    const string status = llm.stop ? "cancelled" : !llm.error.empty() ? "error" :
                        llm.outcome.empty() || llm.outcome=="done" ? "complete" : llm.outcome;
                    histories.finish(c,status);
                }
                histories.index(chats);
            }
        } catch (const exception &e) { historyError(e); return false; }
        return saveSettings();
    }
    bool switchWorkspace(fs::path folder, bool create) {
        if (llm.busy || folder.empty())
            return false;
        auto fail = [&](const wchar_t *message) {
            MessageBoxW(win, message, fromUtf(uiText(UiKey::UiHelixWorkspace)).c_str(), MB_ICONWARNING);
            return false;
        };
        error_code ec;
        if (!folder.is_absolute())
            return fail(fromUtf(uiText(UiKey::UiChooseAnAbsoluteFolderPath)).c_str());
        if (create && !guardrails::writable(folder, folder))
            return fail(fromUtf(uiText(UiKey::UiGuardrailsTheSelectedLocationIs)).c_str());
        if (!create) {
            folder = fs::canonical(folder, ec);
            if (ec || !fs::is_directory(folder, ec))
                return fail(fromUtf(uiText(UiKey::UiSelectAnExistingFolder)).c_str());
            if (fs::equivalent(folder, root, ec))
                return true;
        } else if (fs::exists(folder, ec)) {
            return fail(fromUtf(uiText(UiKey::UiThisNameIsTakenChoose)).c_str());
        }
        for (auto &doc : docs)
            if (!doc->confirm(win))
                return false;
        if (any_of(chats.begin(), chats.end(),
                   [](const Chat &c) { return !c.draft.empty() || !c.filename.empty(); }) &&
            MessageBoxW(win, fromUtf(uiText(UiKey::UiDiscardUnsentDraftsAndAttachments)).c_str(), L"Helix",
                        MB_OKCANCEL | MB_DEFBUTTON2) != IDOK)
            return false;
        if (!persist())
            return fail(fromUtf(uiText(UiKey::UiCouldNotSaveThisWorkspace)).c_str());
        if (create && !fs::create_directory(folder, ec))
            return fail(fromUtf(uiText(UiKey::UiCouldNotCreateTheFolder)).c_str());
        fs::directory_iterator check(folder, ec);
        if (ec)
            return fail(fromUtf(uiText(UiKey::UiCannotReadTheSelectedFolder)).c_str());
        auto dir = preview ? fs::path{} : workspace::historyDir(storage, home, folder);
        if (!preview && dir.empty())
            return fail(fromUtf(uiText(UiKey::UiCannotOpenTheLocalWorkspace)).c_str());

        llm.resetSession();
        llm.agent.reset();
        llm.workspace.clear();
        llm.metrics = {};
        root = folder;
        historyStorage = dir;
        docs.clear();
        chats.assign(1, Chat{});
        search.clear();
        active = chat = 0;
        if (!preview) loadHistory();
        if (!saveSettings())
            MessageBoxW(win, fromUtf(uiText(UiKey::UiCouldNotRememberTheSelected)).c_str(), L"Helix", MB_ICONWARNING);
        return true;
    }
    void reloadCleanDocs() {
        for (auto &d : docs)
            d->reloadIfClean();
    }
    void open(fs::path path) {
        if (path.empty())
            return;
        for (int i = 0; i < int(docs.size()); ++i)
            if (!docs[i]->diff && !docs[i]->markdownPreview && docs[i]->path == path) {
                active = i;
                ide = true;
                return;
            }
        for (auto &p : loading)
            if (p.path == path)
                return; // already being read
        if (isImageFile(path)) {
            // IDE-03: images decode on the UI thread (texture uploads are
            // UI-only) through the Artifact decoder/cache. Failures still
            // open a tab — it shows the error and a Reload button instead
            // of a modal, matching the Artifact preview's behaviour.
            imgstore::Image img;
            size_t budget = IDE_IMAGE_PIXELS;
            error_code ec;
            if (!fs::is_regular_file(path, ec))
                img.error = "Missing image file.";
            else if (fs::file_size(path, ec) > IDE_IMAGE_MAX)
                img.error = shortName(path) + " is over the 32 MiB image limit.";
            else
                imgstore::decode(path, img, budget);
            docs.push_back(make_unique<Document>(path, string{}));
            docs.back()->image = true;
            docs.back()->img = move(img);
            docs.back()->workspaceRoot = root;
            active = int(docs.size()) - 1;
            ide = true;
            return;
        }
        error_code ec;
        auto size = fs::file_size(path, ec);
        if (ec || !fs::is_regular_file(path, ec)) {
            MessageBoxW(win, fromUtf(uiText(UiKey::UiHelixCanTOpenThat)).c_str(), L"Helix", MB_ICONWARNING);
            return;
        }
        if (size > IDE_VIEW_MAX) {
            MessageBoxW(win, fromUtf(uiText(UiKey::UiHelixCanTOpenFiles)).c_str(), L"Helix", MB_ICONINFORMATION);
            return;
        }
        // One load at a time: retire any in-flight read first. Its future
        // moves to drain and is only destroyed once the worker has exited.
        for (auto &p : loading) {
            p.cancel->store(true);
            drain.push_back(move(p.done));
        }
        loading.clear();
        PendingLoad p;
        p.path = path;
        p.cancel = make_shared<atomic_bool>(false);
        p.done = async(launch::async, [cancel = p.cancel, path] { return loadFile(path, *cancel); });
        loading.push_back(move(p));
        ide = true;
    }
    void attach(fs::path p, string text) {
        if ((!text.empty() && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                                   int(text.size()), nullptr, 0)) ||
            text.size() > 48000 || text.find('\0') != string::npos) {
            MessageBoxW(win, fromUtf(uiText(UiKey::UiSelectASmallerExcerptUp)).c_str(), L"Helix", MB_OK);
            return;
        }
        auto &c = chats[chat];
        c.attachment = move(text);
        c.filename = guardrails::within(root,p) ? utf(p.lexically_relative(root)) : shortName(p);
    }
    void attachImage(const fs::path &p) {
        error_code ec;
        auto sz = fs::file_size(p, ec);
        if (ec || sz == 0 || sz > 16ull * 1024 * 1024) {
            MessageBoxW(win, fromUtf(uiText(UiKey::UiChooseAnImageUpTo)).c_str(), L"Helix", MB_OK);
            return;
        }
        auto raw = readFile(p);
        if (raw.empty())
            return;
        ImageInput img;
        img.name = shortName(p);
        img.bytes.assign(reinterpret_cast<const uint8_t *>(raw.data()),
                         reinterpret_cast<const uint8_t *>(raw.data()) + raw.size());
        chats[chat].pendingImages.push_back(move(img));
    }
    void submit() {
        auto &c = chats[chat];
        if ((c.draft.find_first_not_of(" \n\t\r") == string::npos && c.pendingImages.empty()) || llm.busy)
            return;
        error_code ec;
        if (!provider().fileFilter) {
            if (!c.pendingImages.empty()) {
                MessageBoxW(win,L"This provider accepts text only.",L"Helix",MB_OK);
                return;
            }
            auto notice = "Send to " + model().values.at("endpoint") + "\nModel: " + model().model +
                "\n\nIncludes conversation history, system instructions, selected text and attachments. "
                "Agent mode also sends tool definitions and results, including project contents. "
                "This approval covers all steps of this turn.";
            if (MessageBoxW(win, fromUtf(notice).c_str(), L"Helix - confirm destination",
                            MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES) return;
        }
        if (provider().fileFilter && !fs::is_regular_file(fromUtf(model().model), ec)) {
            auto p = pick(win, provider().fileFilter);
            if (p.empty())
                return;
            llm.unload();
            model().model = utf(p);
        }
        if (!c.pendingImages.empty() && llm.loaded && !llm.vision) {
            MessageBoxW(win, fromUtf(uiText(UiKey::UiThisModelIsTextOnly)).c_str(),
                        L"Helix", MB_ICONINFORMATION);
            return;
        }
        llm.request = *this;
        auto prompt = c.draft;
        if (prompt.empty() && !c.pendingImages.empty())
            prompt = "Describe this image.";
        if (!c.filename.empty())
            prompt += "\n\n--- " + c.filename + " ---\n" + c.attachment;
        bool restoring = !llm.agent || llm.agent->history().size() == 1;
        Message userMsg{Role::User, prompt};
        userMsg.images = c.pendingImages;
        try {
            if (!preview) {
                if (!historyReady) throw runtime_error("Workspace history unavailable");
                if (any_of(chats.begin(),chats.end(),[](auto &row){return row.pending;}) && !persist()) return;
                // Resolve both limits before publishing one snapshot. A failed
                // publication must not reset the model or consume the draft.
                const bool pressure=!c.lastTurn.empty() && llm.recording.turn==c.lastTurn && llm.loaded &&
                    llm.metrics.prompt_tokens + llm.metrics.generated_tokens >= model().context * 85LL / 100;
                size_t first=c.firstKept;
                if (pressure && c.messages.size()>first)
                    first=c.messages.size()>first+4 ? c.messages.size()-4 : c.messages.size();
                if (agentMode && (restoring || pressure)) {
                    size_t candidate=c.messages.size(), bytes=0;
                    while (candidate>first && c.messages.size()-candidate<24) {
                        bytes += c.messages[candidate-2].content.size()+c.messages[candidate-1].content.size();
                        if (bytes>16384) break;
                        candidate-=2;
                    }
                    first=candidate;
                }
                if (first>c.firstKept) {
                    histories.compact(c,first,pressure ? "context-pressure" : "restore-limit");
                    llm.resetSession();
                    restoring=true;
                }
                llm.recording = histories.begin(c,userMsg,profile);
            }
        } catch (const exception &e) { historyError(e); return; }
        auto imgs = move(c.pendingImages);
        c.pendingImages.clear();
        c.draft.clear();
        c.draftBeforeEnglish.reset();
        c.draftTranslationNotice.clear();
        c.draftTranslationRequest = 0;
        c.filename.clear();
        c.attachment.clear();
        vector<Message> previous;
        if (!c.summary.empty()) {
            previous.push_back({Role::User,"Earlier conversation context"});
            previous.push_back({Role::Assistant,c.summary});
        }
        if (!agentMode || restoring)
            previous.insert(previous.end(),c.messages.begin()+c.firstKept,c.messages.end());
        c.messages.push_back(move(userMsg));
        c.messages.push_back({Role::Assistant, {}});
        if (agentMode) {
            if (!restoring) previous.clear();
            llm.startAgent(move(previous), prompt, root, profile, thinking, move(imgs));
        } else {
            vector<Message> input{
                {Role::System,
                 "You are Helix, a local programming assistant. Answer in the user's language. You can only see "
                 "text and images explicitly provided in this chat. You cannot run commands or change files."}};
            input.insert(input.end(), previous.begin(), previous.end());
            input.push_back(c.messages[c.messages.size()-2]);
            llm.startChatOnly(move(input), root, profile, thinking);
        }
    }
    bool close() {
        for (auto &d : docs)
            if (!d->confirm(win))
                return false;
        if (llm.busy) {
            llm.cancel();
            while (llm.busy) {
                llm.poll(chats[chat]);
                Sleep(5);
            }
        }
        if (persist()) return true;
        return MessageBoxW(win,fromUtf(tr(TextKey::HistoryClose)).c_str(),L"Helix",
                           MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)==IDYES;
    }
};
