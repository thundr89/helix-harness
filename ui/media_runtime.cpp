#include <windows.h>
#include <filesystem>
#include "workspace_tools.hpp"
#include <basalt/vision/ffmpeg_api.hpp>

namespace {
std::filesystem::path exeDir() {
    wchar_t buf[32768]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, 32768);
    if (!n || n >= 32768)
        return {};
    return std::filesystem::path(buf).parent_path();
}
} // namespace

// Called once on startup, before any worker thread or helper process is started.
// Searches bundled <exe_dir>/ffmpeg first so clean Windows machines need no Blender or external PATH.
const std::string &local::mediaStatus() {
    static const std::string status = []() {
        std::wstring searchPrefix;
        std::error_code ec;
        const auto bundled = exeDir() / L"ffmpeg";
        if (!bundled.empty() && std::filesystem::is_directory(bundled, ec)) {
            searchPrefix = bundled.native();
            SetDllDirectoryW(bundled.c_str());
        }
#ifdef HELIX_FFMPEG_DIR
        if (searchPrefix.empty())
            searchPrefix = std::wstring(HELIX_FFMPEG_DIR);
        else
            searchPrefix += L";" + std::wstring(HELIX_FFMPEG_DIR);
#endif
        if (!searchPrefix.empty()) {
            DWORD n = GetEnvironmentVariableW(L"PATH", nullptr, 0);
            std::wstring old(n, L'\0');
            if (n)
                old.resize(GetEnvironmentVariableW(L"PATH", old.data(), n));
            auto path = searchPrefix + (old.empty() ? L"" : L";" + old);
            if (!SetEnvironmentVariableW(L"PATH", path.c_str()))
                return std::string("Cannot set FFmpeg search path.");
            auto line = basalt::vision::video_line();
            SetEnvironmentVariableW(L"PATH", n ? old.c_str() : nullptr);
            SetDllDirectoryW(nullptr);
            return line;
        }
        return basalt::vision::video_line();
    }();
    return status;
}
