#pragma once
#include <cstdint>
#include <memory>

namespace imgui_window {
struct Texture {
    uint64_t id = 0;
    virtual ~Texture() = default;
};
// UI thread only. Release before shutdown, outside a frame referencing this texture.
std::unique_ptr<Texture> upload_rgba(const void *pixels, uint32_t width, uint32_t height);
} // namespace imgui_window
