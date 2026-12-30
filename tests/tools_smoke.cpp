#include <windows.h>
#include <objbase.h>
#include "../ui/local_process.hpp"
#include <iostream>
#include <fstream>
#include <chrono>
#include <algorithm>

int main() {
    namespace fs = std::filesystem;
    using namespace local;
    using namespace std;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
        return 2;
    auto scratch = fs::temp_directory_path() /
                   ("helix-tools-" + to_string(chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(scratch))
        return 2;
    int passed = 0, failed = 0;
    auto check = [&](bool ok, const string &name) {
        if (ok)
            passed++;
        else {
            failed++;
            cerr << "FAIL " << name << "\n";
        }
    };
    cout << mediaStatus() << "\n";
    try {
        fs::create_directory(scratch / "folder");
        const string name = "folder/árvíz test.md";
        const string content = "# Hello\n";
        ofstream(scratch / wide(name), ios::binary) << content;
        for (auto ext : {L".zip", L".7z", L".tar"}) {
            auto archive = scratch / (wstring(L"project") + ext);
            run(sevenZip(), scratch, {L"a", archive.native(), L"folder"}, 65536);
            auto view = local::list(scratch, archive);
            check(view.error.empty() && !view.children[L""].empty() && view.children[L""].front().folder,
                  "folder " + view.error);
            check(view.children[L"folder"].size() == 1, "nested entry");
            check(member(scratch, archive, L"folder\\árvíz test.md", content.size()) == content,
                  "unicode member");
            try {
                member(scratch, archive, L"..\\other", 3);
                check(false, "traversal");
            } catch (const exception &) {
                check(true, "blocked");
            }
            try {
                member(scratch, archive, L"large", 40000000);
                check(false, "oversize");
            } catch (const exception &) {
                check(true, "blocked");
            }
        }
        for (bool external : {false, true}) {
            auto root = scratch / (external ? "external" : "internal");
            fs::create_directory(root);
            auto cli = [&](vector<wstring> args) { return run(gitExe(), root, args, 100000); };
            cli({L"init", L"-b", L"main"});
            cli({L"config", L"user.name", L"Test"});
            cli({L"config", L"user.email", L"test@example.invalid"});
            cli({L"config", L"commit.gpgsign", L"false"});
            cli({L"config", L"core.hooksPath", L".git/no-hooks"});
            fs::create_directory(root / "folder");
            ofstream(root / wide(name), ios::binary) << content;
            auto call = [&](Task t, string arg = {}) {
                auto r = local::git(root, external, t, arg);
                check(r.error.empty(),
                      string(external ? "external " : "internal ") + to_string(int(t)) + " " + r.error);
                return r;
            };
            auto r = call(Task::Refresh);
            check(r.repo.changes.size() == 1 && r.repo.changes[0].path == name, "untracked");
            check(call(Task::Diff, name).detail.find("Hello") != string::npos, "untracked preview");
            call(Task::Stage, name);
            check(call(Task::Cached, name).detail.find("Hello") != string::npos, "cached diff");
            call(Task::Unstage, name);
            check(cli({L"ls-files"}).empty(), "unstage new file");
            call(Task::Stage, name);
            call(Task::Commit, "first test");
            ofstream(root / wide(name), ios::binary) << "# Modified\n";
            check(call(Task::Diff, name).detail.find("Modified") != string::npos, "working diff");
            call(Task::Stage, name);
            call(Task::Unstage, name);
            check(cli({L"diff", L"--cached"}).empty(), "unstage modified");
            call(Task::Stage, name);
            auto result = call(Task::Commit, "second test");
            check(result.repo.log.find("second test") != string::npos && result.repo.changes.empty(),
                  "history and clean");
            check(!local::git(root, external, Task::Stage, "../outside").error.empty(), "escape");
        }
    } catch (const exception &e) {
        ++failed;
        cerr << e.what() << "\n";
    }
    if (!failed)
        fs::remove_all(scratch);
    else
        cerr << "Fixture: " << scratch << "\n";
    CoUninitialize();
    cout << "Tools passed=" << passed << " failed=" << failed << "\n";
    return failed ? 1 : 0;
}
