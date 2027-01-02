#include <windows.h>
#include <objbase.h>
#include "../ui/local_process.hpp"
#include <basalt/vision/ffmpeg_api.hpp>
#include <iostream>
#include <fstream>
#include <chrono>
#include <algorithm>

int main(int argc, char **argv) {
    namespace fs = std::filesystem;
    using namespace local;
    using namespace std;
#ifdef HELIX_NATIVE_TRANSLATOR
    if (argc == 3 && string(argv[1]) == "--translation-pack") try {
        const auto pack = translationPack(argv[2]);
        if (string(argv[2]) != translationCode(pack)) return 2;
        atomic_bool cancel{false};
        downloadTranslation(pack, cancel);
        if (!translationInstalled(pack)) return 1;
        const string english = "The program cannot find the file.";
        const auto result = translate(english, true, nullptr, pack);
        const auto back = translate(result, false, nullptr, pack);
        cout << result << "\n" << back << "\n";
        return !result.empty() && result != english && back != result && !back.empty() ? 0 : 1;
    } catch (const exception &e) { cerr << e.what() << "\n"; return 1; }
#endif
    if (argc == 2 && string(argv[1]) == "--translate") try {
        auto result = translate("Please check the file and explain the error.\n```cpp\nint x=42;\n```", true);
        cout << result << "\n";
        return result.find("hib") != string::npos && result.ends_with("```cpp\nint x=42;\n```") ? 0 : 1;
    } catch (const exception &e) { cerr << e.what() << "\n"; return 1; }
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
    const auto mstat = mediaStatus();
    cout << mstat << "\n";
    {
        wchar_t exeBuf[32768]{};
        GetModuleFileNameW(nullptr, exeBuf, 32768);
        const auto exeDir = fs::path(exeBuf).parent_path();
        const auto sz = sevenZip();
        check(!sz.empty() && sz.parent_path() == exeDir / L"7zip",
              "bundled 7-Zip used (" + utf8(sz) + ")");
        std::string ffWhy;
        const auto *ff = basalt::vision::ffmpeg(ffWhy);
        check(ff != nullptr && ff->abi.avformat == 62 && ff->abi.avcodec == 62 && ff->abi.avutil == 60 && ff->abi.swscale == 9,
              "bundled FFmpeg 8 ABI loaded (" + mstat + " | " + ffWhy + ")");
        if (ff) {
            auto badVid = scratch / "not_a_video.mp4";
            ofstream(badVid, ios::binary) << "not valid mp4 bytes";
            basalt::vision::ff::AVFormatContext *ctx = nullptr;
            const int rc = ff->open_video_input(&ctx, utf8(badVid));
            const std::string ferr = rc < 0 ? ff->error_text(rc) : std::string{};
            check(rc < 0 && !ferr.empty(), "FFmpeg rejects corrupt video with error: " + ferr);
            if (ctx) ff->avformat_close_input(&ctx);
        }
    }
    try {
        fs::create_directory(scratch / "folder");
        const string name = "folder/árvíz test.md";
        const string content = "# Hello\n";
        ofstream(scratch / wide(name), ios::binary) << content;
        for (auto ext : {L".zip", L".7z", L".tar"}) {
            auto archive = scratch / (wstring(L"project") + ext);
            run(fs::path(_wgetenv(L"ProgramFiles")) / L"7-Zip\\7z.exe", scratch, {L"a", archive.native(), L"folder"}, 65536);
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
            auto untrackedTab = local::git(root, external, Task::Diff, name, false);
            check(untrackedTab.error.empty() && untrackedTab.detail.find("+# Hello") != string::npos,
                  "untracked diff tab shows added lines");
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
            auto cleanTab = local::git(root, external, Task::Diff, name, false);
            check(cleanTab.error.empty() && cleanTab.detail.empty(), "clean diff tab does not show file contents");
            check(!local::git(root, external, Task::Stage, "../outside").error.empty(), "escape");
            auto remote=scratch / (external?"test-ext.git":"test-int.git");
            cli({L"init",L"--bare",remote.native()});
            cli({L"remote",L"add",L"origin",remote.native()});
            check(call(Task::Push).error.empty(), "push to local fixture");
            check(cli({L"rev-parse",L"HEAD"})==cli({L"rev-parse",L"origin/main"}),"pushed current branch");
            auto linked=root/".worktrees"/"feature";
            cli({L"worktree",L"add",L"-b",L"feature",linked.native()});
            ofstream(linked/"sample.txt")<<"test";
            auto staged=local::git(linked,external,Task::Stage,"sample.txt");
            check(staged.error.empty() && staged.repo.writable,"managed worktree stage "+staged.error);
            check(local::git(linked,external,Task::Unstage,"sample.txt").error.empty(),"managed worktree unstage");
            check(cli({L"diff",L"--cached"}).empty(),"isolated main index");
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
