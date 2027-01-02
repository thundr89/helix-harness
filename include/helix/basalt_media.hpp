#pragma once

#include <optional>
#include <string>

namespace helix {
#if defined(_WIN32) && defined(HELIX_BASALT_BUILD)
#define HELIX_BASALT_MEDIA_API __declspec(dllexport)
#elif defined(_WIN32)
#define HELIX_BASALT_MEDIA_API __declspec(dllimport)
#else
#define HELIX_BASALT_MEDIA_API
#endif

HELIX_BASALT_MEDIA_API std::string basalt_video_status();
struct BasaltVideoAbi { int format, codec, util, scale; };
HELIX_BASALT_MEDIA_API std::optional<BasaltVideoAbi> basalt_video_abi(std::string& error);
HELIX_BASALT_MEDIA_API std::optional<std::string> basalt_video_open_error(const std::string& path);

#undef HELIX_BASALT_MEDIA_API
}
