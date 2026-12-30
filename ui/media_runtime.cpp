#include <windows.h>
#include "workspace_tools.hpp"
#include <basalt/vision/ffmpeg_api.hpp>

// Called once on startup, before any worker thread or helper process is started.
const std::string &local::mediaStatus() {
    static const std::string status = []() {
#ifdef HELIX_FFMPEG_DIR
        DWORD n = GetEnvironmentVariableW(L"PATH", nullptr, 0);
        std::wstring old(n, L'\0');
        if (n)
            old.resize(GetEnvironmentVariableW(L"PATH", old.data(), n));
        auto path = std::wstring(HELIX_FFMPEG_DIR) + L";" + old;
        if (!SetEnvironmentVariableW(L"PATH", path.c_str()))
            return std::string("Cannot set FFmpeg search path.");
        auto line = basalt::vision::video_line();
        SetEnvironmentVariableW(L"PATH", n ? old.c_str() : nullptr);
        return line;
#else
        return basalt::vision::video_line();
#endif
    }();
    return status;
}
