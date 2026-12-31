# Writes OUT with the Helix checkout's short commit, whether tracked files differ
# from it, and the project version, mirroring basalt's git_stamp.cmake. The file
# is only rewritten when the content changed, so an unchanged build recompiles
# nothing. Used by the About page and the clipboard diagnostics (UI-04).
execute_process(COMMAND git -C "${SRC}" rev-parse --short=10 HEAD
                OUTPUT_VARIABLE _git OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT _git)
  set(_git unknown)
endif()
execute_process(COMMAND git -C "${SRC}" status --porcelain --untracked-files=no
                OUTPUT_VARIABLE _dirty OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(_dirty)
  set(_dirty 1)
else()
  set(_dirty 0)
endif()
set(_text "#define HELIX_VERSION \"${VERSION}\"\n#define HELIX_BUILD_GIT \"${_git}\"\n#define HELIX_BUILD_DIRTY ${_dirty}\n")
set(_old "")
if(EXISTS ${OUT})
  file(READ ${OUT} _old)
endif()
if(NOT _old STREQUAL _text)
  file(WRITE ${OUT} "${_text}")
endif()