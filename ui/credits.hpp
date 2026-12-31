#pragma once

// UI-04: credits generated from third_party/THIRD_PARTY.txt, the runtime
// manifests (third_party/runtime/*/MANIFEST.txt), third_party/libgit2/COPYING
// and the components shipped next to Helix.exe. Update the table when those
// sources change; the build compares the hash below and warns when it goes stale.
// credits-source-sha256: CFB31F93C090536ABEC325381411D245777377EB6CE005683AC8D0B6941A0BD9

namespace helix::credits {

struct Component {
    const char *name;
    const char *author;
    const char *license;
    const char *link;
    const char *note; // Short shipping notice; may be empty.
};

inline constexpr Component components[] = {
    {"libcurl", "Daniel Stenberg and contributors", "curl license", "https://curl.se/", "HTTP transport for compatible providers."},
    {"JSON for Modern C++", "Niels Lohmann", "MIT License", "https://json.nlohmann.me/", "Provider and connector messages."},
    {"Basalt", "Jesús Gulfo", "MIT License", "https://github.com/jesdga95/basalt",
     "Local inference engine that runs the coding models."},
    {"Dear ImGui", "Omar Cornut", "MIT License", "https://github.com/ocornut/imgui",
     "Includes the adapted Win32/Vulkan example."},
    {"ImGuiColorTextEdit", "BalazsJako", "MIT License", "https://github.com/BalazsJako/ImGuiColorTextEdit",
     "Locally patched: Shift+click selection fix."},
    {"libgit2", "The libgit2 contributors", "GPL-2.0 with linking exception", "https://github.com/libgit2/libgit2",
     "Full license text ships as libgit2-COPYING.txt next to Helix.exe."},
    {"FFmpeg 8.0", "The FFmpeg developers", "LGPL-2.1-or-later", "https://ffmpeg.org/",
     "Loaded at runtime from the ffmpeg folder; hashes in its MANIFEST.txt."},
    {"7-Zip 24.09", "Igor Pavlov", "LGPL-2.1-or-later", "https://www.7-zip.org/",
     "Ships in the 7zip folder with its License.txt."},
    {"ONNX Runtime 1.27.0", "Microsoft", "MIT License", "https://github.com/microsoft/onnxruntime",
     "Rebuilt from the release zip; license and notices in licenses/onnxruntime."},
    {"SentencePiece 0.2.1", "Google", "Apache License 2.0", "https://github.com/google/sentencepiece",
     "Statically links protobuf, abseil and utf8-range; notices in licenses/sentencepiece."},
};

} // namespace helix::credits