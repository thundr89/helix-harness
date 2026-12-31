#pragma once
#include <windows.h>
#include <objbase.h>
#include <winsqlite/winsqlite3.h>
#include <helix/llm_backend.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <iomanip>
#include <sstream>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

// The SQLite implementation ships with Windows. Each database is self-contained.
#pragma comment(lib, "winsqlite3.lib")
namespace helix::history {
namespace fs = std::filesystem;
using std::string;
using std::vector;
using std::runtime_error;

inline string guid() {
    GUID g{};
    if (FAILED(CoCreateGuid(&g))) throw runtime_error("Cannot allocate history ID");
    string s;
    for (auto c : std::bit_cast<std::array<unsigned char, 16>>(g)) {
        s += "0123456789abcdef"[c >> 4];
        s += "0123456789abcdef"[c & 15];
    }
    return s;
}
inline bool validId(const string &s) {
    return s.size() == 32 && s.find_first_not_of("0123456789abcdef") == string::npos;
}
inline int64_t now() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}
inline void publish(const fs::path &temp, const fs::path &dest, bool replace = false) {
    if (!MoveFileExW(temp.c_str(), dest.c_str(), MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0)))
        throw runtime_error("Cannot publish history file");
}

struct Statement {
    sqlite3_stmt *stmt{};
    explicit Statement(sqlite3 *db, const char *sql) {
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK)
            throw runtime_error(sqlite3_errmsg(db));
    }
    Statement(const Statement &) = delete;
    ~Statement() { sqlite3_finalize(stmt); }
    void bind(int i, const string &s) {
        if (s.size() > 0x3fffffff || sqlite3_bind_text(stmt, i, s.data(), int(s.size()), SQLITE_TRANSIENT) != SQLITE_OK)
            throw runtime_error("Cannot bind history field");
    }
    void bind(int i, int64_t value) {
        if (sqlite3_bind_int64(stmt, i, value) != SQLITE_OK) throw runtime_error("Invalid history number");
    }
    bool row() {
        int rc = sqlite3_step(stmt);
        if (rc != SQLITE_ROW && rc != SQLITE_DONE) throw runtime_error(sqlite3_errmsg(sqlite3_db_handle(stmt)));
        return rc == SQLITE_ROW;
    }
    string text(int i = 0) const {
        auto p = reinterpret_cast<const char *>(sqlite3_column_text(stmt, i));
        if (!p) throw runtime_error("Missing history field");
        return {p, size_t(sqlite3_column_bytes(stmt, i))};
    }
    int64_t number(int i = 0) const { return sqlite3_column_int64(stmt, i); }
};
struct Db {
    sqlite3 *db{};
    Db(const Db &) = delete;
    explicit Db(const fs::path &path, bool create = false) {
        auto name = path.u8string();
        if (sqlite3_open_v2(reinterpret_cast<const char *>(name.c_str()), &db,
                SQLITE_OPEN_READWRITE | (create ? SQLITE_OPEN_CREATE : 0), nullptr) != SQLITE_OK) {
            sqlite3_close(db);
            throw runtime_error("Cannot open local history");
        }
        sqlite3_busy_timeout(db, 2000);
        sqlite3_exec(db, "PRAGMA trusted_schema=OFF; PRAGMA foreign_keys=ON;", nullptr, nullptr, nullptr);
    }
    ~Db() { sqlite3_close(db); } // Closing rolls back an unfinished transaction.
    template<class... T> void run(const char *sql, const T &...args) {
        Statement s(db, sql);
        [[maybe_unused]] int i = 0;
        (s.bind(++i, args), ...);
        s.row();
    }
    string one(const char *sql) {
        Statement s(db, sql);
        if (!s.row()) throw runtime_error("Missing history record");
        return s.text();
    }
    void check() {
        if (one("PRAGMA quick_check") != "ok" || one("PRAGMA user_version") != "1")
            throw runtime_error("Damaged or unsupported history");
        Statement refs(db, "PRAGMA foreign_key_check");
        if (refs.row()) throw runtime_error("Broken history reference");
        Statement missing(db, "SELECT 1 FROM images WHERE length(data)!=bytes OR bytes<=0 LIMIT 1");
        if (missing.row()) throw runtime_error("Broken history attachment");
    }
    void init(const string &workspace, const string &id, int64_t order) {
        const char *schema = R"sql(
PRAGMA user_version=1;
CREATE TABLE chat(id TEXT PRIMARY KEY, workspace TEXT, created INTEGER, position INTEGER, parent TEXT, source TEXT);
CREATE TABLE turns(id TEXT PRIMARY KEY, seq INTEGER UNIQUE, state TEXT, started INTEGER, finished INTEGER, profile TEXT);
CREATE TABLE messages(id TEXT PRIMARY KEY, turn TEXT REFERENCES turns, role TEXT, body TEXT, created INTEGER,
                      state TEXT, reply_to TEXT, tool TEXT, call_id TEXT, seq INTEGER, UNIQUE(turn,seq));
CREATE TABLE images(id TEXT PRIMARY KEY, name TEXT, bytes INTEGER, data BLOB NOT NULL);
CREATE TABLE attachments(message TEXT REFERENCES messages, image TEXT REFERENCES images, seq INTEGER);
CREATE TABLE frames(id TEXT PRIMARY KEY, turn TEXT REFERENCES turns, question TEXT REFERENCES messages,
                    created INTEGER, model TEXT, sampling TEXT, provider TEXT);
CREATE TABLE inputs(frame TEXT REFERENCES frames, seq INTEGER, role TEXT, body TEXT, reasoning TEXT,
                    tool TEXT, call_id TEXT, PRIMARY KEY(frame,seq));
CREATE TABLE input_images(frame TEXT, seq INTEGER, image TEXT REFERENCES images,
                    FOREIGN KEY(frame,seq) REFERENCES inputs);
CREATE TABLE calls(frame TEXT, seq INTEGER, id TEXT, name TEXT, args TEXT,
                    FOREIGN KEY(frame,seq) REFERENCES inputs);
CREATE TABLE tools(frame TEXT REFERENCES frames, name TEXT, description TEXT, schema_json TEXT);
CREATE TABLE cuts(id TEXT PRIMARY KEY, created INTEGER, reason TEXT, last_turn TEXT, first_kept INTEGER, summary TEXT);
CREATE TABLE snapshot(id TEXT PRIMARY KEY, created INTEGER, reason TEXT, last_turn TEXT);
)sql";
        if (sqlite3_exec(db, schema, nullptr, nullptr, nullptr) != SQLITE_OK) throw runtime_error(sqlite3_errmsg(db));
        run("INSERT INTO chat VALUES(?,?,?,?,'','')", id, workspace, now(), order);
    }
    string image(const ImageInput &img) {
        if (img.bytes.empty() || img.bytes.size() > 16 * 1024 * 1024) throw runtime_error("Invalid image attachment");
        auto bind = [&](Statement &s) {
            if (sqlite3_bind_blob(s.stmt, 1, img.bytes.data(), int(img.bytes.size()), SQLITE_STATIC) != SQLITE_OK)
                throw runtime_error("Cannot store attachment");
            s.bind(2, img.name);
        };
        Statement existing(db, "SELECT id FROM images WHERE data=? AND name=? LIMIT 1");
        bind(existing);
        if (existing.row()) return existing.text();
        string id = guid();
        Statement add(db, "INSERT INTO images(data,name,id,bytes) VALUES(?,?,?,?)");
        bind(add);
        add.bind(3, id);
        add.bind(4, int64_t(img.bytes.size()));
        add.row();
        return id;
    }
};

struct Conversation {
    string id, lastTurn, question, answer, summary;
    size_t firstKept = 0;
    vector<Message> messages;
    bool pending = false;
};
inline void appendPair(Db &d, Conversation &c, const Message &user, const string &answer, const string &profile, bool legacy) {
    const auto time = legacy ? 0 : now();
    c.lastTurn = guid();
    c.question = guid();
    c.answer = guid();
    d.run("INSERT INTO turns VALUES(?,(SELECT count(*) FROM turns),?,?,?,?)",
          c.lastTurn, legacy ? "legacy_unknown" : "pending", time, 0, profile);
    d.run("INSERT INTO messages VALUES(?,?,'user',?,?,?,'','','',0)", c.question,c.lastTurn,user.content,time,
          legacy ? "legacy_unknown" : "complete");
    int seq = 0;
    for (const auto &img : user.images)
        d.run("INSERT INTO attachments VALUES(?,?,?)", c.question, d.image(img), seq++);
    d.run("INSERT INTO messages VALUES(?,?,'assistant',?,?,?,?, '', '',2147483647)",
          c.answer,c.lastTurn,answer,time,legacy ? "legacy_unknown" : "pending",c.question);
}
inline Conversation read(const fs::path &path, const string &workspace) {
    Db d(path);
    d.check();
    Conversation c;
    c.id = d.one("SELECT id FROM chat");
    if (!validId(c.id) || d.one("SELECT workspace FROM chat") != workspace) throw runtime_error("History ID mismatch");
    Statement s(d.db, R"(SELECT t.id,q.id,q.body,a.id,a.body FROM turns t
        JOIN messages q ON q.turn=t.id AND q.role='user'
        JOIN messages a ON a.turn=t.id AND a.role='assistant' AND a.reply_to=q.id ORDER BY t.seq)");
    while (s.row()) {
        c.lastTurn = s.text(0);
        c.question = s.text(1);
        c.answer = s.text(3);
        Message m{Role::User,s.text(2)};
        Statement images(d.db, "SELECT name,data FROM attachments a JOIN images i ON i.id=a.image WHERE message=? ORDER BY seq");
        images.bind(1,c.question);
        while (images.row()) {
            auto data = static_cast<const uint8_t *>(sqlite3_column_blob(images.stmt,1));
            const int n = sqlite3_column_bytes(images.stmt,1);
            if (!data || n <= 0 || n > 16*1024*1024) throw runtime_error("Invalid attachment");
            m.images.push_back({images.text(),{data,data+n}});
        }
        c.messages.push_back(std::move(m));
        c.messages.push_back({Role::Assistant,s.text(4)});
    }
    if (std::to_string(c.messages.size()/2) != d.one("SELECT count(*) FROM turns"))
        throw runtime_error("Incomplete conversation");
    Statement cut(d.db,"SELECT first_kept,summary FROM cuts ORDER BY rowid DESC LIMIT 1");
    if (cut.row()) {
        c.firstKept = size_t(cut.number());
        c.summary = cut.text(1);
        if (c.firstKept > c.messages.size() || c.firstKept%2) throw runtime_error("Invalid summary cursor");
    }
    return c;
}

struct Recorder {
    fs::path file;
    string turn, question, frame;
    void event(const char *role, const string &body, const string &state, const string &tool = {}, const string &call = {}) const {
        if (file.empty()) return;
        Db d(file);
        d.run("INSERT INTO messages VALUES(?,?,?,?,?,?,?,?,?,(SELECT count(*) FROM messages WHERE turn=?)-1)",
              guid(),turn,role,body,now(),state,question,tool,call,turn);
    }
    void capture(const vector<Message> &messages, const vector<ToolSchema> &tools, const SamplingParams &p,
                 const ModelConfig &model, const string &provider) {
        if (file.empty()) return;
        Db d(file);
        d.run("BEGIN IMMEDIATE");
        frame = guid();
        // Whitelist inference parameters. Never serialize the full preferences or provider environment.
        std::ostringstream settings, sampling;
        settings << std::quoted(model.model_path) << ' ' << model.max_context << ' ' << model.kv_format << ' '
                 << model.kv_pool_full << ' ' << model.spec << ' ' << model.vram_reserve_mib << ' '
                 << model.gpu_device << ' ' << model.enable_vision;
        sampling << std::setprecision(9) << p.max_tokens << ' ' << p.temperature << ' ' << p.top_p << ' '
                 << p.top_k << ' ' << p.repeat_penalty << ' ' << p.seed << ' ' << p.enable_thinking << ' '
                 << p.max_thinking_tokens << ' ' << p.grammar_json_schema.has_value() << ' '
                 << p.basalt_grammar_json.has_value() << ' ' << std::quoted(p.grammar_json_schema.value_or("")) << ' '
                 << std::quoted(p.basalt_grammar_json.value_or(""));
        d.run("INSERT INTO frames VALUES(?,?,?,?,?,?,?)",frame,turn,question,now(),settings.str(),sampling.str(),provider);
        int seq = 0;
        for (const auto &m : messages) {
            const char *role = m.role == Role::User ? "user" : m.role == Role::Assistant ? "assistant" :
                               m.role == Role::Tool ? "tool" : "system";
            d.run("INSERT INTO inputs VALUES(?,?,?,?,?,?,?)",frame,seq,role,m.content,m.reasoning,m.tool_name,m.tool_call_id);
            for (const auto &img : m.images) d.run("INSERT INTO input_images VALUES(?,?,?)", frame, seq, d.image(img));
            for (const auto &call : m.tool_calls)
                d.run("INSERT INTO calls VALUES(?,?,?,?,?)",frame,seq,call.call_id,call.name,call.arguments_json);
            ++seq;
        }
        for (const auto &t : tools)
            d.run("INSERT INTO tools VALUES(?,?,?,?)",frame,t.name,t.description,t.parameters_json_schema);
        d.run("COMMIT");
    }
};

// Reconstruct a backend request for inspection. This function never submits it.
struct SavedInput {
    string provider;
    ModelConfig model;
    SamplingParams sampling;
    vector<Message> messages;
    vector<ToolSchema> tools;
};
inline SavedInput replayInput(Db &db, const string &frame) {
    SavedInput saved;
    Statement f(db.db,"SELECT model,sampling,provider FROM frames WHERE id=?");
    f.bind(1,frame);
    if (!f.row()) throw runtime_error("Missing recorded frame");
    saved.provider=f.text(2);
    auto &m=saved.model;
    auto &p=saved.sampling;
    std::istringstream settings(f.text()), params(f.text(1));
    bool hasSchema=false,hasGrammar=false;
    string schema,grammar;
    if (!(settings >> std::quoted(m.model_path) >> m.max_context >> m.kv_format >> m.kv_pool_full >>
          m.spec >> m.vram_reserve_mib >> m.gpu_device >> m.enable_vision) ||
        !(params >> p.max_tokens >> p.temperature >> p.top_p >> p.top_k >> p.repeat_penalty >>
          p.seed >> p.enable_thinking >> p.max_thinking_tokens >> hasSchema >> hasGrammar >>
          std::quoted(schema) >> std::quoted(grammar)))
        throw runtime_error("Broken model settings");
    if (hasSchema) p.grammar_json_schema=schema;
    if (hasGrammar) p.basalt_grammar_json=grammar;
    Statement rows(db.db,"SELECT seq,role,body,reasoning,tool,call_id FROM inputs WHERE frame=? ORDER BY seq");
    rows.bind(1,frame);
    while (rows.row()) {
        auto role=rows.text(1);
        Message msg{role=="system"?Role::System:role=="tool"?Role::Tool:role=="user"?Role::User:Role::Assistant,
                    rows.text(2),rows.text(5),rows.text(4)};
        msg.reasoning=rows.text(3);
        Statement calls(db.db,"SELECT id,name,args FROM calls WHERE frame=? AND seq=? ORDER BY rowid");
        calls.bind(1,frame);
        calls.bind(2,rows.number());
        while (calls.row()) msg.tool_calls.push_back({calls.text(),calls.text(1),calls.text(2)});
        Statement imgs(db.db,"SELECT i.name,i.data FROM input_images a JOIN images i ON i.id=a.image "
                              "WHERE frame=? AND seq=? ORDER BY a.rowid");
        imgs.bind(1,frame);
        imgs.bind(2,rows.number());
        while (imgs.row()) {
            auto bytes=static_cast<const uint8_t *>(sqlite3_column_blob(imgs.stmt,1));
            const int n=sqlite3_column_bytes(imgs.stmt,1);
            if (!bytes || n<=0 || n>16*1024*1024) throw runtime_error("Broken request image");
            msg.images.push_back({imgs.text(),{bytes,bytes+n}});
        }
        saved.messages.push_back(std::move(msg));
    }
    Statement tools(db.db,"SELECT name,description,schema_json FROM tools WHERE frame=? ORDER BY rowid");
    tools.bind(1,frame);
    while (tools.row()) saved.tools.push_back({tools.text(),tools.text(1),tools.text(2)});
    return saved;
}

struct Snapshot {
    fs::path path;
    string id, reason, lastTurn;
    int64_t created{};
    uintmax_t bytes{};
};
inline string excerpt(const string &s, size_t limit) {
    auto n = std::min(limit, s.size());
    while (n && n < s.size() && (static_cast<unsigned char>(s[n]) & 192) == 128) --n;
    return s.substr(0,n);
}
struct Store {
    fs::path root;
    string workspace;
    fs::path file(const string &id) const {
        if (!validId(id) || root.empty()) throw runtime_error("Invalid chat ID");
        return root / id / "chat.sqlite";
    }
    static void migrate(const fs::path &stage, const fs::path &old, const string &workspace) {
        if (!fs::exists(old)) return;
        const auto backup = stage / "history.legacy";
        fs::copy_file(old,backup);
        std::ifstream in(backup,std::ios::binary);
        if (!in) throw runtime_error("Cannot open legacy history");
        int64_t order = 0;
        while (in >> std::ws && in.peek() != EOF) {
            size_t n = 0;
            if (!(in >> n) || n > 1000000) throw runtime_error("Invalid legacy conversation length");
            Conversation c;
            c.id = guid();
            fs::create_directory(stage / c.id);
            Db d(stage / c.id / "chat.sqlite",true);
            d.run("BEGIN");
            d.init(workspace,c.id,order++);
            auto field = [&] {
                size_t len = 0;
                if (!(in >> len) || len > 256*1024*1024 || in.get() != '\n')
                    throw runtime_error("Invalid legacy message length");
                string data(len,0);
                if (!in.read(data.data(),len)) throw runtime_error("Incomplete legacy message");
                return data;
            };
            for (size_t i = 0; i < n; i += 2) {
                Message user{Role::User,field()};
                appendPair(d,c,user,i+1<n ? field() : "", "", true);
            }
            d.run("COMMIT");
            d.check();
        }
        if (in.bad()) throw runtime_error("Legacy history read failed");
    }
    void open(const fs::path &folder) {
        if (folder.empty()) throw runtime_error("Missing workspace storage");
        root = folder / "history-v2";
        if (!fs::exists(root)) {
            const auto temp = folder / ("history-stage-" + guid());
            fs::create_directory(temp);
            workspace = guid();
            std::ofstream out(temp / "workspace.id",std::ios::binary);
            out << workspace;
            out.close();
            if (!out) throw runtime_error("Cannot save workspace identity");
            migrate(temp,folder / "history",workspace);
            publish(temp,root);
        }
        std::ifstream in(root / "workspace.id");
        if (!(in >> workspace) || !validId(workspace)) throw runtime_error("Invalid workspace identity");
    }
    vector<Conversation> load() const {
        vector<std::pair<int64_t,Conversation>> sorted;
        for (const auto &entry : fs::directory_iterator(root)) {
            auto id = entry.path().filename().string();
            if (!validId(id) || !entry.is_directory()) continue;
            auto path = file(id);
            auto c = read(path,workspace);
            if (c.id != id) throw runtime_error("Invalid history directory");
            Db d(path);
            d.run("BEGIN IMMEDIATE");
            d.run("UPDATE messages SET state='interrupted' WHERE state='pending'");
            d.run("UPDATE turns SET state='interrupted' WHERE state='pending'");
            d.run("COMMIT");
            sorted.emplace_back(std::stoll(d.one("SELECT position FROM chat")),std::move(c));
        }
        std::stable_sort(sorted.begin(),sorted.end(),[](auto &a,auto &b){return a.first<b.first;});
        vector<Conversation> result;
        for (auto &item : sorted) result.push_back(std::move(item.second));
        index(result);
        return result;
    }
    template<class List> void index(const List &chats) const {
        const auto temp = root / ("index-" + guid() + ".tmp");
        {
            Db db(temp,true);
            db.run("CREATE TABLE chats(workspace TEXT,id TEXT PRIMARY KEY,title TEXT,modified INTEGER,position INTEGER)");
            db.run("BEGIN");
            int i = 0;
            for (const auto &c : chats) {
                if (c.id.empty()) continue;
                Db d(file(c.id));
                const auto title = c.messages.empty() ? "" : excerpt(c.messages.front().content,160);
                d.run("UPDATE chat SET position=? WHERE position!=?",i,i);
                db.run("INSERT INTO chats VALUES(?,?,?,?,?)",workspace,c.id,title,
                       std::stoll(d.one("SELECT coalesce(max(max(started,finished)),0) FROM turns")),i++);
            }
            db.run("COMMIT");
        }
        publish(temp,root/"index.sqlite",true);
    }
    Recorder begin(Conversation &c, const Message &user, const string &profile) const {
        const bool fresh = c.id.empty();
        const auto id = fresh ? guid() : c.id;
        const auto path = file(id);
        const auto dir = fresh ? root/("new-"+id) : path.parent_path();
        if (fresh) fs::create_directory(dir);
        Conversation next;
        {
            Db d(dir/"chat.sqlite",fresh);
            d.run("BEGIN IMMEDIATE");
            if (fresh) d.init(workspace,id,-now());
            else if (d.one("SELECT coalesce((SELECT id FROM turns ORDER BY seq DESC LIMIT 1),'')") != c.lastTurn)
                throw runtime_error("History changed in another session");
            appendPair(d,next,user,"",profile,false);
            d.run("COMMIT");
        }
        if (fresh) publish(dir,path.parent_path());
        c.id=id;
        c.lastTurn=next.lastTurn;
        c.question=next.question;
        c.answer=next.answer;
        c.pending=true;
        return {path,c.lastTurn,c.question,{}};
    }
    void finish(Conversation &c, const string &state) const {
        if (!c.pending) return;
        Db d(file(c.id));
        d.run("BEGIN IMMEDIATE");
        d.run("UPDATE messages SET body=?,state=?,created=? WHERE id=?",c.messages.back().content,state,now(),c.answer);
        if (sqlite3_changes(d.db)!=1) throw runtime_error("Missing pending answer");
        d.run("UPDATE turns SET state=?,finished=? WHERE id=?",state,now(),c.lastTurn);
        d.run("COMMIT");
        c.pending=false;
    }
    void remove(const string &id) const {
        if (id.empty()) return;
        const auto dir = root/("deleted-"+id);
        publish(file(id).parent_path(),dir);
        // Only remove application-owned files from the explicitly deleted chat.
        std::error_code ec;
        fs::remove(dir/"chat.sqlite",ec);
        auto snapshotsDir = dir/"snapshots";
        if (fs::is_directory(snapshotsDir,ec)) {
            for (const auto &f : fs::directory_iterator(snapshotsDir,ec))
                if (f.path().extension()==".sqlite" && validId(f.path().stem().string()))
                    fs::remove(f.path(),ec);
            fs::remove(snapshotsDir,ec);
        }
        fs::remove(dir,ec);
    }

    static void copyDatabase(const fs::path &from, const fs::path &to) {
        Db src(from), dest(to,true);
        auto *backup = sqlite3_backup_init(dest.db, "main", src.db, "main");
        if (!backup) throw runtime_error("Cannot start history backup");
        int status = sqlite3_backup_step(backup,-1);
        int finish = sqlite3_backup_finish(backup);
        if (status != SQLITE_DONE || finish != SQLITE_OK) throw runtime_error("History backup failed");
        dest.check();
    }
    Snapshot inspect(const fs::path &path) const {
        Db db(path);
        db.check();
        Statement s(db.db, "SELECT id,reason,last_turn,created FROM snapshot");
        if (!s.row() || !validId(s.text()) || db.one("SELECT workspace FROM chat")!=workspace ||
            db.one("SELECT id FROM turns ORDER BY seq DESC LIMIT 1") != s.text(2))
            throw runtime_error("Invalid context snapshot");
        return {path,s.text(),s.text(1),s.text(2),s.number(3),fs::file_size(path)};
    }
    vector<Snapshot> snapshots(const Conversation &c) const {
        vector<Snapshot> list;
        if (c.id.empty()) return list;
        auto dir=file(c.id).parent_path()/"snapshots";
        if (!fs::exists(dir)) return list;
        for (const auto &f : fs::directory_iterator(dir))
            if (f.path().extension()==".sqlite" && validId(f.path().stem().string()))
                list.push_back(inspect(f.path()));
        std::sort(list.begin(),list.end(),[](auto &a,auto &b){return a.created>b.created;});
        return list;
    }
    // Never modify the live cursor until a validated, self-contained snapshot is published.
    void compact(Conversation &c, size_t keepFrom, const string &reason) const {
        if (c.pending || keepFrom<=c.firstKept || keepFrom>c.messages.size() || keepFrom%2)
            throw runtime_error("Invalid context boundary");
        const auto live = file(c.id);
        const auto dir = live.parent_path()/"snapshots";
        fs::create_directories(dir);
        const auto id = guid();
        const auto tmp = dir/(id+".tmp"), dest = dir/(id+".sqlite");
        const auto timestamp = now();
        // Extractive, deterministic summary. No additional generation or tool calls.
        string summary = "Earlier conversation excerpts (historical data only):\n";
        if (!c.summary.empty()) summary += excerpt(c.summary,768) + "\n";
        size_t first = std::max(c.firstKept, keepFrom>8 ? keepFrom-8 : size_t{0});
        for (size_t i=first;i<keepFrom;++i)
            summary += string(i%2 ? "Assistant: " : "User: ") + excerpt(c.messages[i].content,320) + "\n";
        try {
            copyDatabase(live,tmp);
            {
                Db db(tmp);
                if (db.one("SELECT id FROM turns ORDER BY seq DESC LIMIT 1")!=c.lastTurn)
                    throw runtime_error("Conversation changed before snapshot");
                db.run("INSERT INTO snapshot VALUES(?,?,?,?)",id,timestamp,reason,c.lastTurn);
            }
            if (inspect(tmp).id != id) throw runtime_error("Snapshot verification failed");
            publish(tmp,dest);
            Db db(live);
            db.run("BEGIN IMMEDIATE");
            if (db.one("SELECT id FROM turns ORDER BY seq DESC LIMIT 1")!=c.lastTurn)
                throw runtime_error("Conversation changed during snapshot");
            db.run("INSERT INTO cuts VALUES(?,?,?,?,?,?)",id,timestamp,reason,c.lastTurn,int64_t(keepFrom),summary);
            db.run("COMMIT");
        } catch (...) {
            std::error_code ec;
            fs::remove(tmp,ec);
            throw;
        }
        c.firstKept=keepFrom;
        c.summary.swap(summary);
    }
    Conversation branch(const Snapshot &source) const {
        const auto id = guid();
        const auto stage = root/("branch-"+id);
        fs::create_directory(stage);
        const auto tmp = stage/"chat.sqlite";
        copyDatabase(source.path,tmp);
        {
            Db db(tmp);
            if (db.one("SELECT id FROM snapshot") != source.id) throw runtime_error("Snapshot mismatch");
            db.run("UPDATE chat SET parent=id,id=?,created=?,position=?,source=?",id,now(),-now(),source.id);
            db.run("DELETE FROM snapshot");
        }
        auto c = read(tmp,workspace);
        publish(stage,file(id).parent_path());
        return c;
    }
    void exportTo(const Snapshot &source, const fs::path &dest) const {
        const auto tmp = dest.parent_path()/(guid()+".tmp");
        try {
            copyDatabase(source.path,tmp);
            if (inspect(tmp).id!=source.id) throw runtime_error("Export verification failed");
            publish(tmp,dest);
        } catch (...) {
            std::error_code ec;
            fs::remove(tmp,ec);
            throw;
        }
    }
};
} // namespace helix::history
