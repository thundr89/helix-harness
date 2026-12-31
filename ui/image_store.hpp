#pragma once
// IDE-03: image decode + GPU texture cache shared by the IDE image viewer and
// the Artifact preview. Extracted from artifact.cpp so both go through one
// decoder, one cache and one set of limits (WIC format whitelist, dimension
// and pixel budgets, downscale to 4096 px, LRU texture cache). UI thread
// only — texture uploads and releases must not cross threads or frames.
#include <texture.hpp>
#include <filesystem>
#include <memory>
#include <string>

namespace imgstore {
struct Image {
    std::shared_ptr<imgui_window::Texture> texture; // null on failure
    unsigned width = 0, height = 0;                 // real image dimensions
    std::string error;                              // useful message on failure
};
// Decodes PNG/JPEG/BMP/GIF from disk. When the path, size and mtime are
// unchanged the cached texture is reused instead of decoding again. Any
// failure (missing, corrupt, unsupported, oversized, over budget) leaves
// texture null and writes a useful message to out.error. `budget` is the
// pixel allowance for this call; it is decremented on success.
bool decode(const std::filesystem::path &path, Image &out, size_t &budget);
// Same limits, decoding straight from memory; results are never cached.
bool decodeMemory(const std::string &data, Image &out, size_t &budget);
// Drops every cached texture (shutdown, cache resets).
void clear();
} // namespace imgstore