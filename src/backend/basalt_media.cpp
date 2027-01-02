#include "helix/basalt_media.hpp"

#include <basalt/vision/ffmpeg_api.hpp>

namespace helix {
std::string basalt_video_status() {
    return basalt::vision::video_line();
}

std::optional<BasaltVideoAbi> basalt_video_abi(std::string& error) {
    const auto* ff = basalt::vision::ffmpeg(error);
    if (!ff) return std::nullopt;
    return BasaltVideoAbi{ff->abi.avformat, ff->abi.avcodec, ff->abi.avutil, ff->abi.swscale};
}

std::optional<std::string> basalt_video_open_error(const std::string& path) {
    std::string error;
    const auto* ff = basalt::vision::ffmpeg(error);
    if (!ff) return error;
    basalt::vision::ff::AVFormatContext* context = nullptr;
    const int result = ff->open_video_input(&context, path);
    if (context) ff->avformat_close_input(&context);
    if (result < 0) return ff->error_text(result);
    return std::nullopt;
}
}
