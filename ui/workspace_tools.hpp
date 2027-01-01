#pragma once
#include <filesystem>
#include <future>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace local {
namespace fs = std::filesystem;
struct Entry {
    bool folder = false;
    std::wstring name;
    uint64_t size = 0;
};
struct Archive {
    std::map<std::wstring, std::vector<Entry>> children;
    std::string error;
};
bool archiveType(const fs::path &);
fs::path sevenZip();
const std::string &mediaStatus();
fs::path gitExe();
Archive list(const fs::path &root, const fs::path &archive);
std::string member(const fs::path &root, const fs::path &archive, const std::wstring &name, uint64_t size);

struct Change {
    std::string path;
    char index = ' ', work = ' ';
};
struct Repo {
    std::string branch, log;
    std::vector<Change> changes;
    bool writable = false;
};
enum class Task { Refresh, Diff, Cached, Stage, Unstage, Commit, Push };
struct Result {
    Repo repo;
    std::string detail, error;
    Task task = Task::Refresh;
};
Result git(const fs::path &root, bool external, Task task = Task::Refresh, std::string arg = {},
           bool previewUnchanged = true);
struct Tools {
    std::map<fs::path, Archive> archives;
    std::set<std::pair<fs::path, std::wstring>> expanded;
    std::future<Archive> listing;
    std::future<std::string> reading;
    fs::path pending, memberPath, reveal;
    std::string notice;
    bool gitOpen = false, external = false;
    fs::path repoRoot;
    std::vector<fs::path> repositories;
    std::future<Result> job;
    Result result;
    std::string commitMessage, selected, pushResult;
    void start(const fs::path &, Task, std::string arg = {});
};
} // namespace local
