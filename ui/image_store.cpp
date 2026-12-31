#include <windows.h>
#include <shlwapi.h> // SHCreateMemStream
#include <wincodec.h>
#include <wrl/client.h>
#include "image_store.hpp"
#include <algorithm>
#include <map>

namespace imgstore {
namespace fs = std::filesystem;
using namespace std;

namespace {
using Microsoft::WRL::ComPtr;

// Decoded textures outlive a preview session so re-parses during streaming
// (and IDE tabs reopening the same file) reuse the GPU upload instead of
// decoding every frame. Bounded to 16 M pixels, evicted oldest-first.
struct CacheEntry {
    uintmax_t size = 0;
    fs::file_time_type mtime{};
    std::shared_ptr<imgui_window::Texture> tex;
    unsigned width = 0, height = 0;
};
struct PicCache {
    std::map<fs::path, CacheEntry> entries;
    uint64_t pixels = 0;

    bool find(const fs::path &path, uintmax_t size, fs::file_time_type mtime, unsigned &w, unsigned &h,
              std::shared_ptr<imgui_window::Texture> &out) const {
        auto it = entries.find(path);
        if (it == entries.end() || it->second.size != size || it->second.mtime != mtime || !it->second.tex)
            return false;
        w = it->second.width;
        h = it->second.height;
        out = it->second.tex;
        return true;
    }
    void put(const fs::path &path, uintmax_t size, fs::file_time_type mtime,
             const std::shared_ptr<imgui_window::Texture> &tex, unsigned w, unsigned h) {
        const uint64_t px = uint64_t(w) * h;
        if (auto it = entries.find(path); it != entries.end() && it->second.tex) {
            pixels -= uint64_t(it->second.width) * it->second.height;
            entries.erase(it);
        }
        while (pixels + px > 16 * 1024 * 1024 && !entries.empty()) {
            pixels -= uint64_t(entries.begin()->second.width) * entries.begin()->second.height;
            entries.erase(entries.begin());
        }
        entries[path] = CacheEntry{size, mtime, tex, w, h};
        pixels += px;
    }
};
PicCache pic_cache;

bool doDecode(Image &out, const fs::path &path, size_t &budget, const string *data) {
    uintmax_t size = 0;
    fs::file_time_type mtime{};
    bool stat_ok = false;
    if (!data && !path.empty()) {
        error_code ec;
        size = fs::file_size(path, ec);
        mtime = fs::last_write_time(path, ec);
        stat_ok = !ec;
        if (stat_ok) {
            unsigned w, h;
            std::shared_ptr<imgui_window::Texture> tex;
            if (pic_cache.find(path, size, mtime, w, h, tex)) {
                if (uint64_t(w) * h > budget) {
                    out.error = "Image memory limit reached.";
                    return false;
                }
                budget -= size_t(w) * h;
                out.width = w;
                out.height = h;
                out.texture = std::move(tex);
                return true;
            }
        }
    }
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> convert;
    GUID format{};
    ComPtr<IStream> memory;
    if (data) {
        memory.Attach(SHCreateMemStream(reinterpret_cast<const BYTE *>(data->data()), UINT(data->size())));
        if (!memory)
            return false;
    }
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory))) ||
        FAILED(memory ? factory->CreateDecoderFromStream(memory.Get(), nullptr,
                                                         WICDecodeMetadataCacheOnDemand, &decoder)
                      : factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                           WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetContainerFormat(&format)) ||
        !(format == GUID_ContainerFormatPng || format == GUID_ContainerFormatJpeg ||
          format == GUID_ContainerFormatBmp || format == GUID_ContainerFormatGif) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&out.width, &out.height)) ||
        !out.width || !out.height)
        return false;
    if (out.width > 16384 || out.height > 16384 || uint64_t(out.width) * out.height > 64000000) {
        out.error = "Image dimensions exceed the preview limit.";
        return false;
    }
    const double scale = min(1., (double)4096 / max(out.width, out.height));
    UINT w = max(1u, UINT(out.width * scale)), h = max(1u, UINT(out.height * scale));
    if (size_t(w) * h > budget) {
        out.error = "Image memory limit reached.";
        return false;
    }
    ComPtr<IWICBitmapScaler> scaler;
    IWICBitmapSource *src = frame.Get();
    if (scale < 1) {
        if (FAILED(factory->CreateBitmapScaler(&scaler)) ||
            FAILED(scaler->Initialize(src, w, h, WICBitmapInterpolationModeLinear)))
            return false;
        src = scaler.Get();
    }
    if (FAILED(factory->CreateFormatConverter(&convert)) ||
        FAILED(convert->Initialize(src, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0,
                                   WICBitmapPaletteTypeCustom)))
        return false;
    vector<BYTE> bytes(w * h * 4);
    if (FAILED(convert->CopyPixels(nullptr, w * 4, UINT(bytes.size()), bytes.data())))
        return false;
    out.texture = imgui_window::upload_rgba(bytes.data(), w, h);
    if (!out.texture)
        return false;
    budget -= w * h;
    if (stat_ok)
        pic_cache.put(path, size, mtime, out.texture, out.width, out.height);
    return true;
}
} // namespace

bool decode(const fs::path &path, Image &out, size_t &budget) { return doDecode(out, path, budget, nullptr); }
bool decodeMemory(const string &data, Image &out, size_t &budget) { return doDecode(out, {}, budget, &data); }
void clear() { pic_cache = {}; }
} // namespace imgstore