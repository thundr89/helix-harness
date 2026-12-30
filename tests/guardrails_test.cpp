#include "helix/guardrails.hpp"
#include "helix/permission_manager.hpp"
#include <iostream>
#include <fstream>
#include <chrono>
#include <windows.h>
#include <shlobj.h>
#include "../ui/workspace.hpp"

namespace fs = std::filesystem;
using namespace helix;

int main(int argc, char **argv) {
    int passed = 0, failed = 0;
    auto check = [&](bool ok, const char *label) {
        if (ok)
            ++passed;
        else {
            ++failed;
            std::cerr << "FAIL " << label << "\n";
        }
    };
    for (auto id :
         {FOLDERID_Windows, FOLDERID_ProgramFiles, FOLDERID_ProgramFilesX86, FOLDERID_UserProfiles,
          FOLDERID_Profile, FOLDERID_LocalAppData, FOLDERID_RoamingAppData, FOLDERID_LocalAppDataLow}) {
        PWSTR path = nullptr;
        if (FAILED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &path)))
            return 2;
        fs::path root(path);
        CoTaskMemFree(path);
        check(!guardrails::writable(root, root / "example.txt"), "locked workspace");
        check(!guardrails::writable(root.root_path(), root / "nested/file.txt"), "locked descendant");
        PermissionManager pm(root, {});
        JsonValue args;
        std::string err;
        parse_json_strict(R"({"path":"example.txt"})", args, err);
        check(pm.check_tool({"id", "edit_block", {}}, args).decision == PermissionDecision::Deny,
              "locked edit");
        if (fs::is_directory(root))
            check(pm.check_tool({"id", "read_lines", {}}, args).decision == PermissionDecision::Allow,
                  "locked read");
    }
    const auto ws = fs::current_path();
    check(guardrails::writable(ws, ws / "hello.cpp"), "workspace");
    check(!guardrails::writable(ws, ws / "../escape.txt"), "traversal");
    check(!guardrails::writable(ws, ws / "test:stream"), "stream");
    check(!guardrails::writable(ws, ws / "con.txt"), "device");
    check(!guardrails::writable(ws, ws / "bad. "), "ambiguous name");
    check(!guardrails::writable(ws, fs::path(LR"(\\?\C:\Windows\test)")), "device path");
    check(guardrails::writable(ws, guardrails::temp() / "folder/example.txt"), "temporary storage");
    check(guardrails::writable(ws, guardrails::sandbox() / "example.txt"), "sandbox");
    if (argc > 1)
        check(!guardrails::writable(ws, fs::absolute(argv[1]) / "file.txt"), "junction");
    auto dir =
        guardrails::temp() /
        ("helix-guard-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(dir))
        return 2;
    check(workspace::createItem(dir,dir/"src",true), "IDE new folder");
    check(workspace::createItem(dir,dir/"src/main.cpp",false), "IDE new file");
    std::ofstream(dir/"src/main.cpp")<<"test";
    check(!workspace::createItem(dir,dir/"src/main.cpp",false) && fs::file_size(dir/"src/main.cpp")==4, "IDE no overwrite");
    check(!workspace::createItem(dir/"src",dir/"outside",false),"IDE outside workspace");
    check(!workspace::createItem(dir,dir/"CON",false),"IDE invalid name");
    fs::remove(dir/"src/main.cpp");
    fs::remove(dir/"src");
    std::ofstream(dir / "original") << "test";
    fs::create_hard_link(dir / "original", dir / "link");
    check(!guardrails::writable(dir, dir / "link"), "hard link");
    fs::remove(dir / "link");
    fs::remove(dir / "original");
    fs::remove(dir);
    std::cout << "Guardrails passed=" << passed << " failed=" << failed << "\n";
    return failed ? 1 : 0;
}
