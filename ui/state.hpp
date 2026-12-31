#pragma once
#include <helix/agent_core.hpp>
#include <helix/skills.hpp>
#include <helix/guardrails.hpp>
#include "preferences.hpp"
#include <TextEditor.h>
#include <condition_variable>
#include <chrono>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <thread>
#include <algorithm>
#include <sstream>
#include <commdlg.h>
#include <shlobj.h>
#include "workspace.hpp"
namespace fs = std::filesystem;
using namespace helix;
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
inline fs::path pick(HWND window, const wchar_t *filter = nullptr) {
    wchar_t name[32768] = {};
    OPENFILENAMEW dialog{sizeof(OPENFILENAMEW)};
    dialog.hwndOwner = window;
    dialog.lpstrFile = name;
    dialog.nMaxFile = 32768;
    dialog.lpstrFilter =
        filter ? filter
              : L"Text files\0*.cpp;*.hpp;*.c;*.h;*.md;*.txt;*.json;*.py;*.glsl;*.gsc\0Archives\0*.7z;*.zip;*.rar;*.tar;*.gz;*.xz;*.bz2;*.zst;*.cab;*.iso;*.jar;*.apk;*.nupkg\0All files\0*.*\0";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&dialog) ? fs::path(name) : fs::path{};
}
struct Document {
    fs::path path;
    string original;
    TextEditor editor;
    fs::path workspaceRoot;
    bool dirty = false, archived = false;
    Document(fs::path p, string bytes) : path(p), original(bytes) {
        if (bytes.starts_with("\xef\xbb\xbf"))
            bytes.erase(0, 3);
        editor.SetShowWhitespaces(false);
        editor.SetTabSize(4);
        if (p.extension() == ".glsl")
            editor.SetLanguageDefinition(TextEditor::LanguageDefinition::GLSL());
        else if (p.extension() == ".md" || p.extension() == ".txt") {
            TextEditor::LanguageDefinition plain;
            plain.mName = "Text";
            editor.SetLanguageDefinition(plain);
        }
        editor.SetText(bytes);
    }
    void reloadIfClean() {
        if (archived || dirty || !fs::exists(path))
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
    bool save(HWND win) {
        if (!dirty)
            return true;
        if (archived) return false;
        if (!guardrails::writable(workspaceRoot, path)) {
            MessageBoxW(win, L"This file is read-only.", L"Guardrails", MB_ICONWARNING);
            return false;
        }
        if (!fs::exists(path) || readFile(path) != original) {
            MessageBoxW(win, L"The file changed on disk. Save cancelled to protect external edits.", L"Helix",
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
            MessageBoxW(win, L"Could not save this file.", L"Helix", MB_ICONERROR);
            return false;
        }
        original = bytes;
        dirty = false;
        return true;
    }
    bool confirm(HWND win) {
        if (!dirty)
            return true;
        int answer = MessageBoxW(win, (L"Save changes to " + path.filename().wstring() + L"?").c_str(),
                                 L"Helix", MB_YESNOCANCEL | MB_ICONQUESTION);
        return answer == IDNO || (answer == IDYES && save(win));
    }
};
struct Chat {
    vector<Message> messages;
    string draft, attachment, filename;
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
    thread worker;
    bool busy = false;
    RequestId id = 0;
    RequestMetrics metrics{};
    Preferences request;
    fs::path workspace;
    string activeProfile = "HELIX-Engine";

    // Live Basalt monitor telemetry & history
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
        logLines.push_back("[" + nowClock() + "] " + msg);
        while (logLines.size() > 128)
            logLines.pop_front();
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
        lock_guard lk(monitorMu);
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
            agent->set_profile(get_builtin_profile(name));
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
        }
        pushLog("Model unloaded.");
    }

    void ensureLoaded(const fs::path &ws, const string &profileName) {
        if (!loaded) {
            const auto &backend = request.provider();
            pushLog("Loading model: " + shortName(fromUtf(request.model().model)) + " (" + backend.name + ")");
            engine = backend.create();
            ModelConfig cfg = backend.configuration(request.model());
            auto r = engine->load_model(cfg);
            if (!r.ok) {
                pushLog("Load failed: " + r.error);
                throw runtime_error(r.error);
            }
            workspace = ws;
            activeProfile = profileName;
            agent = make_unique<AgentCore>(*engine, ws, get_builtin_profile(profileName));
            vision = engine->get_capabilities().supports_vision;
            loaded = true;
            pushLog(vision ? "Input: text and images." : "Input: text only.");
            pollTelemetry(true);
            pushLog("Model ready (ctx=" + to_string(engine->get_context_capacity()) + ")");
        } else if (!agent || workspace != ws) {
            workspace = ws;
            activeProfile = profileName;
            agent = make_unique<AgentCore>(*engine, ws, get_builtin_profile(profileName));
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
        error.clear();
        metrics = {};
        ++id;
        worker = thread([this, previous = move(previous), userPrompt, ws, profileName, thinking, userImages = move(userImages)]() mutable {
            try {
                ensureLoaded(ws, profileName);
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
                    budget.max_wall_seconds = request.timeout;

                    AgentCallbacks cb;
                    cb.on_content_delta = [this](const string &s) {
                        lock_guard lock(gate);
                        pending += s;
                    };
                    cb.on_tool_call = [this](const ParsedToolCall &tc) {
                        pushLog("tool_call: " + tc.name + " " + tc.arguments_json);
                        lock_guard lock(gate);
                        pending += "\n> " + tc.name + " " + tc.arguments_json + "\n";
                    };
                    cb.on_tool_result = [this](const ParsedToolCall &tc, const ToolOutput &out) {
                        if ((tc.name == "edit_block" || tc.name == "download_file") && out.ok)
                            filesChanged = true;
                        pushLog("tool_result: " + tc.name + (out.ok ? " ok " : " err ") +
                                to_string(out.content.size()) + "B");
                        lock_guard lock(gate);
                        pending += "< " + tc.name + (out.ok ? " [ok, " : " [err, ") +
                                   to_string(out.content.size()) + "B" +
                                   (out.truncated ? ", trunc" : "") + "]\n";
                        if (tc.name == "web_search" && out.ok)
                            pending += out.content.substr(0, out.content.find('\n')) + "\n";
                        if (!out.ok || tc.name == "run_cmd" || tc.name == "helix_action")
                            pending += "~~~\n" + out.content + "\n~~~\n";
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
        error.clear();
        metrics = {};
        ++id;
        worker = thread([this, input = move(input), ws, profileName, thinking]() mutable {
            try {
                ensureLoaded(ws, profileName);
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
                    auto r = engine->generate_stream(id, input, {}, p, stream, &metrics);
                    if (r.ok && !stop && !visible && p.enable_thinking && error.empty() &&
                        (finish == "thinking_cap" || (finish == "length" && metrics.reasoning_tokens))) {
                        pushLog("Thinking limit reached. Retrying without thinking.");
                        p.enable_thinking = false;
                        r = engine->generate_stream(id, input, {}, p, stream, &metrics);
                    }
                    if (!r.ok)
                        error = r.error;
                    else
                        recordRequest("chat", metrics);
                }
            } catch (const exception &e) {
                error = e.what();
            }
            done = true;
        });
    }

    bool poll(string &output) {
        if (!busy)
            return false;
        bool end = done.load();
        if (end)
            worker.join();
        {
            lock_guard lock(gate);
            output += pending;
            pending.clear();
        }
        if (end) {
            busy = false;
            if (stop)
                output += "\n[Stopped]";
            else if (!error.empty())
                output += "\n" + error;
            else if (output.empty())
                output = "No visible output. Try turning off thinking.";
        }
        return end;
    }
};
struct State : Preferences {
    HWND win{};
    fs::path root, storage, home, historyStorage;
    vector<unique_ptr<Document>> docs;
    int active = 0, chat = 0;
    vector<Chat> chats{Chat{}};
    Runtime llm;
    bool ide = false, preview = false;
    string search;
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
        wchar_t data[MAX_PATH];
        SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, data);
        storage = fs::path(data) / "HelixUI";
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
        if (root == home && fs::exists(root / "include/helix/llm_backend.hpp"))
            open(root / "include/helix/llm_backend.hpp");
        ide = false;
    }
    void loadHistory() {
            ifstream h(historyStorage / "history", ios::binary);
            size_t n = 0;
            while (h >> n && n > 0 && n <= 2000) {
                Chat c;
                for (size_t i = 0; i < n; ++i) {
                    size_t bytes = 0;
                    if (!(h >> bytes) || bytes > 4000000)
                        break;
                    h.get();
                    string s(bytes, 0);
                    if (!h.read(s.data(), bytes))
                        break;
                    c.messages.push_back({i % 2 ? Role::Assistant : Role::User, s});
                }
                if (c.messages.size() != n || n % 2)
                    break;
                chats.push_back(move(c));
            }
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
        if (!saveSettings())
            return false;
        ofstream h(historyStorage / "history.tmp", ios::binary);
        for (auto &c : chats)
            if (!c.messages.empty()) {
                h << c.messages.size() << '\n';
                for (auto &m : c.messages)
                    h << m.content.size() << '\n' << m.content << '\n';
            }
        h.close();
        return h && MoveFileExW((historyStorage / "history.tmp").c_str(),
                                (historyStorage / "history").c_str(), MOVEFILE_REPLACE_EXISTING);
    }
    bool switchWorkspace(fs::path folder, bool create) {
        if (llm.busy || folder.empty())
            return false;
        auto fail = [&](const wchar_t *message) {
            MessageBoxW(win, message, L"Helix workspace", MB_ICONWARNING);
            return false;
        };
        error_code ec;
        if (!folder.is_absolute())
            return fail(L"Choose an absolute folder path.");
        if (create && !guardrails::writable(folder, folder))
            return fail(L"Guardrails: the selected location is read-only.");
        if (!create) {
            folder = fs::canonical(folder, ec);
            if (ec || !fs::is_directory(folder, ec))
                return fail(L"Select an existing folder.");
            if (fs::equivalent(folder, root, ec))
                return true;
        } else if (fs::exists(folder, ec)) {
            return fail(L"This name is taken. Choose a new name or use Open workspace.");
        }
        for (auto &doc : docs)
            if (!doc->confirm(win))
                return false;
        if (any_of(chats.begin(), chats.end(),
                   [](const Chat &c) { return !c.draft.empty() || !c.filename.empty(); }) &&
            MessageBoxW(win, L"Discard unsent drafts and attachments when switching workspace?", L"Helix",
                        MB_OKCANCEL | MB_DEFBUTTON2) != IDOK)
            return false;
        if (!persist())
            return fail(L"Could not save this workspace. Switching cancelled.");
        if (create && !fs::create_directory(folder, ec))
            return fail(L"Could not create the folder. Check the name and write permissions.");
        fs::directory_iterator check(folder, ec);
        if (ec)
            return fail(L"Cannot read the selected folder.");
        auto dir = preview ? fs::path{} : workspace::historyDir(storage, home, folder);
        if (!preview && dir.empty())
            return fail(L"Cannot open the local workspace history.");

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
            MessageBoxW(win, L"Could not remember the selected workspace.", L"Helix", MB_ICONWARNING);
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
            if (docs[i]->path == path) {
                active = i;
                ide = true;
                return;
            }
        error_code ec;
        auto size = fs::file_size(path, ec);
        if (!ec && size <= 1024 * 1024) {
            auto bytes = readFile(path);
            if (bytes.size() == size && bytes.find('\0') == string::npos &&
                (bytes.empty() || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(),
                                                      int(bytes.size()), nullptr, 0))) {
                docs.push_back(make_unique<Document>(path, bytes));
                docs.back()->workspaceRoot = root;
                docs.back()->editor.SetReadOnly(!guardrails::writable(root, path));
                active = int(docs.size()) - 1;
                ide = true;
                return;
            }
        }
        MessageBoxW(win, L"Open a UTF-8 text file up to 1 MiB.", L"Helix", MB_ICONINFORMATION);
    }
    void attach(fs::path p, string text) {
        if ((!text.empty() && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                                   int(text.size()), nullptr, 0)) ||
            text.size() > 48000 || text.find('\0') != string::npos) {
            MessageBoxW(win, L"Select a smaller excerpt (up to 48 KB of text).", L"Helix", MB_OK);
            return;
        }
        auto &c = chats[chat];
        c.attachment = move(text);
        c.filename = shortName(p);
    }
    void attachImage(const fs::path &p) {
        error_code ec;
        auto sz = fs::file_size(p, ec);
        if (ec || sz == 0 || sz > 16ull * 1024 * 1024) {
            MessageBoxW(win, L"Choose an image up to 16 MB.", L"Helix", MB_OK);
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
        if (provider().fileFilter && !fs::is_regular_file(fromUtf(model().model), ec)) {
            auto p = pick(win, provider().fileFilter);
            if (p.empty())
                return;
            llm.unload();
            model().model = utf(p);
        }
        if (!c.pendingImages.empty() && llm.loaded && !llm.vision) {
            MessageBoxW(win, L"This model is text-only. Choose a vision-capable model or remove the image.",
                        L"Helix", MB_ICONINFORMATION);
            return;
        }
        llm.request = *this;
        auto prompt = c.draft;
        if (prompt.empty() && !c.pendingImages.empty())
            prompt = "Describe this image.";
        if (!c.filename.empty())
            prompt += "\n\n--- " + c.filename + " ---\n" + c.attachment;
        auto imgs = move(c.pendingImages);
        c.pendingImages.clear();
        c.draft.clear();
        c.filename.clear();
        c.attachment.clear();
        Message userMsg{Role::User, prompt};
        userMsg.images = imgs;
        c.messages.push_back(move(userMsg));
        c.messages.push_back({Role::Assistant, {}});
        if (agentMode) {
            vector<Message> previous;
            if (!llm.agent || llm.agent->history().size() == 1) {
                // Capture before the worker starts. Restore recent visible text only.
                size_t first = c.messages.size() - 2;
                size_t bytes = 0;
                while (first >= 2 && previous.size() < 24) {
                    const auto &u = c.messages[first - 2], &a = c.messages[first - 1];
                    bytes += u.content.size() + a.content.size();
                    if (bytes > 16384) break;
                    previous.insert(previous.begin(), {Message{Role::User, u.content},
                                                       Message{Role::Assistant, a.content}});
                    first -= 2;
                }
            }
            llm.startAgent(move(previous), prompt, root, profile, thinking, move(imgs));
        } else {
            vector<Message> input{
                {Role::System,
                 "You are Helix, a local programming assistant. Answer in the user's language. You can only see "
                 "text and images explicitly provided in this chat. You cannot run commands or change files."}};
            input.insert(input.end(), c.messages.begin(), c.messages.end() - 1);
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
                llm.poll(chats[chat].messages.back().content);
                Sleep(5);
            }
        }
        persist();
        return true;
    }
};
