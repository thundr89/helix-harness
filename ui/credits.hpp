#pragma once

// UI-04: credits generated from third_party/THIRD_PARTY.txt, the runtime
// manifests (third_party/runtime/*/MANIFEST.txt), third_party/libgit2/COPYING
// and the components shipped next to Helix.exe. Update the table when those
// sources change; the build compares the hash below and warns when it goes stale.
// credits-source-sha256: 197A76BA281B5F6634C3B43AE6F9F998345BA0B978FDFDFFC8426A194C6615A3

namespace helix::credits {

struct Component {
    const char *name;
    const char *author;
    const char *license;
    const char *link;
    const char *note; // Short shipping notice; may be empty.
};

inline constexpr Component components[] = {
    {"cuBLAS / cuBLASLt", "NVIDIA", "CUDA Toolkit EULA", "https://developer.nvidia.com/cublas", "See licenses/cuda/EULA.txt."},
    {"AOM", "Alliance for Open Media", "BSD 2-Clause", "https://aomedia.org/", "See licenses/ffmpeg/aom-LICENSE.txt."},
    {"libcurl", "Daniel Stenberg and contributors", "curl license", "https://curl.se/", "HTTP transport for providers, web search and downloads."},
    {"JSON for Modern C++", "Niels Lohmann", "MIT License", "https://json.nlohmann.me/", "Provider and connector messages."},
    {"Basalt", "Jesús Gulfo", "MIT License", "https://github.com/jesdga95/basalt",
     "Local inference engine runtime (helix_backend_basalt.dll)."},
    {"Strata", "Niko1221 and the Strata contributors", "MIT License", "https://github.com/Niko1221/Strata",
     "Local inference engine runtime (helix_backend_strata.dll)."},
    {"mMiniLMv2 CPU Ranker", "cross-encoder", "Apache License 2.0", "https://huggingface.co/cross-encoder/mmarco-mMiniLMv2-L12-H384-v1",
     "Multilingual code-search reranker model; notices in licenses/cpu-ranker."},
    {"Dear ImGui", "Omar Cornut", "MIT License", "https://github.com/ocornut/imgui",
     "Includes the adapted Win32/Vulkan example."},
    {"ImGuiColorTextEdit", "BalazsJako", "MIT License", "https://github.com/BalazsJako/ImGuiColorTextEdit",
     "Locally patched: Shift+click selection fix."},
    {"libgit2", "The libgit2 contributors", "GPL-2.0 with linking exception", "https://github.com/libgit2/libgit2",
     "Full license text ships as licenses/libgit2/COPYING.txt."},
    {"FFmpeg 8.0", "The FFmpeg developers", "LGPL-2.1-or-later", "https://ffmpeg.org/",
     "Loaded at runtime from the ffmpeg folder; see licenses/ffmpeg."},
    {"7-Zip 24.09", "Igor Pavlov", "LGPL-2.1-or-later", "https://www.7-zip.org/",
     "See licenses/7zip/License.txt."},
    {"ONNX Runtime 1.27.0", "Microsoft", "MIT License", "https://github.com/microsoft/onnxruntime",
     "Rebuilt from the release zip; license and notices in licenses/onnxruntime."},
    {"SentencePiece 0.2.1", "Google", "Apache License 2.0", "https://github.com/google/sentencepiece",
     "Statically links protobuf, abseil and utf8-range; notices in licenses/sentencepiece."},
};

} // namespace helix::credits