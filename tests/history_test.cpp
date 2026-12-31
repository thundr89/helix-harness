#include "../ui/history.hpp"
#include "../ui/workspace_index.hpp"
#include <iostream>

using namespace helix;
namespace h = helix::history;
namespace w = helix::workspaces;
namespace fs = std::filesystem;
static void check(bool ok, const char *why) { if (!ok) throw std::runtime_error(why); }
template<class F> void rejects(F f) {
    try { f(); } catch (const std::exception &) { return; }
    throw std::runtime_error("expected failure");
}
int wmain(int argc, wchar_t **argv) try {
    auto root = fs::temp_directory_path()/h::guid();
    fs::create_directory(root);
    std::ofstream(root/"history",std::ios::binary) << "2\n3\nabc\n1\nx\n2\n3\nabc\n1\ny\n0\n";
    fs::create_directory(root/"history-stage-stale");
    h::Store st;
    st.open(root);
    auto chats=st.load();
    check(chats.size()==3 && chats[0].id!=chats[1].id && chats[2].messages.empty(),"legacy");
    check(fs::exists(st.root/"history.legacy"),"backup");
    fs::remove(st.root/"index.sqlite");
    auto again=st.load();
    check(again[0].id==chats[0].id && fs::exists(st.root/"index.sqlite"),"rebuild");
    h::Conversation c;
    Message q{Role::User,"Árvíz"};
    q.images.push_back({"x.png",{0,1,2,0}});
    auto rec=st.begin(c,q,"General");
    c.messages={q,{Role::Assistant,"answer"}};
    Message expanded=q;
    expanded.content="expanded skill";
    Message call{Role::Assistant,""};
    call.tool_calls.push_back({"call1","read_lines","{}"});
    SamplingParams params;
    params.seed=987654321;
    params.temperature=0.3175f;
    params.grammar_json_schema=R"({"type":"string"})";
    ModelConfig model;
    model.model_path=R"(D:\Saját mappa\model.basalt)";
    rec.capture({{Role::System,"policy"},expanded,call,{Role::Tool,"result","call1","read_lines"}},
        {{"read_lines","desc","{}"}},params,model,"basalt");
    rec.event("tool_call","{}","requested","read_lines","call1");
    rec.event("tool","result","complete","read_lines","call1");
    rec.event("attempt","","retry");
    st.finish(c,"cancelled");
    auto saved=h::read(rec.file,st.workspace);
    check(saved.question==c.question && saved.answer==c.answer && saved.lastTurn==c.lastTurn &&
          saved.messages[0].images[0].bytes==q.images[0].bytes,"roundtrip");
    st.compact(c,2,"manual");
    auto next=st.begin(c,q,"General");
    c.messages.push_back(q);
    c.messages.push_back({Role::Assistant,"second"});
    st.finish(c,"complete");
    st.compact(c,4,"automatic");
    auto snaps=st.snapshots(c);
    check(snaps.size()==2 && snaps[0].id!=snaps[1].id,"rapid snapshots");
    auto snap=snaps[0].lastTurn==rec.turn?snaps[0]:snaps[1];
    st.exportTo(snap,root/"export.sqlite");
    rejects([&]{st.exportTo(snap,root/"export.sqlite");});
    auto fork=st.branch(snap);
    check(fork.id!=c.id && fork.firstKept==0 && fork.messages.size()==2 && fork.answer==saved.answer,"branch");
    {
        h::Db d(st.file(fork.id));
        check(d.one("SELECT body FROM inputs WHERE seq=1")=="expanded skill" &&
              d.one("SELECT count(*) FROM tools")=="1" && d.one("SELECT name FROM calls")=="read_lines" &&
              d.one("SELECT state FROM turns")=="cancelled","exact inputs");
        auto request=h::replayInput(d,rec.frame);
        check(request.messages.size()==4 && request.messages[0].role==Role::System &&
              request.messages[1].content=="expanded skill" && request.messages[1].images[0].bytes==q.images[0].bytes &&
              request.messages[2].tool_calls[0].arguments_json=="{}" && request.messages[3].tool_call_id=="call1" &&
              request.tools.at(0).parameters_json_schema=="{}" && request.model.model_path==model.model_path &&
              request.sampling.seed==params.seed && request.sampling.temperature==params.temperature &&
              request.sampling.grammar_json_schema==params.grammar_json_schema && !request.sampling.basalt_grammar_json,
              "reconstructed input");
        check(d.one("SELECT group_concat(role) FROM (SELECT role FROM messages ORDER BY seq)")==
              "user,tool_call,tool,attempt,assistant","explicit order");
        d.run("UPDATE images SET data=x'00'");
    }
    rejects([&]{st.compact(fork,2,"broken");});
    check(fork.firstKept==0 && fork.summary.empty(),"failure preserves cursor");
    auto interrupted=root/"interrupted";
    fs::create_directory(interrupted);
    std::ofstream(interrupted/"history") << "2\n99\nbroken";
    h::Store retry;
    rejects([&]{retry.open(interrupted);});
    check(!fs::exists(retry.root) && fs::exists(interrupted/"history"),"failed migration unpublished");
    std::ofstream(interrupted/"history",std::ios::binary) << "2\n1\na\n1\nb\n";
    retry.open(interrupted);
    auto restored=retry.load();
    check(restored.size()==1,"recovered migration");
    auto &r=restored[0];
    auto dir=retry.file(r.id).parent_path()/"snapshots";
    std::ofstream(dir) << "blocked";
    rejects([&]{retry.compact(r,2,"write-failure");});
    check(!r.firstKept && r.summary.empty(),"write failure kept context");
    fs::remove(dir);
    retry.begin(r,q,"General");
    auto restarted=retry.load();
    { h::Db checkDb(retry.file(r.id));
    check(checkDb.one("SELECT state FROM turns ORDER BY seq DESC LIMIT 1")=="interrupted","interrupted turn"); }
    if (argc==2) {
        auto actual=root/"migration";
        fs::create_directory(actual);
        fs::copy_file(fs::path(argv[1]),actual/"history");
        h::Store migration;
        migration.open(actual);
        auto migrated=migration.load();
        auto reopened=migration.load();
        check(migrated.size()==reopened.size(),"migration changed on restart");
        for (size_t i=0;i<migrated.size();++i)
            check(migrated[i].id==reopened[i].id && migrated[i].messages.size()==reopened[i].messages.size(),
                  "migration identity");
    }
    // WS-02: cross-workspace discovery and index reads for the sidebar.
    {
        auto storage=root/"ws-storage";
        auto projA=root/"projA", projB=root/"projB";
        fs::create_directories(storage/"workspaces"/"0");
        fs::create_directories(storage/"workspaces"/"1");
        fs::create_directory(projA);
        fs::create_directory(projB);
        auto writeRoot=[](const fs::path &file, const fs::path &p) {
            auto name=p.u8string();
            std::ofstream out(file,std::ios::binary);
            out.write(reinterpret_cast<const char *>(name.data()),name.size());
        };
        writeRoot(storage/"workspaces"/"0"/"root.txt",projA);
        writeRoot(storage/"workspaces"/"1"/"root.txt",projB);
        // The Helix home keeps its history directly in the storage folder.
        h::Store homeStore;
        homeStore.open(storage);
        h::Store storeA, storeB;
        storeA.open(storage/"workspaces"/"0");
        storeB.open(storage/"workspaces"/"1");
        h::Conversation c1;
        storeA.begin(c1,Message{Role::User,"First"},"General");
        c1.messages={Message{Role::User,"First"},{Role::Assistant,"done"}};
        storeA.finish(c1,"complete");
        auto idA=storeA.load()[0].id;
        h::Conversation d1, d2;
        storeB.begin(d1,Message{Role::User,"Árvíz"},"General");
        d1.messages={Message{Role::User,"Árvíz"},{Role::Assistant,"x"}};
        storeB.finish(d1,"complete");
        storeB.begin(d2,Message{Role::User,"Second"},"General");
        d2.messages={Message{Role::User,"Second"},{Role::Assistant,"y"}};
        storeB.finish(d2,"complete");
        auto loadedB=storeB.load();
        check(loadedB.size()==2,"two chats");
        auto found=w::list(storage,root);
        check(found.size()==3 && found[0].root==root && found[0].history==storage &&
              found[1].root==projA && found[2].root==projB,"workspace list");
        auto rowsA=w::readIndex(storeA.root.parent_path());
        check(rowsA.size()==1 && rowsA[0].id==idA && rowsA[0].title=="First" && rowsA[0].modified>0,"index read");
        auto rowsB=w::readIndex(storeB.root.parent_path());
        check(rowsB.size()==2,"index rows before fallback");
        // Missing or damaged index degrades to the conversation-folder scan.
        fs::remove(storeB.root/"index.sqlite");
        auto fallback=w::readIndex(storeB.root.parent_path());
        bool first=false, second=false, idsOk=true;
        for (auto &row : fallback) {
            if (row.title=="Árvíz") first=true;
            else if (row.title=="Second") second=true;
            idsOk &= row.id==loadedB[0].id || row.id==loadedB[1].id;
        }
        check(fallback.size()==2 && first && second && idsOk,"fallback scan");
        // A vanished root folder keeps its chats listed; the sidebar marks it.
        fs::remove_all(projB);
        auto vanished=w::list(storage,root);
        check(vanished.size()==3 && vanished[2].root==projB && !fs::exists(projB),"missing root still listed");
        check(w::readIndex(storeB.root.parent_path()).size()==2,"missing root keeps index");
        // Slots without a usable root.txt are ignored.
        fs::create_directory(storage/"workspaces"/"9");
        writeRoot(storage/"workspaces"/"9"/"root.txt","relative/junk");
        fs::create_directory(storage/"workspaces"/"10");
        check(w::list(storage,root).size()==3,"junk slots skipped");
        check(w::excerpt("árgú",2)=="á","utf-8 safe cut");
    }
    std::cout << "History tests passed\n";
    fs::remove_all(root);
} catch(const std::exception &e) {
    std::cerr << e.what() << "\n";
    return 1;
}
