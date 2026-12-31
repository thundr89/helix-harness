# The credits table in credits.hpp is generated from the license inventory:
# THIRD_PARTY.txt, the runtime manifests, libgit2's COPYING and the components
# shipped next to Helix.exe. This check compares the hash recorded in that file
# with the current sources; a mismatch warns that the table is stale. Run as part
# of the helix_build_stamp target (UI-04).
set(_sources
    "${SRC}/third_party/THIRD_PARTY.txt"
    "${SRC}/third_party/runtime/ffmpeg/MANIFEST.txt"
    "${SRC}/third_party/runtime/7zip/MANIFEST.txt"
    "${SRC}/third_party/runtime/onnxruntime/MANIFEST.txt"
    "${SRC}/third_party/runtime/sentencepiece/MANIFEST.txt"
    "${SRC}/third_party/libgit2/COPYING")
set(_combined "")
foreach(_f IN LISTS _sources)
    if(NOT EXISTS "${_f}")
        message(WARNING "credits check: missing source ${_f}")
    else()
        file(SHA256 "${_f}" _h)
        string(TOUPPER "${_h}" _h)   # CMake hashes lowercase; the table records uppercase
        string(APPEND _combined "${_h}")
    endif()
endforeach()
string(SHA256 _digest "${_combined}")
string(TOUPPER "${_digest}" _digest)
file(STRINGS "${CREDITS}" _recorded REGEX "^// credits-source-sha256: [0-9a-fA-F]+$")
string(REGEX REPLACE "^// credits-source-sha256: " "" _recorded "${_recorded}")
string(TOUPPER "${_recorded}" _recorded)
if(NOT _recorded STREQUAL _digest)
    message(WARNING "credits.hpp is stale relative to THIRD_PARTY.txt and the runtime manifests; regenerate it (current hash: ${_digest})")
endif()