// TOOL-04: git_change - stage, unstage, commit, branch creation.
//
// Exercises the libgit2-only write side on fixture repositories: approval
// preview content, per-op semantics (directory expansion, deletion staging,
// unstage restore, commit snapshot capture), guard interactions (in-progress
// state, index conflicts, non-repo workspace), argument/path safety,
// cancellation and deadlines, and preservation of unrelated staged work
// across failing operations.
//
// Note: the "identity not configured" error path is not asserted - whether a
// global git config exists on the test machine is environment-dependent, and
// this vendored libgit2 has no GIT_CONFIG_GLOBAL override.

#include "helix/git_tools.hpp"
#include "helix/guardrails.hpp"
#include "helix/tool_schema.hpp"

#include <git2.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace helix;

namespace {

void write_file(const fs::path& p, const std::string& bytes) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        std::cerr << "write_file: failed to open output file\n";
        return;
    }
    ofs.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

std::string last_git_error() {
    const git_error* e = git_error_last();
    return (e != nullptr && e->message != nullptr) ? std::string(e->message) : std::string("(none)");
}

std::string hex(const git_oid& id) {
    char buf[GIT_OID_HEXSZ + 1];
    git_oid_tostr(buf, sizeof(buf), &id);
    return buf;
}

// One-shot repository accessors for assertions; each opens NO_SEARCH at the
// workspace root and closes everything before returning.

std::string index_oid(const fs::path& root, const std::string& path) {
    git_repository* repo = nullptr;
    if (git_repository_open_ext(&repo, root.string().c_str(), GIT_REPOSITORY_OPEN_NO_SEARCH, nullptr) < 0)
        return {};
    std::string out;
    git_index* index = nullptr;
    if (git_repository_index(&index, repo) == 0) {
        size_t at = 0;
        if (git_index_find(&at, index, path.c_str()) == 0) {
            const git_index_entry* e = git_index_get_byindex(index, at);
            if (e != nullptr) out = hex(e->id);
        }
        git_index_free(index);
    }
    git_repository_free(repo);
    return out;
}

// Resolve `rev` to a commit and return its oid (hex40); empty on failure.
std::string commit_at(const fs::path& root, const std::string& rev) {
    git_repository* repo = nullptr;
    if (git_repository_open_ext(&repo, root.string().c_str(), GIT_REPOSITORY_OPEN_NO_SEARCH, nullptr) < 0)
        return {};
    std::string out;
    git_object* obj = nullptr;
    if (git_revparse_single(&obj, repo, rev.c_str()) == 0) {
        git_object* peeled = nullptr;
        if (git_object_peel(&peeled, obj, GIT_OBJECT_COMMIT) == 0) {
            out = hex(*git_object_id(peeled));
            git_object_free(peeled);
        }
        git_object_free(obj);
    }
    git_repository_free(repo);
    return out;
}

std::string head_oid(const fs::path& root) { return commit_at(root, "HEAD"); }

std::string ref_oid(const fs::path& root, const std::string& refname) {
    git_repository* repo = nullptr;
    if (git_repository_open_ext(&repo, root.string().c_str(), GIT_REPOSITORY_OPEN_NO_SEARCH, nullptr) < 0)
        return {};
    std::string out;
    git_reference* ref = nullptr;
    if (git_reference_lookup(&ref, repo, refname.c_str()) == 0) {
        const git_oid* target = git_reference_target(ref);
        if (target != nullptr) out = hex(*target);
        git_reference_free(ref);
    }
    git_repository_free(repo);
    return out;
}

std::string blob_content_at(const fs::path& root, const std::string& rev, const std::string& path) {
    git_repository* repo = nullptr;
    if (git_repository_open_ext(&repo, root.string().c_str(), GIT_REPOSITORY_OPEN_NO_SEARCH, nullptr) < 0)
        return {};
    std::string out;
    git_object* obj = nullptr;
    if (git_revparse_single(&obj, repo, rev.c_str()) == 0) {
        git_object* peeled = nullptr;
        if (git_object_peel(&peeled, obj, GIT_OBJECT_COMMIT) == 0) {
            git_commit* commit = nullptr;
            if (git_commit_lookup(&commit, repo, git_object_id(peeled)) == 0) {
                git_tree* tree = nullptr;
                if (git_commit_tree(&tree, commit) == 0) {
                    git_tree_entry* te = nullptr;
                    if (git_tree_entry_bypath(&te, tree, path.c_str()) == 0) {
                        git_blob* blob = nullptr;
                        if (git_blob_lookup(&blob, repo, git_tree_entry_id(te)) == 0) {
                            out.assign(static_cast<const char*>(git_blob_rawcontent(blob)),
                                       static_cast<size_t>(git_blob_rawsize(blob)));
                            git_blob_free(blob);
                        }
                        git_tree_entry_free(te);
                    }
                    git_tree_free(tree);
                }
                git_commit_free(commit);
            }
            git_object_free(peeled);
        }
        git_object_free(obj);
    }
    git_repository_free(repo);
    return out;
}

std::string head_message(const fs::path& root) {
    git_repository* repo = nullptr;
    if (git_repository_open_ext(&repo, root.string().c_str(), GIT_REPOSITORY_OPEN_NO_SEARCH, nullptr) < 0)
        return {};
    std::string out;
    git_object* obj = nullptr;
    if (git_revparse_single(&obj, repo, "HEAD") == 0) {
        git_object* peeled = nullptr;
        if (git_object_peel(&peeled, obj, GIT_OBJECT_COMMIT) == 0) {
            git_commit* commit = nullptr;
            if (git_commit_lookup(&commit, repo, git_object_id(peeled)) == 0) {
                const char* msg = git_commit_message(commit);
                if (msg != nullptr) out = msg;
                git_commit_free(commit);
            }
            git_object_free(peeled);
        }
        git_object_free(obj);
    }
    git_repository_free(repo);
    return out;
}

struct Fixture {
    fs::path root;
    std::string branch;
    std::string commit1;  // hex40
    std::string commit2;  // hex40, HEAD
    std::string tracked_head_oid;  // index/blob oid of tracked.txt at HEAD

    ~Fixture() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
};

bool build_fixture(Fixture& fx, std::string& err) {
    fx.root = fs::temp_directory_path() /
        ("helix-git-change-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    if (!fs::create_directories(fx.root / "docs", ec) || !fs::create_directories(fx.root / "extra", ec)) {
        err = "cannot create fixture directories";
        return false;
    }

    git_repository* repo = nullptr;
    const int irc = git_repository_init(&repo, fx.root.string().c_str(), false);
    if (irc < 0) {
        err = "git_repository_init failed";
        return false;
    }

    // Identity for GitChangeTools' git_signature_default(): write the local
    // config on disk before the tool ever opens the repository.
    git_config* cfg = nullptr;
    const std::string cfg_path = (fx.root / ".git" / "config").string();
    if (git_config_open_ondisk(&cfg, cfg_path.c_str()) < 0 ||
        git_config_set_string(cfg, "user.name", "HELIX Fixture") < 0 ||
        git_config_set_string(cfg, "user.email", "fixture@example.test") < 0) {
        err = "cannot write fixture identity";
        git_repository_free(repo);
        return false;
    }
    git_config_free(cfg);

    // Deterministic branch name from the symbolic HEAD.
    git_reference* head_sym = nullptr;
    if (git_reference_lookup(&head_sym, repo, "HEAD") < 0 ||
        git_reference_type(head_sym) != GIT_REFERENCE_SYMBOLIC) {
        err = "HEAD is not symbolic after init";
        git_reference_free(head_sym);
        git_repository_free(repo);
        return false;
    }
    const char* target = git_reference_symbolic_target(head_sym);
    const std::string t = target != nullptr ? target : "";
    fx.branch = t.starts_with("refs/heads/") ? t.substr(11) : "master";
    git_reference_free(head_sym);

    const std::string branch_ref = "refs/heads/" + fx.branch;

    // --- commit 1: tracked.txt v1, docs/keep.txt, extra/one.txt, extra/two.txt ---
    write_file(fx.root / "tracked.txt", "v1\n");
    write_file(fx.root / "docs" / "keep.txt", "keep v1\n");
    write_file(fx.root / "extra" / "one.txt", "one v1\n");
    write_file(fx.root / "extra" / "two.txt", "two v1\n");

    git_index* index = nullptr;
    if (git_repository_index(&index, repo) < 0 || git_index_add_all(index, nullptr, GIT_INDEX_ADD_DEFAULT, nullptr, nullptr) < 0 ||
        git_index_write(index) < 0) {
        err = "index setup failed";
        git_index_free(index);
        git_repository_free(repo);
        return false;
    }

    git_signature* sig1 = nullptr;
    git_signature* sig2 = nullptr;
    if (git_signature_new(&sig1, "HELIX Fixture", "fixture@example.test", 1700000000, 0) < 0 ||
        git_signature_new(&sig2, "HELIX Fixture", "fixture@example.test", 1700000100, 0) < 0) {
        err = "signature setup failed";
        git_signature_free(sig1);
        git_signature_free(sig2);
        git_index_free(index);
        git_repository_free(repo);
        return false;
    }

    git_oid id1;
    git_tree* tree = nullptr;
    git_oid tree_oid;
    if (git_index_write_tree(&tree_oid, index) < 0 || git_tree_lookup(&tree, repo, &tree_oid) < 0 ||
        git_commit_create_v(&id1, repo, branch_ref.c_str(), sig1, sig1, nullptr,
                            "initial fixture", tree, 0, nullptr) < 0) {
        err = "commit 1 failed";
        git_tree_free(tree);
        git_signature_free(sig1);
        git_signature_free(sig2);
        git_index_free(index);
        git_repository_free(repo);
        return false;
    }
    git_tree_free(tree);
    fx.commit1 = hex(id1);

    // --- commit 2: tracked.txt -> v2 (parent: commit 1) ---
    write_file(fx.root / "tracked.txt", "v2\n");
    if (git_index_add_bypath(index, "tracked.txt") < 0 || git_index_write(index) < 0) {
        err = "commit 2 index failed";
        git_signature_free(sig1);
        git_signature_free(sig2);
        git_index_free(index);
        git_repository_free(repo);
        return false;
    }
    git_oid id2;
    if (git_index_write_tree(&tree_oid, index) < 0 || git_tree_lookup(&tree, repo, &tree_oid) < 0 ||
        git_commit_create_v(&id2, repo, branch_ref.c_str(), sig2, sig2, nullptr,
                            "second fixture", tree, 1, &id1) < 0) {
        err = "commit 2 failed";
        git_tree_free(tree);
        git_signature_free(sig1);
        git_signature_free(sig2);
        git_index_free(index);
        git_repository_free(repo);
        return false;
    }
    git_tree_free(tree);
    fx.commit2 = hex(id2);
    fx.tracked_head_oid = index_oid(fx.root, "tracked.txt");

    git_signature_free(sig1);
    git_signature_free(sig2);
    git_index_free(index);
    git_repository_free(repo);
    return true;
}

// PART2_MARKER

}  // namespace

int main() {
    int passed = 0, failed = 0;
    auto check = [&](bool ok, const char* label) {
        if (ok)
            ++passed;
        else {
            ++failed;
            std::cerr << "FAIL " << label << "\n";
        }
    };

    if (git_libgit2_init() < 0) {
        std::cerr << "libgit2 init failed\n";
        return 2;
    }

    Fixture fx;
    std::string err;
    if (!build_fixture(fx, err)) {
        std::cerr << "fixture: " << err << " [" << last_git_error() << "]\n";
        git_libgit2_shutdown();
        return 2;
    }

    GitChangeTools tools(fx.root);
    int call_seq = 0;
    auto run = [&](const std::string& json, const std::string& expect, const char* label,
                   const std::atomic<bool>* cancel = nullptr,
                   std::chrono::steady_clock::time_point deadline =
                       std::chrono::steady_clock::time_point::max()) {
        JsonValue args;
        std::string jerr;
        parse_json_strict(json, args, jerr);
        const ToolOutput out = tools.execute({"gc" + std::to_string(++call_seq), "git_change", json},
                                             args, 400, cancel, deadline);
        check(!out.ok && out.content.find(expect) != std::string::npos, label);
    };
    auto run_ok = [&](const std::string& json, const std::string& expect, const char* label) {
        JsonValue args;
        std::string jerr;
        parse_json_strict(json, args, jerr);
        const ToolOutput out = tools.execute({"gc" + std::to_string(++call_seq), "git_change", json},
                                             args, 400);
        check(out.ok && out.content.find(expect) != std::string::npos, label);
        return out;
    };
    auto pv = [&](const std::string& json) {
        JsonValue args;
        std::string jerr;
        parse_json_strict(json, args, jerr);
        return GitChangeTools::preview(fx.root, args);
    };
    auto pv_err = [&](const std::string& json, const std::string& expect, const char* label) {
        const auto p = pv(json);
        check(!p.ok && p.error.find(expect) != std::string::npos, label);
    };
    auto pv_ok = [&](const std::string& json, const std::string& expect, const char* label) {
        const auto p = pv(json);
        check(p.ok && p.text.find(expect) != std::string::npos, label);
        return p;
    };

    // --- A: schema and policy table carry git_change ---
    {
        const auto specs = builtin_helix_tools();
        const ToolSpec* spec = nullptr;
        for (const auto& s : specs)
            if (s.name == "git_change") spec = &s;
        check(spec != nullptr, "schema: git_change registered");
        if (spec != nullptr) {
            const ParamSpec* op_param = nullptr;
            const ParamSpec* paths = nullptr;
            const ParamSpec* message = nullptr;
            const ParamSpec* branch = nullptr;
            const ParamSpec* rev = nullptr;
            for (const auto& p : spec->params) {
                if (p.name == "operation") op_param = &p;
                else if (p.name == "paths") paths = &p;
                else if (p.name == "message") message = &p;
                else if (p.name == "branch") branch = &p;
                else if (p.name == "rev") rev = &p;
            }
            check(op_param != nullptr && op_param->required &&
                  op_param->enum_values.size() == 4,
                  "schema: operation enum has four values");
            check(paths != nullptr && message != nullptr && branch != nullptr && rev != nullptr,
                  "schema: paths/message/branch/rev declared");
            check(spec->output_token_limit > 0, "schema: output limit set");
        }
        bool pol_write = false, pol_readonly = false;
        for (const auto& p : guardrails::effective_policy(true))
            if (std::string(p.tool) == "git_change") {
                pol_write = (p.access == guardrails::Access::Approval);
                pol_readonly = (std::string(p.network).find("no network") != std::string::npos);
            }
        check(pol_write && pol_readonly, "policy: git_change requires approval, no network");
        bool disabled = false;
        for (const auto& p : guardrails::effective_policy(false))
            if (std::string(p.tool) == "git_change") disabled = (p.access == guardrails::Access::Disabled);
        check(disabled, "policy: git_change disabled in read-only workspace");
    }

    // --- B: validation errors (execute and preview agree, nothing mutates) ---
    const std::string idx_before = index_oid(fx.root, "tracked.txt");
    const std::string head_before = head_oid(fx.root);
    {
        run("{}", "invalid or missing operation", "execute missing operation");
        run(R"({"operation":"push"})", "invalid or missing operation", "execute unknown operation");
        run(R"({"operation":"stage"})", "stage/unstage requires a non-empty paths string",
            "execute stage without paths");
        run(R"({"operation":"stage","paths":""})", "stage/unstage requires at least one path",
            "execute stage with empty paths");
        run(R"({"operation":"commit","message":"x","paths":"a.txt"})",
            "paths applies to stage/unstage only", "execute commit with stray paths");
        run(R"({"operation":"commit"})", "commit requires a message string",
            "execute commit without message");
        run(R"({"operation":"commit","message":"   \n "})", "commit message must not be empty",
            "execute commit with blank message");
        run(R"({"operation":"stage","paths":"a.txt","message":"x"})",
            "message applies to commit only", "execute stage with stray message");
        run(R"({"operation":"branch","branch":"x","message":"y"})",
            "message applies to commit only", "execute branch with stray message");
        run(R"({"operation":"stage","paths":"a.txt","rev":"HEAD"})",
            "rev applies to the branch operation only", "execute stage with stray rev");
        run(R"({"operation":"branch","branch":"bad..name"})", "invalid branch name",
            "execute branch with dot-dot");
        run(R"({"operation":"branch","branch":"-x"})", "invalid branch name",
            "execute branch starting with dash");
        run(R"({"operation":"branch","branch":"a b"})", "invalid branch name",
            "execute branch with space");
        run(R"({"operation":"branch","branch":"refs/heads/x"})", "invalid branch name",
            "execute branch with refs/ prefix");
        run(R"({"operation":"branch","branch":"feature/"})", "invalid branch name",
            "execute branch ending with slash");
        run(R"({"operation":"branch","branch":"x.lock"})", "invalid branch name",
            "execute branch ending with .lock");
        run(R"({"operation":"branch","branch":"x","rev":"--upload-pack=evil"})",
            "unsafe revision specifier", "execute branch with unsafe rev");
        run(R"({"operation":"stage","paths":"../escape"})",
            "path must stay inside the workspace and away from .git", "execute stage path escape");
        run(R"({"operation":"stage","paths":"docs/../../outside"})",
            "path must stay inside the workspace and away from .git", "execute stage path sneaks out");
        run(R"({"operation":"stage","paths":"C:/Windows"})", "path must be workspace-relative",
            "execute stage absolute path");
        run(R"({"operation":"stage","paths":".git/config"})",
            "path must stay inside the workspace and away from .git", "execute stage into .git");
        run(R"({"operation":"stage","paths":"-weird"})", "path must not start with '-'",
            "execute stage path starting with dash");

        // The same rejections come out of the preview, so approval never sees a
        // request the executor would refuse.
        pv_err("{}", "invalid or missing operation", "preview missing operation");
        pv_err(R"({"operation":"stage","paths":"../escape"})",
               "path must stay inside the workspace and away from .git", "preview path escape");
        pv_err(R"({"operation":"commit","message":"x"})", "nothing staged", "preview commit nothing staged");
        pv_err(R"({"operation":"unstage","paths":"tracked.txt"})",
               "nothing is staged for the requested paths", "preview unstage nothing staged");
    }
    check(index_oid(fx.root, "tracked.txt") == idx_before && head_oid(fx.root) == head_before,
          "validation changed nothing");

    // Read a worktree file verbatim (assertions that writes stayed local).
    auto read_wt = [&](const fs::path& p) {
        std::ifstream ifs(p, std::ios::binary);
        std::string out;
        char buf[256];
        while (ifs.read(buf, sizeof(buf)) || ifs.gcount() > 0)
            out.append(buf, static_cast<size_t>(ifs.gcount()));
        return out;
    };

    std::string commit3, commit4;  // filled by the commit tests below

    // --- C: stage/unstage roundtrip; the worktree is never touched ---
    {
        write_file(fx.root / "tracked.txt", "v3\n");
        pv_ok(R"({"operation":"stage","paths":"tracked.txt"})", "modified file -> staged",
              "preview stage modified");
        const ToolOutput st = run_ok(R"({"operation":"stage","paths":"tracked.txt"})",
                                     "staged 1 path(s)", "execute stage modified");
        check(st.content.find("modified file -> staged") != std::string::npos,
              "stage result names the change");
        check(!index_oid(fx.root, "tracked.txt").empty() &&
              index_oid(fx.root, "tracked.txt") != fx.tracked_head_oid,
              "stage recorded the new blob in the index");
        check(read_wt(fx.root / "tracked.txt") == "v3\n", "stage left the worktree alone");

        pv_ok(R"({"operation":"unstage","paths":"tracked.txt"})", "restored to the HEAD version",
              "preview unstage modified");
        const ToolOutput us = run_ok(R"({"operation":"unstage","paths":"tracked.txt"})",
                                     "unstaged 1 entr", "execute unstage modified");
        check(index_oid(fx.root, "tracked.txt") == fx.tracked_head_oid,
              "unstage restored the HEAD blob in the index");
        check(read_wt(fx.root / "tracked.txt") == "v3\n", "unstage left the worktree alone");
    }

    // --- D: directory expansion + unrelated staged work survives failures ---
    {
        const std::string oid_one = index_oid(fx.root, "extra/one.txt");  // HEAD's blob
        write_file(fx.root / "extra" / "three.txt", "three v1\n");
        const auto pd = pv(R"({"operation":"stage","paths":"extra"})");
        check(pd.ok && pd.text.find("extra/three.txt: new file -> staged") != std::string::npos &&
              pd.text.find("no-op") != std::string::npos,
              "preview expands directories and flags no-ops");
        const ToolOutput ds = run_ok(R"({"operation":"stage","paths":"extra"})",
                                     "staged 1 path(s)", "execute directory stage");
        check(ds.content.find("extra/one.txt") == std::string::npos,
              "unchanged directory members were not re-staged");
        check(!index_oid(fx.root, "extra/three.txt").empty(),
              "directory stage indexed the new file");

        // One unrelated change gets staged, then a failing op must not touch it.
        write_file(fx.root / "extra" / "one.txt", "one v2\n");
        run_ok(R"({"operation":"stage","paths":"extra/one.txt"})", "staged 1 path(s)",
               "execute stage modified member");
        const std::string oid_one_staged = index_oid(fx.root, "extra/one.txt");
        check(!oid_one_staged.empty() && oid_one_staged != oid_one,
              "one.txt now differs from HEAD in the index");
        run(R"({"operation":"stage","paths":"definitely_missing.txt"})",
            "is not tracked and does not exist", "execute untracked missing path fails");
        check(index_oid(fx.root, "extra/one.txt") == oid_one_staged &&
              !index_oid(fx.root, "extra/three.txt").empty(),
            "unrelated staged work survived the failed operation");

        run_ok(R"({"operation":"unstage","paths":"extra/one.txt"})", "restored to the HEAD version",
               "execute unstage modified member");
        check(index_oid(fx.root, "extra/one.txt") == oid_one,
              "unstage restored one.txt to the HEAD blob");
        check(!index_oid(fx.root, "extra/three.txt").empty(),
              "unstage of one.txt left three.txt staged");
        run_ok(R"({"operation":"unstage","paths":"extra/three.txt"})",
               "removed from the index (untracked again)", "execute unstage new file");
        check(index_oid(fx.root, "extra/three.txt").empty(),
              "unstage dropped the new file from the index");
    }

    // --- F: commit refuses an empty index, then records a staged change ---
    {
        // The index matches HEAD again after D's cleanup.
        pv_err(R"({"operation":"commit","message":"x"})", "nothing staged",
               "preview commit nothing staged");
        run(R"({"operation":"commit","message":"nothing here"})",
            "nothing staged (the index matches HEAD)", "execute commit nothing staged");

        run_ok(R"({"operation":"stage","paths":"tracked.txt"})", "staged 1 path(s)",
               "execute stage before commit");
        const auto pc = pv(R"({"operation":"commit","message":"record v3\nBody line."})");
        check(pc.ok && pc.text.find("M tracked.txt") != std::string::npos &&
              pc.text.find("message subject: \"record v3\"") != std::string::npos &&
              pc.text.find("(2 line(s))") != std::string::npos,
              "preview commit lists deltas and subject");
        const ToolOutput co = run_ok(R"({"operation":"commit","message":"record v3\nBody line."})",
                                     "created commit", "execute commit");
        check(co.content.find("on '" + fx.branch + "'") != std::string::npos,
              "commit result names the branch");
        commit3 = commit_at(fx.root, "HEAD");
        check(!commit3.empty() && commit3 != fx.commit2, "HEAD moved to the new commit");
        check(head_message(fx.root).find("record v3") == 0, "commit message recorded");
        check(commit_at(fx.root, "HEAD^") == fx.commit2, "new commit parents the old HEAD");
        check(blob_content_at(fx.root, "HEAD", "tracked.txt") == "v3\n",
              "commit recorded the staged blob");
    }

    // --- Concurrent change: the commit captures the staged snapshot, not the
    // newer worktree edit that landed after staging. ---
    {
        write_file(fx.root / "tracked.txt", "v4\n");
        run_ok(R"({"operation":"stage","paths":"tracked.txt"})", "staged 1 path(s)",
               "execute stage v4");
        write_file(fx.root / "tracked.txt", "v5\n");  // worktree moves on
        run_ok(R"({"operation":"commit","message":"snapshot v4"})", "created commit",
               "execute commit after worktree moved on");
        check(blob_content_at(fx.root, "HEAD", "tracked.txt") == "v4\n",
              "commit captured the staged snapshot");
        check(read_wt(fx.root / "tracked.txt") == "v5\n", "worktree kept the newer edit");
        commit4 = commit_at(fx.root, "HEAD");
    }

    // --- Deletion staging: a tracked file gone from the worktree ---
    {
        std::error_code ec;
        fs::remove(fx.root / "docs" / "keep.txt", ec);
        check(!ec, "fixture deletion succeeded");
        pv_ok(R"({"operation":"stage","paths":"docs/keep.txt"})", "deleted file -> removal staged",
              "preview staged deletion");
        run_ok(R"({"operation":"stage","paths":"docs/keep.txt"})", "removal staged",
               "execute staged deletion");
        check(index_oid(fx.root, "docs/keep.txt").empty(),
              "staged deletion removed the index entry");
        run_ok(R"({"operation":"commit","message":"remove docs/keep.txt"})", "created commit",
               "execute commit of the deletion");
        check(blob_content_at(fx.root, "HEAD", "docs/keep.txt").empty(),
              "committed tree no longer contains the file");
    }

    // --- I: branch creation only ever creates; HEAD never moves ---
    {
        const std::string head_now = head_oid(fx.root);  // commit4
        const auto pb = pv(R"({"operation":"branch","branch":"feature/x"})");
        check(pb.ok && pb.text.find("create branch 'feature/x' at") != std::string::npos &&
              pb.text.find("HEAD stays on '" + fx.branch + "'") != std::string::npos,
              "preview branch creation promises HEAD stays put");
        const ToolOutput bc = run_ok(R"({"operation":"branch","branch":"feature/x"})",
                                     "created branch 'feature/x'", "execute branch creation");
        check(bc.content.find("no checkout was performed") != std::string::npos,
              "branch result confirms no checkout");
        check(ref_oid(fx.root, "refs/heads/feature/x") == head_now,
              "new branch points at HEAD");
        check(head_oid(fx.root) == head_now, "HEAD did not move");
        run(R"({"operation":"branch","branch":"feature/x"})",
            "already exists; this tool never moves or deletes refs",
            "execute duplicate branch refused");
        const std::string parent = commit_at(fx.root, "HEAD^");  // captured before the branch exists
        run_ok(R"({"operation":"branch","branch":"hotfix","rev":"HEAD^"})",
               "created branch 'hotfix'", "execute branch from parent revision");
        check(!parent.empty() && ref_oid(fx.root, "refs/heads/hotfix") == parent,
              "hotfix points at the earlier commit");
        check(head_oid(fx.root) == head_now, "HEAD still did not move");
    }

    // --- J: an in-progress operation blocks every index write ---
    {
        write_file(fx.root / ".git" / "MERGE_HEAD", commit3 + "\n");
        run(R"({"operation":"stage","paths":"extra/one.txt"})",
            "a Git operation is in progress", "execute during in-progress state");
        const auto pm = pv(R"({"operation":"stage","paths":"extra/one.txt"})");
        check(!pm.ok && pm.error.find("a Git operation is in progress") != std::string::npos,
              "preview during in-progress state");
        std::error_code ec;
        fs::remove(fx.root / ".git" / "MERGE_HEAD", ec);
        check(!ec, "merge marker removed");
    }

    // --- K: cancellation and deadlines leave the repository untouched ---
    {
        std::atomic<bool> cancel{true};
        run(R"({"operation":"stage","paths":"extra/three.txt"})", "cancelled",
            "execute cancelled before any write", &cancel);
        check(index_oid(fx.root, "extra/three.txt").empty(), "cancelled stage wrote nothing");
        run(R"({"operation":"stage","paths":"extra/three.txt"})", "deadline reached",
            "execute with expired deadline", nullptr,
            std::chrono::steady_clock::now() - std::chrono::seconds(1));
        check(index_oid(fx.root, "extra/three.txt").empty(),
              "expired deadline wrote nothing");
    }

    // --- L: unresolved index conflicts block index operations ---
    {
        git_repository* repo = nullptr;
        bool setup = git_repository_open_ext(&repo, fx.root.string().c_str(),
                                             GIT_REPOSITORY_OPEN_NO_SEARCH, nullptr) == 0;
        git_index* index = nullptr;
        setup = setup && git_repository_index(&index, repo) == 0;
        git_oid anc{}, our{}, their{};
        setup = setup && git_blob_create_from_buffer(&anc, repo, "ancestor side\n", 14) == 0 &&
                  git_blob_create_from_buffer(&our, repo, "our side\n", 9) == 0 &&
                  git_blob_create_from_buffer(&their, repo, "their side\n", 11) == 0;
        git_index_entry a{}, o{}, t{};
        a.path = "conflicted.txt"; a.mode = GIT_FILEMODE_BLOB; a.id = anc;
        o.path = "conflicted.txt"; o.mode = GIT_FILEMODE_BLOB; o.id = our;
        t.path = "conflicted.txt"; t.mode = GIT_FILEMODE_BLOB; t.id = their;
        setup = setup && git_index_conflict_add(index, &a, &o, &t) == 0 &&
                  git_index_write(index) == 0;
        check(setup, "conflict fixture installed");
        if (setup) {
            run(R"({"operation":"stage","paths":"extra/one.txt"})",
                "resolve them first", "execute blocked by index conflict");
            const auto pc2 = pv(R"({"operation":"stage","paths":"extra/one.txt"})");
            check(!pc2.ok && pc2.error.find("resolve them first") != std::string::npos,
                  "preview blocked by index conflict");
            // Resolving the conflict restores normal operation.
            setup = git_index_conflict_remove(index, "conflicted.txt") == 0 &&
                    git_index_write(index) == 0;
            check(setup, "conflict resolved");
            if (setup)
                run_ok(R"({"operation":"stage","paths":"extra/one.txt"})", "staged 1 path(s)",
                       "execute works again after conflict resolution");
        }
        git_index_free(index);
        git_repository_free(repo);
    }

    // --- M: an unborn branch produces a proper root commit ---
    {
        const fs::path root2 = fs::temp_directory_path() /
            ("helix-git-change-unborn-" +
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::error_code ec;
        fs::create_directories(root2, ec);
        {
            GitChangeTools tools2(root2);
            git_repository* repo = nullptr;
            bool ok = git_repository_init(&repo, root2.string().c_str(), false) == 0;
            git_config* cfg = nullptr;
            ok = ok && git_config_open_ondisk(&cfg, (root2 / ".git" / "config").string().c_str()) == 0 &&
                 git_config_set_string(cfg, "user.name", "HELIX Fixture") == 0 &&
                 git_config_set_string(cfg, "user.email", "fixture@example.test") == 0;
            git_config_free(cfg);
            std::string branch2;
            git_reference* head_sym = nullptr;
            if (git_reference_lookup(&head_sym, repo, "HEAD") == 0 &&
                git_reference_type(head_sym) == GIT_REFERENCE_SYMBOLIC) {
                const char* tgt = git_reference_symbolic_target(head_sym);
                const std::string t = tgt != nullptr ? tgt : "";
                branch2 = t.starts_with("refs/heads/") ? t.substr(11) : "";
            }
            git_reference_free(head_sym);
            write_file(root2 / "a.txt", "root candidate\n");
            git_repository_free(repo);

            JsonValue args;
            std::string jerr;
            // Nothing staged yet: preview and execute both refuse.
            parse_json_strict(R"({"operation":"commit","message":"root"})", args, jerr);
            const auto pu = GitChangeTools::preview(root2, args);
            check(!pu.ok && pu.error.find("nothing staged") != std::string::npos,
                  "preview commit on unborn branch, nothing staged");
            const ToolOutput cu = tools2.execute({"gu1", "git_change",
                                                  R"({"operation":"commit","message":"root"})"},
                                                 args, 400);
            check(!cu.ok && cu.content.find("nothing staged") != std::string::npos,
                  "execute commit on unborn branch, nothing staged");
            // While unborn, HEAD cannot be resolved for a branch point.
            parse_json_strict(R"({"operation":"branch","branch":"tmp"})", args, jerr);
            const auto pbr = GitChangeTools::preview(root2, args);
            check(!pbr.ok && pbr.error.find("cannot resolve") != std::string::npos,
                  "preview branch on unborn branch cannot resolve HEAD");

            // Stage, then the preview names the unborn branch.
            parse_json_strict(R"({"operation":"stage","paths":"a.txt"})", args, jerr);
            const ToolOutput st2 = tools2.execute({"gu2", "git_change",
                                                   R"({"operation":"stage","paths":"a.txt"})"},
                                                  args, 400);
            check(st2.ok && st2.content.find("staged 1 path(s)") != std::string::npos,
                  "execute stage on unborn branch");
            parse_json_strict(R"({"operation":"commit","message":"root commit"})", args, jerr);
            const auto pcu = GitChangeTools::preview(root2, args);
            check(pcu.ok && pcu.text.find("unborn branch") != std::string::npos,
                  "preview commit names the unborn branch");

            const ToolOutput cr = tools2.execute({"gu3", "git_change",
                                                  R"({"operation":"commit","message":"root commit"})"},
                                                 args, 400);
            check(cr.ok && cr.content.find("created commit") != std::string::npos,
                  "execute root commit");
            const std::string root_oid = head_oid(root2);
            check(!root_oid.empty(), "unborn HEAD now points at the root commit");
            check(head_message(root2).find("root commit") == 0, "root commit message recorded");
            check(!branch2.empty() && ref_oid(root2, "refs/heads/" + branch2) == root_oid,
                  "the checked-out branch advanced to the root commit");
            // Zero parents: it really is a root commit.
            bool no_parents = false;
            git_repository* repo2 = nullptr;
            if (git_repository_open_ext(&repo2, root2.string().c_str(),
                                        GIT_REPOSITORY_OPEN_NO_SEARCH, nullptr) == 0) {
                git_object* obj = nullptr;
                if (git_revparse_single(&obj, repo2, "HEAD") == 0) {
                    git_object* peeled = nullptr;
                    if (git_object_peel(&peeled, obj, GIT_OBJECT_COMMIT) == 0) {
                        git_commit* c = nullptr;
                        if (git_commit_lookup(&c, repo2, git_object_id(peeled)) == 0) {
                            no_parents = (git_commit_parentcount(c) == 0);
                            git_commit_free(c);
                        }
                        git_object_free(peeled);
                    }
                    git_object_free(obj);
                }
                git_repository_free(repo2);
            }
            check(no_parents, "root commit has zero parents");
        }
        fs::remove_all(root2, ec);
    }

    // --- N: workspaces that are not repository roots are refused ---
    {
        const fs::path plain = fs::temp_directory_path() /
            ("helix-git-change-plain-" +
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::error_code ec;
        fs::create_directories(plain, ec);
        GitChangeTools tools_plain(plain);
        JsonValue args;
        std::string jerr;
        parse_json_strict(R"({"operation":"stage","paths":"a.txt"})", args, jerr);
        const ToolOutput out = tools_plain.execute({"gcp", "git_change",
                                                    R"({"operation":"stage","paths":"a.txt"})"},
                                                   args, 400);
        check(!out.ok && out.content.find("not a Git repository") != std::string::npos,
              "non-repo workspace refused");
        // A subdirectory of the real repository is not a workspace root either.
        GitChangeTools tools_sub(fx.root / "docs");
        const ToolOutput sub = tools_sub.execute({"gcs", "git_change",
                                                  R"({"operation":"stage","paths":"tracked.txt"})"},
                                                 args, 400);
        check(!sub.ok && sub.content.find("not a Git repository") != std::string::npos,
              "subdirectory workspace refused");
        fs::remove_all(plain, ec);
    }

    git_libgit2_shutdown();
    std::cout << "git_change passed=" << passed << " failed=" << failed << "\n";
    return failed ? 1 : 0;
}

