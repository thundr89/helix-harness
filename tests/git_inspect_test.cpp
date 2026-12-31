// TOOL-03: dual-backend Git inspection.
//
// Builds a libgit2 fixture repository containing a staged rename, untracked
// files (including Unicode names), an unstaged binary change and an unstaged
// text change, then compares the normalized output of the internal backend
// against the hardened external git.exe backend for every operation.
// execute() validation errors are checked separately.

#include "helix/git_tools.hpp"

#include <git2.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace helix;

namespace {

fs::path from_utf8(const std::string& s) {
    return fs::path(std::u8string_view(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

// C++20 u8"" literals are char8_t arrays; convert to the same UTF-8 bytes
// as a std::string so they can reach std::string APIs and libgit2.
std::string u8s(const char8_t* s) {
    return std::string(reinterpret_cast<const char*>(s));
}

// Last libgit2 error message, for fixture failure diagnostics.
std::string last_git_error() {
    const git_error* e = git_error_last();
    return (e != nullptr && e->message != nullptr) ? std::string(e->message) : std::string("(none)");
}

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

std::vector<std::string> split_lines(const std::string& s) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        const size_t nl = s.find('\n', start);
        if (nl == std::string::npos) {
            if (start < s.size()) out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, nl - start));
        start = nl + 1;
    }
    return out;
}

// Normalized comparison: the "index <old>..<new> <mode>" lines may abbreviate
// blob ids differently between backends, so they are stripped; everything
// else must match byte for byte.
std::string normalize(const std::string& s) {
    std::string out;
    for (const auto& line : split_lines(s)) {
        if (line.starts_with("index ")) continue;
        out += line;
        out += "\n";
    }
    return out;
}

std::string preview(const std::string& s) {
    std::string out;
    int lines = 0;
    for (const auto& line : split_lines(s)) {
        if (++lines > 40) break;
        out += line;
        out += "\n";
    }
    return out;
}

struct Fixture {
    fs::path root;
    std::string branch;      // current branch (whatever libgit2 chose)
    std::string commit2;     // HEAD oid, 40 hex chars

    ~Fixture() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
};

bool build_fixture(Fixture& fx, std::string& err) {
    std::error_code ec;
    // ASCII-only repo root; Unicode paths live inside the repository.
    fx.root = fs::temp_directory_path() /
        ("helix-git-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directories(fx.root / "docs", ec) || !fs::create_directories(fx.root / "untracked", ec)) {
        err = "cannot create fixture directories";
        return false;
    }

    git_repository* repo = nullptr;
    const int irc = git_repository_init(&repo, fx.root.string().c_str(), false);
    if (irc < 0) {
        err = "git_repository_init failed";
        return false;
    }

    // Read the initial branch libgit2 picked (master or main).
    git_reference* head = nullptr;
    const int hrc = git_repository_head(&head, repo);
    if (hrc < 0 && hrc != GIT_EUNBORNBRANCH) {
        err = "git_repository_head failed";
        git_repository_free(repo);
        return false;
    }
    if (head != nullptr) {
        const char* name = git_reference_shorthand(head);
        fx.branch = name != nullptr ? name : "HEAD";
        git_reference_free(head);
    } else {
        fx.branch = "master";
    }

    // --- commit 1: tracked text, docs, binary, Unicode-path file ---
    const std::string kReport = "quarterly report\nsecond line\n";
    const std::vector<unsigned char> kBlob = {0x00, 0x01, 0x02, 0xFF, 0xFE, 0x00,
                                              0x10, 0x20, 0x30, 0x40, 0x50, 0x60};
    write_file(fx.root / "tracked.txt", "line one\nline two\nline three\n");
    write_file(fx.root / "docs" / "report.txt", kReport);
    write_file(fx.root / "blob.bin", std::string(reinterpret_cast<const char*>(kBlob.data()), kBlob.size()));
    write_file(fx.root / "docs" / from_utf8(u8s(u8"отчёт.txt")), "Unicode report\n");

    git_index* index = nullptr;
    if (git_repository_index(&index, repo) < 0) {
        err = "git_repository_index failed";
        git_repository_free(repo);
        return false;
    }
    if (git_index_add_all(index, nullptr, GIT_INDEX_ADD_DEFAULT, nullptr, nullptr) < 0) {
        err = "git_index_add_all failed";
        git_index_free(index);
        git_repository_free(repo);
        return false;
    }
    if (git_index_write(index) < 0) {
        err = "git_index_write failed";
        git_index_free(index);
        git_repository_free(repo);
        return false;
    }

    git_signature* sig = nullptr;
    if (git_signature_new(&sig, "HELIX Fixture", "fixture@example.test", 1700000000, 0) < 0) {
        err = "git_signature_new failed";
        git_index_free(index);
        git_repository_free(repo);
        return false;
    }
    // Commit 2 gets a later fixed timestamp so the show() Date check is exact.
    git_signature* sig2 = nullptr;
    if (git_signature_new(&sig2, "HELIX Fixture", "fixture@example.test", 1700000100, 0) < 0) {
        err = "git_signature_new (commit 2) failed";
        git_signature_free(sig);
        git_index_free(index);
        git_repository_free(repo);
        return false;
    }

    const std::string branch_ref = "refs/heads/" + fx.branch;
    git_tree* tree = nullptr;
    git_oid tree_oid;
    if (git_index_write_tree(&tree_oid, index) < 0 || git_tree_lookup(&tree, repo, &tree_oid) < 0) {
        err = "tree build failed";
        git_signature_free(sig);
        git_signature_free(sig2);
        git_index_free(index);
        git_repository_free(repo);
        return false;
    }
    git_oid commit1;
    if (git_commit_create_v(&commit1, repo, branch_ref.c_str(), sig, sig, nullptr,
                            "initial fixture", tree, 0, nullptr) < 0) {
        err = "commit 1 failed";
        git_tree_free(tree);
        git_signature_free(sig);
        git_signature_free(sig2);
        git_index_free(index);
        git_repository_free(repo);
        return false;
    }
    git_tree_free(tree);

    // --- commit 2: modify tracked.txt (parent: commit 1, later timestamp) ---
    write_file(fx.root / "tracked.txt", "line one\nline TWO changed\nline three\n");
    git_commit* c1 = nullptr;
    if (git_commit_lookup(&c1, repo, &commit1) < 0) {
        err = "commit1 lookup failed";
        git_tree_free(tree);
        git_signature_free(sig);
        git_signature_free(sig2);
        git_index_free(index);
        git_repository_free(repo);
        return false;
    }
    if (git_index_add_bypath(index, "tracked.txt") < 0 || git_index_write(index) < 0 ||
        git_index_write_tree(&tree_oid, index) < 0 || git_tree_lookup(&tree, repo, &tree_oid) < 0) {
        err = "commit 2 staging failed";
        git_commit_free(c1);
        git_signature_free(sig);
        git_signature_free(sig2);
        git_index_free(index);
        git_repository_free(repo);
        return false;
    }
    git_oid commit2;
    if (git_commit_create_v(&commit2, repo, branch_ref.c_str(), sig2, sig2, nullptr,
                            "second fixture commit", tree, 1, c1) < 0) {
        err = "commit 2 failed";
        git_commit_free(c1);
        git_tree_free(tree);
        git_signature_free(sig);
        git_signature_free(sig2);
        git_index_free(index);
        git_repository_free(repo);
        return false;
    }
    git_commit_free(c1);
    git_tree_free(tree);
    char hex[41];
    git_oid_tostr(hex, sizeof(hex), &commit2);
    fx.commit2 = hex;

    // --- staged rename (pure, content-identical): docs/report.txt -> docs/отчёт-2.txt ---
    const std::string kRename = u8s(u8"docs/отчёт-2.txt");  // index path, repo-relative
    write_file(fx.root / "docs" / from_utf8(u8s(u8"отчёт-2.txt")), kReport);
    if (git_index_add_bypath(index, kRename.c_str()) < 0 ||
        git_index_remove_bypath(index, "docs/report.txt") < 0 ||
        git_index_write(index) < 0) {
        err = "staged rename failed";
        git_signature_free(sig);
        git_signature_free(sig2);
        git_index_free(index);
        git_repository_free(repo);
        return false;
    }
    std::error_code rem_ec;
    fs::remove(fx.root / "docs" / "report.txt", rem_ec);  // old file gone from worktree

    // --- untracked files (incl. Unicode) ---
    write_file(fx.root / "untracked" / "notes.txt", "scratch notes\n");
    write_file(fx.root / "untracked" / from_utf8(u8s(u8"新的文件.txt")), "Unicode scratch\n");

    // --- unstaged changes: text append + binary overwrite ---
    {
        std::ofstream ofs(fx.root / "tracked.txt", std::ios::binary | std::ios::app);
        ofs << "unstaged tail\n";
    }
    const std::vector<unsigned char> kBlob2 = {0x00, 0x99, 0x88, 0x77, 0x66, 0x55,
                                               0x44, 0x33, 0x22, 0x11, 0x00, 0x01};
    write_file(fx.root / "blob.bin", std::string(reinterpret_cast<const char*>(kBlob2.data()), kBlob2.size()));

    // --- extra local branch + remote-tracking ref, both at commit 2 ---
    git_commit* c2 = nullptr;
    if (git_commit_lookup(&c2, repo, &commit2) < 0) {
        err = "commit lookup failed";
        git_signature_free(sig);
        git_signature_free(sig2);
        git_index_free(index);
        git_repository_free(repo);
        return false;
    }
    git_reference* feature = nullptr;
    if (git_branch_create(&feature, repo, "feature", c2, false) < 0) {
        err = "branch create failed";
        git_commit_free(c2);
        git_signature_free(sig);
        git_signature_free(sig2);
        git_index_free(index);
        git_repository_free(repo);
        return false;
    }
    git_reference_free(feature);
    git_reference* remote_ref = nullptr;
    if (git_reference_create(&remote_ref, repo, "refs/remotes/origin/main", &commit2, false, nullptr) < 0) {
        err = "remote ref create failed";
        git_commit_free(c2);
        git_signature_free(sig);
        git_signature_free(sig2);
        git_index_free(index);
        git_repository_free(repo);
        return false;
    }
    git_reference_free(remote_ref);
    git_commit_free(c2);
    git_signature_free(sig);
    git_signature_free(sig2);
    git_index_free(index);
    git_repository_free(repo);
    return true;
}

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

    GitTools tools(fx.root, {});

    // --- not-a-repo / empty-workspace guards ---
    {
        ToolOutput empty = GitTools({}).inspect("status", "", "", 0, 0, GitBackend::Internal);
        check(!empty.ok && empty.content.find("no workspace selected") != std::string::npos,
              "empty workspace");
        const fs::path bare = fs::temp_directory_path() /
            ("helix-git-bare-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::error_code ec;
        fs::create_directories(bare, ec);
        ToolOutput notrepo = GitTools(bare).inspect("status", "", "", 0, 0, GitBackend::Internal);
        check(!notrepo.ok && notrepo.content.find("not a Git repository") != std::string::npos,
              "non-repository workspace");
        fs::remove_all(bare, ec);
    }

    // --- backend equivalence on every operation ---
    const bool have_external = GitTools::external_available();
    struct OpCase { const char* op; const char* path; };
    const OpCase kCases[] = {
        {"status", ""},
        {"diff", ""},
        {"staged_diff", ""},
        {"log", ""},
        {"show", ""},
        {"blame", "tracked.txt"},
        {"branches", ""},
    };
    for (const auto& c : kCases) {
        const ToolOutput internal = tools.inspect(c.op, c.path, "", 0, 0, GitBackend::Internal);
        check(internal.ok, (std::string("internal ") + c.op).c_str());
        if (!have_external) continue;
        const ToolOutput external = tools.inspect(c.op, c.path, "", 0, 0, GitBackend::External);
        const std::string label = (std::string("backends agree: ") + c.op).c_str();
        const bool same = external.ok && normalize(internal.content) == normalize(external.content);
        check(same, label.c_str());
        if (!same) {
            std::cerr << "--- internal ---\n" << preview(internal.content)
                      << "--- external ---\n" << preview(external.content)
                      << "---\n";
        }
    }
    if (!have_external)
        std::cout << "note: external git.exe not found under Program Files; "
                     "internal backend and validation checked only.\n";

    // --- structural assertions on the internal output ---
    {
        const ToolOutput st = tools.inspect("status", "", "", 0, 0, GitBackend::Internal);
        const std::string& s = st.content;
        check(s.starts_with("## " + fx.branch), "status branch header");
        check(s.find("?? untracked/notes.txt") != std::string::npos, "status untracked");
        check(s.find(u8s(u8"?? untracked/新的文件.txt")) != std::string::npos, "status unicode untracked");
        check(s.find("D  docs/report.txt") != std::string::npos, "status staged rename delete");
        check(s.find(u8s(u8"A  docs/отчёт-2.txt")) != std::string::npos, "status staged rename add");
        check(s.find(" M tracked.txt") != std::string::npos, "status unstaged text");
        check(s.find(" M blob.bin") != std::string::npos, "status unstaged binary");
    }
    {
        const ToolOutput lg = tools.inspect("log", "", "", 0, 0, GitBackend::Internal);
        const auto lines = split_lines(lg.content);
        check(lines.size() == 2, "log two commits");
        if (lines.size() == 2) {
            check(lines[0].find("second fixture commit") != std::string::npos &&
                  lines[0].substr(0, 12).find_first_not_of("0123456789abcdef") == std::string::npos,
                  "log newest first");
            check(lines[1].find("initial fixture") != std::string::npos, "log older commit");
        }
    }
    {
        const ToolOutput df = tools.inspect("diff", "", "", 0, 0, GitBackend::Internal);
        check(df.content.find("Binary files a/blob.bin and b/blob.bin differ") != std::string::npos,
              "diff binary marker");
        check(df.content.find("+unstaged tail") != std::string::npos, "diff unstaged text hunk");
        check(df.content.find("docs/report.txt") == std::string::npos, "diff excludes staged rename");
    }
    {
        const ToolOutput sd = tools.inspect("staged_diff", "", "", 0, 0, GitBackend::Internal);
        check(sd.content.find("rename from docs/report.txt") != std::string::npos, "staged rename from");
        check(sd.content.find(u8s(u8"rename to docs/отчёт-2.txt")) != std::string::npos, "staged rename to (Unicode)");
        check(sd.content.find("similarity index 100%") != std::string::npos, "staged rename similarity");
    }
    {
        const ToolOutput sh = tools.inspect("show", "", "", 0, 0, GitBackend::Internal);
        check(sh.content.starts_with("commit " + fx.commit2), "show commit oid");
        check(sh.content.find("Subject: second fixture commit") != std::string::npos, "show subject");
        check(sh.content.find("Date: 1700000100") != std::string::npos, "show committer time");
        check(sh.content.find("+line TWO changed") != std::string::npos, "show patch hunk");
    }
    {
        const ToolOutput bl = tools.inspect("blame", "tracked.txt", "", 0, 0, GitBackend::Internal);
        check(!bl.content.empty(), "blame non-empty");
        check(bl.content.find("HELIX Fixture") != std::string::npos &&
              bl.content.find("fixture@example.test") != std::string::npos,
              "blame signature");
        const ToolOutput bl2 = tools.inspect("blame", "", "", 0, 0, GitBackend::Internal);
        check(!bl2.ok && bl2.content.find("blame requires a path") != std::string::npos,
              "blame without path errors");
    }
    {
        const ToolOutput br = tools.inspect("branches", "", "", 0, 0, GitBackend::Internal);
        int stars = 0;
        for (const auto& line : split_lines(br.content))
            if (line.starts_with("* ")) ++stars;
        check(stars == 1, "branches exactly one current marker");
        check(br.content.find("feature") != std::string::npos, "branches feature");
        check(br.content.find("origin/main") != std::string::npos, "branches remote ref");
    }

    // --- execute() validation ---
    {
        auto run = [&](const std::string& json, const std::string& expect, const char* label) {
            JsonValue args;
            std::string jerr;
            parse_json_strict(json, args, jerr);
            const ToolOutput out = tools.execute({"id1", "git_inspect", json}, args, 1500);
            check(!out.ok && out.content.find(expect) != std::string::npos, label);
        };
        run("{}", "invalid or missing operation", "execute missing operation");
        run(R"({"operation":"frobnicate"})", "invalid or missing operation", "execute bad operation");
        run(R"({"operation":"status","path":"../outside"})", "path outside the workspace", "execute path escape");
        run(R"({"operation":"status","path":"C:/Windows"})", "path must be workspace-relative", "execute absolute path");
        run(R"({"operation":"show","rev":""})", "rev must be a non-empty string", "execute empty rev");
        run(R"({"operation":"show","rev":"--upload-pack=evil"})", "unsafe revision specifier", "execute unsafe rev");
        run(R"({"operation":"log","limit":"many"})", "limit must be an integer", "execute bad limit");
        run(R"({"operation":"blame","path":"tracked.txt","start_line":0})", "start_line must be >= 1", "execute bad start_line");
        run(R"({"operation":"blame","path":"tracked.txt","rev":"HEAD"})", "blame inspects HEAD only", "execute blame rejects rev");

        // valid calls
        JsonValue args;
        std::string jerr;
        parse_json_strict(R"({"operation":"status"})", args, jerr);
        const ToolOutput okst = tools.execute({"id2", "git_inspect", R"({"operation":"status"})"}, args, 1500);
        check(okst.ok && okst.content.starts_with("## "), "execute status ok");
        parse_json_strict(R"({"operation":"log","limit":1})", args, jerr);
        const ToolOutput oklg = tools.execute({"id3", "git_inspect", R"({"operation":"log","limit":1})"}, args, 1500);
        check(oklg.ok && split_lines(oklg.content).size() == 1, "execute log limit honoured");
    }

    git_libgit2_shutdown();
    std::cout << "git_inspect passed=" << passed << " failed=" << failed << "\n";
    return failed ? 1 : 0;
}
