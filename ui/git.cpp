#include "local_process.hpp"
#include <helix/guardrails.hpp>
#include <git2.h>
#include <algorithm>
#include <stdexcept>
#include <memory>
#include <fstream>

namespace local {
using namespace std;
namespace {
void require(int code) {
    if (code >= 0)
        return;
    const auto *error = git_error_last();
    throw runtime_error(error && error->message ? error->message : "libgit2 error");
}
template <typename T, void (*release)(T *)> struct Owned {
    T *p = nullptr;
    ~Owned() { release(p); }
};
struct RepoHandle {
    git_repository *p = nullptr;
    RepoHandle() { require(git_libgit2_init()); }
    ~RepoHandle() {
        git_repository_free(p);
        git_libgit2_shutdown();
    }
};
char letter(unsigned int s, bool staged) {
    if (s & GIT_STATUS_CONFLICTED)
        return 'U';
    if (s & (staged ? GIT_STATUS_INDEX_NEW : GIT_STATUS_WT_NEW))
        return staged ? 'A' : '?';
    if (s & (staged ? GIT_STATUS_INDEX_DELETED : GIT_STATUS_WT_DELETED))
        return 'D';
    if (s & (staged ? GIT_STATUS_INDEX_MODIFIED : GIT_STATUS_WT_MODIFIED))
        return 'M';
    if (s & (staged ? GIT_STATUS_INDEX_TYPECHANGE : GIT_STATUS_WT_TYPECHANGE))
        return 'T';
    return ' ';
}
void internal(const fs::path &root, Task task, string &arg, Result &out) {
    RepoHandle handle;
    require(git_repository_open_ext(&handle.p, utf8(root).c_str(), GIT_REPOSITORY_OPEN_NO_SEARCH, nullptr));
    auto r = handle.p;
    if (!git_repository_workdir(r) || !fs::equivalent(root, wide(git_repository_workdir(r))))
        throw runtime_error("Open the repository root as the workspace.");
    Owned<git_reference, git_reference_free> head;
    Owned<git_commit, git_commit_free> parent;
    Owned<git_tree, git_tree_free> base;
    int rc = git_repository_head(&head.p, r);
    if (rc == GIT_EUNBORNBRANCH)
        out.repo.branch = "No commits yet";
    else {
        require(rc);
        out.repo.branch = git_reference_shorthand(head.p);
        require(git_commit_lookup(&parent.p, r, git_reference_target(head.p)));
        require(git_commit_tree(&base.p, parent.p));
    }
    if (task == Task::Diff || task == Task::Cached) {
        git_diff_options opt = GIT_DIFF_OPTIONS_INIT;
        opt.flags =
            GIT_DIFF_DISABLE_PATHSPEC_MATCH | GIT_DIFF_INCLUDE_UNTRACKED | GIT_DIFF_RECURSE_UNTRACKED_DIRS | GIT_DIFF_SHOW_UNTRACKED_CONTENT;
        char *path = arg.data();
        opt.pathspec = {&path, 1};
        opt.max_size = 2 * 1024 * 1024;
        Owned<git_diff, git_diff_free> diff;
        require(task == Task::Cached ? git_diff_tree_to_index(&diff.p, r, base.p, nullptr, &opt)
                                     : git_diff_index_to_workdir(&diff.p, r, nullptr, &opt));
        require(git_diff_print(
            diff.p, GIT_DIFF_FORMAT_PATCH,
            [](const git_diff_delta *, const git_diff_hunk *, const git_diff_line *line, void *data) -> int {
                auto &dst = *static_cast<string *>(data);
                if (dst.size() + line->content_len > 2 * 1024 * 1024)
                    return GIT_EUSER;
                if (line->origin == '+' || line->origin == '-' || line->origin == ' ')
                    dst += line->origin;
                dst.append(line->content, line->content_len);
                return GIT_OK;
            },
            &out.detail));
        return;
    }
    if (task != Task::Refresh) {
        if (git_repository_state(r) != GIT_REPOSITORY_STATE_NONE)
            throw runtime_error("Finish the current Git operation first.");
        Owned<git_index, git_index_free> index;
        require(git_repository_index(&index.p, r));
        if (git_index_has_conflicts(index.p))
            throw runtime_error("Resolve conflicts first.");
        if (task == Task::Commit) {
            Owned<git_signature, git_signature_free> author;
            require(git_signature_default(&author.p, r));
            git_oid treeId{}, id{};
            require(git_index_write_tree(&treeId, index.p));
            if (base.p && git_oid_equal(&treeId, git_tree_id(base.p)))
                throw runtime_error("Nothing staged.");
            Owned<git_tree, git_tree_free> tree;
            require(git_tree_lookup(&tree.p, r, &treeId));
            require(git_commit_create_v(&id, r, "HEAD", author.p, author.p, nullptr, arg.c_str(), tree.p,
                                        parent.p ? 1 : 0, parent.p));
        } else {
            if (task == Task::Stage && fs::exists(root / wide(arg)))
                require(git_index_add_bypath(index.p, arg.c_str()));
            else if (task == Task::Unstage && base.p) {
                Owned<git_tree_entry, git_tree_entry_free> entry;
                int found = git_tree_entry_bypath(&entry.p, base.p, arg.c_str());
                if (found == GIT_ENOTFOUND)
                    require(git_index_remove_bypath(index.p, arg.c_str()));
                else {
                    require(found);
                    git_index_entry e{};
                    e.id = *git_tree_entry_id(entry.p);
                    e.mode = git_tree_entry_filemode(entry.p);
                    e.path = arg.c_str();
                    require(git_index_add(index.p, &e));
                }
            } else
                require(git_index_remove_bypath(index.p, arg.c_str()));
            require(git_index_write(index.p));
        }
        return;
    }
    git_status_options opt = GIT_STATUS_OPTIONS_INIT;
    opt.flags = GIT_STATUS_OPT_INCLUDE_UNTRACKED | GIT_STATUS_OPT_RECURSE_UNTRACKED_DIRS |
                GIT_STATUS_OPT_INCLUDE_UNREADABLE;
    Owned<git_status_list, git_status_list_free> status;
    require(git_status_list_new(&status.p, r, &opt));
    for (size_t i = 0; i < git_status_list_entrycount(status.p); ++i) {
        auto e = git_status_byindex(status.p, i);
        auto d = e->index_to_workdir ? e->index_to_workdir : e->head_to_index;
        if (!d)
            continue;
        out.repo.changes.push_back({d->new_file.path, letter(e->status, true), letter(e->status, false)});
    }
    if (parent.p) {
        Owned<git_revwalk, git_revwalk_free> walk;
        require(git_revwalk_new(&walk.p, r));
        require(git_revwalk_push_head(walk.p));
        git_oid id{};
        for (int i = 0; i < 30 && git_revwalk_next(&id, walk.p) == 0; i++) {
            Owned<git_commit, git_commit_free> c;
            require(git_commit_lookup(&c.p, r, &id));
            char hash[9];
            git_oid_tostr(hash, sizeof(hash), &id);
            auto summary = git_commit_summary(c.p);
            out.repo.log += string(hash) + "  " + (summary ? summary : "") + "\n";
        }
    }
}
void externalGit(const fs::path &root, Task task, const string &arg, Result &out) {
    auto cli = [&](initializer_list<wstring> options) {
        vector<wstring> args{L"--no-pager",
                             L"--no-optional-locks",
                             L"--literal-pathspecs",
                             L"-c",
                             L"core.fsmonitor=false",
                             L"-c",
                             L"color.ui=false",
                             L"-c",
                             L"core.quotePath=false",
                             L"-c",
                             L"maintenance.auto=false",
                             L"-c",
                             L"gc.auto=0"};
        args.insert(args.end(), options);
        return run(gitExe(), root, args, 2 * 1024 * 1024);
    };
    auto p = wide(arg).native();
    switch (task) {
    case Task::Diff:
    case Task::Cached: {
        const auto d = L"diff";
        out.detail = task == Task::Cached
                         ? cli({d, L"--cached", L"--no-ext-diff", L"--no-textconv", L"--", p})
                         : cli({d, L"--no-ext-diff", L"--no-textconv", L"--", p});
        return;
    }
    case Task::Push:
        out.detail = cli({L"push", L"origin", L"HEAD"});
        return;
    case Task::Stage:
        cli({L"add", L"--", p});
        return;
    case Task::Unstage:
        cli({L"reset", L"-q", L"--", p});
        return;
    case Task::Commit:
        cli({L"commit", L"-m", p});
        return;
    default:
        break;
    }
    auto data = cli({L"status", L"--porcelain=v1", L"-z", L"--branch", L"--untracked-files=all",
                     L"--no-renames", L"--ignore-submodules=dirty"});
    for (size_t at = 0; at < data.size();) {
        auto end = data.find('\0', at);
        if (end == data.npos)
            break;
        auto row = data.substr(at, end - at);
        at = end + 1;
        if (row.starts_with("## "))
            out.repo.branch = row.substr(3);
        else if (row.size() > 3)
            out.repo.changes.push_back({row.substr(3), row[0] == '?' ? ' ' : row[0], row[1]});
    }
    if (!out.repo.branch.starts_with("No commits yet"))
        out.repo.log = cli({L"log", L"-30", L"--format=%h  %s", L"--no-show-signature"});
}
} // namespace
// Only accept the managed .worktrees layout. Verify both sides of Git's
// private worktree link before allowing the panel to write repository data.
static bool managedWorktree(const fs::path &root) {
    auto parent=root.parent_path();
    if(parent.filename()!=L".worktrees" || !fs::is_regular_file(root/".git"))return false;
    auto owner=parent.parent_path();
    auto common=owner/".git";
    if(!fs::is_directory(common) || !helix::guardrails::within(owner,common))return false;
    auto line=[](const fs::path &file){
        ifstream input(file);
        string s;
        getline(input,s);
        return s;
    };
    auto pointer=line(root/".git");
    if(!pointer.starts_with("gitdir: "))return false;
    auto admin=wide(pointer.substr(8));
    if(!admin.is_absolute() || !fs::is_directory(admin) ||
       !fs::equivalent(admin.parent_path(),common/"worktrees") ||
       !helix::guardrails::within(common/"worktrees",admin) ||
       line(admin/"commondir")!="../..")return false;
    auto back=wide(line(admin/"gitdir"));
    return back.is_absolute() && fs::exists(back) && fs::equivalent(back,root/".git") &&
        helix::guardrails::writable(owner,admin/"index") && helix::guardrails::writable(owner,admin/"HEAD") &&
        helix::guardrails::writable(owner,common/"objects") && helix::guardrails::writable(owner,common/"refs");
}
Result git(const fs::path &root, bool external, Task task, string arg, bool previewUnchanged) {
    Result out;
    out.task = task;
    try {
        const auto meta = root / ".git";
        if (!fs::exists(meta) || !helix::guardrails::within(root, meta))
            throw runtime_error("Open a local Git repository root as workspace.");
        bool writing = task == Task::Stage || task == Task::Unstage || task == Task::Commit || task == Task::Push;
        out.repo.writable = fs::is_directory(meta) && helix::guardrails::writable(root, meta / "index") &&
                            helix::guardrails::writable(root, meta / "objects") &&
                            helix::guardrails::writable(root, meta / "refs") &&
                            helix::guardrails::writable(root, meta / "HEAD");
        if (!out.repo.writable && fs::is_regular_file(meta)) out.repo.writable=managedWorktree(root);
        if (writing && !out.repo.writable)
            throw runtime_error("Guardrails: repository metadata is read-only.");
        if (task != Task::Refresh && task != Task::Commit && task != Task::Push) {
            auto p = wide(arg);
            if (p.empty() || p.has_root_path() || !helix::guardrails::within(root, root / p) ||
                fs::is_directory(root / p))
                throw runtime_error("Unsafe Git path or submodule.");
        }
        if (task == Task::Commit && arg.find_first_not_of(" \t\r\n") == arg.npos)
            throw runtime_error("Enter a commit message.");
        if (task == Task::Diff && fs::is_regular_file(root / wide(arg)) &&
            fs::file_size(root / wide(arg)) > 2 * 1024 * 1024)
            throw runtime_error("Diff exceeds the 2 MiB limit.");
        if (external || task == Task::Push)
            externalGit(root, task, arg, out);
        else
            internal(root, task, arg, out);
        if (!previewUnchanged && external && task == Task::Diff && out.detail.empty())
            internal(root, task, arg, out);
        if (previewUnchanged && task == Task::Diff && out.detail.empty() && fs::is_regular_file(root / wide(arg))) {
            ifstream file(root / wide(arg), ios::binary);
            string raw(2 * 1024 * 1024 + 1, 0);
            file.read(raw.data(), streamsize(raw.size()));
            raw.resize(size_t(file.gcount()));
            if (raw.size() <= 2 * 1024 * 1024 && raw.find('\0') == raw.npos)
                out.detail = "Working file\n" + raw;
        }
        if (writing) {
            auto refreshed = git(root, external);
            refreshed.task = task;
            refreshed.detail = move(out.detail);
            return refreshed;
        }
    } catch (const exception &e) {
        out.error = e.what();
    }
    return out;
}
void Tools::start(const fs::path &root, Task task, string arg) {
    if (job.valid())
        return;
    job = async(launch::async, git, root, external, task, move(arg), true);
}
} // namespace local
