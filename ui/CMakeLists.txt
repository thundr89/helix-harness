cmake_minimum_required(VERSION 3.30)
project(HelixUI LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)

set(HELIX_FFMPEG_DIR "" CACHE PATH "Optional trusted directory with FFmpeg shared libraries for Basalt video")

set(HELIX_7ZIP_DIR "" CACHE PATH "Optional trusted directory with pinned 7-Zip runtime files")
option(HELIX_REQUIRE_RUNTIME "Require both pinned FFmpeg and 7-Zip bundles" OFF)
set(stage_runtime_command "${CMAKE_COMMAND}"
    "-DFFMPEG_DIR=${HELIX_FFMPEG_DIR}" "-DSEVENZIP_DIR=${HELIX_7ZIP_DIR}")
set(stage_runtime_script "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/runtime/stage.cmake")
include(translation.cmake)

# UI-04: version + build revision stamp (mirrors basalt's git_stamp pattern),
# refreshed on every build; the credits table is checked against the license
# inventory at the same time.
set(_helix_stamp ${CMAKE_BINARY_DIR}/stamp/helix_build.h)
add_custom_target(helix_build_stamp
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_SOURCE_DIR} -DVERSION=${helix_tool_VERSION}
            -DOUT=${_helix_stamp} -P ${CMAKE_CURRENT_LIST_DIR}/git_stamp.cmake
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_SOURCE_DIR}
            -DCREDITS=${CMAKE_CURRENT_LIST_DIR}/credits.hpp -P ${CMAKE_CURRENT_LIST_DIR}/credits_check.cmake
    BYPRODUCTS ${_helix_stamp}
    COMMENT "Refreshing the Helix stamp and checking the credits sources")
execute_process(COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_SOURCE_DIR} -DVERSION=${helix_tool_VERSION}
                -DOUT=${_helix_stamp} -P ${CMAKE_CURRENT_LIST_DIR}/git_stamp.cmake)

include(FetchContent)
FetchContent_Declare(helix_seven_headers
    URL https://codeload.github.com/ip7z/7zip/zip/refs/tags/24.09
    URL_HASH SHA256=9b10be21cbb7b29d89feeb4ccab23cd629eb12d49174ef530de47bd8b381799c
    SOURCE_SUBDIR headers-only)
FetchContent_MakeAvailable(helix_seven_headers)
add_library(helix_syntax MODULE syntax_module.cpp cod1_syntax.cpp)
target_link_libraries(helix_syntax PRIVATE helix_editor)
target_compile_options(helix_syntax PRIVATE /utf-8)
set_target_properties(helix_syntax PROPERTIES OUTPUT_NAME languages
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/syntax"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/syntax")
function(configure_ui target)
    add_dependencies(${target} helix_syntax)
    target_include_directories(${target} SYSTEM PRIVATE "${helix_seven_headers_SOURCE_DIR}/CPP")
    target_link_libraries(${target} PRIVATE oleaut32)
    if(HELIX_FFMPEG_DIR)
        target_compile_definitions(${target} PRIVATE HELIX_FFMPEG_DIR=L\"${HELIX_FFMPEG_DIR}\")
    endif()
    target_sources(${target} PRIVATE tools_panel.cpp local_process.cpp archive.cpp git.cpp media_runtime.cpp artifact.cpp artifact.hpp image_store.cpp image_store.hpp settings.cpp workspace.hpp workspace_index.hpp preferences.hpp backend_registry.cpp backend_registry.hpp stb_textedit_state.hpp syntax_pack.hpp)
    target_compile_definitions(${target} PRIVATE NOMINMAX UNICODE _UNICODE WIN32_LEAN_AND_MEAN)
    target_compile_options(${target} PRIVATE /utf-8 /W4 /Zc:__cplusplus)
    target_include_directories(${target} PRIVATE ../include ${CMAKE_BINARY_DIR}/stamp)
    add_dependencies(${target} helix_build_stamp)
    target_link_libraries(${target} PRIVATE
        helix_imgui
        helix_editor
        helix_imgui_platform
        helix_backend_cloud
        helix_backend_basalt
        helix_core
        libgit2package
        vision_core
        windowscodecs
        dwmapi
        shlwapi
        ole32
        shell32
    )
    if(WIN32)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${stage_runtime_command} "-DDEST=$<TARGET_FILE_DIR:${target}>"
                "-DSTRICT=${HELIX_REQUIRE_RUNTIME}" -P "${stage_runtime_script}"
            VERBATIM)
    endif()
    if(HELIX_NATIVE_TRANSLATOR_ON)
        target_sources(${target} PRIVATE translation_packages.cpp)
        helix_translation_deps(${target})
    endif()
endfunction()

foreach(lang IN ITEMS en hu de)
    add_library(helix_lang_${lang} MODULE i18n/module.cpp)
    target_compile_options(helix_lang_${lang} PRIVATE /utf-8)
    target_compile_definitions(helix_lang_${lang} PRIVATE HELIX_CATALOG=${lang})
    set_target_properties(helix_lang_${lang} PROPERTIES OUTPUT_NAME "${lang}"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/languages"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/languages")
endforeach()
add_executable(Helix WIN32 main.cpp i18n/load.cpp)
target_compile_definitions(Helix PRIVATE HELIX_LANGUAGE_MODULES)
add_dependencies(Helix helix_lang_en helix_lang_hu helix_lang_de)
configure_ui(Helix)
include(cpu_ranker.cmake)
if(WIN32)
    # Repair an existing output tree without relinking the UI or building CUDA.
    add_custom_target(helix_runtime
        COMMAND ${stage_runtime_command} "-DDEST=$<TARGET_FILE_DIR:Helix>"
            -DSTRICT=ON -P "${stage_runtime_script}"
        VERBATIM)
endif()
helix_attach_qwen4(Helix)
helix_attach_basalt_backend(Helix)
helix_attach_strata_backend(Helix)
add_executable(helix_settings_focus_test EXCLUDE_FROM_ALL ../tests/settings_focus_test.cpp)
configure_ui(helix_settings_focus_test)
target_sources(helix_settings_focus_test PRIVATE i18n/load.cpp)
target_compile_definitions(helix_settings_focus_test PRIVATE HELIX_LANGUAGE_MODULES)
add_dependencies(helix_settings_focus_test helix_lang_en helix_lang_hu helix_lang_de)

add_executable(helix_artifact_test EXCLUDE_FROM_ALL ../tests/artifact_smoke.cpp)
configure_ui(helix_artifact_test)

add_executable(helix_tools_test EXCLUDE_FROM_ALL ../tests/tools_smoke.cpp)
configure_ui(helix_tools_test)
target_compile_definitions(helix_tools_test PRIVATE HELIX_ARCHIVE_FIXTURE_WRITER)
add_executable(helix_syntax_test EXCLUDE_FROM_ALL ../tests/cod1_syntax_smoke.cpp cod1_syntax.cpp)
target_compile_options(helix_syntax_test PRIVATE /utf-8)
target_compile_definitions(helix_syntax_test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(helix_syntax_test PRIVATE helix_editor)
add_dependencies(helix_syntax_test helix_syntax)

# LANG-01: translation-switch persistence round-trips (restart simulation).
add_executable(helix_prefs_test EXCLUDE_FROM_ALL ../tests/preferences_smoke.cpp)
target_sources(helix_prefs_test PRIVATE backend_registry.cpp)
target_compile_options(helix_prefs_test PRIVATE /utf-8 /W4 /Zc:__cplusplus)
target_compile_definitions(helix_prefs_test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(helix_prefs_test PRIVATE helix_backend_cloud helix_backend_basalt)
helix_attach_strata_backend(helix_prefs_test)

add_executable(HelixOverlay rtss_profile.cpp)
target_link_libraries(HelixOverlay PRIVATE advapi32)
add_dependencies(Helix HelixOverlay helix_agent_cli)
# Basalt loads cuBLAS dynamically. A developer PATH must not be required.
if(WIN32)
    get_filename_component(helix_cuda_root "${CUDA_cublas_LIBRARY}/../../.." ABSOLUTE)
    set(helix_cuda_dlls)
    foreach(lib IN ITEMS cublasLt cublas)
        set(dll "${lib}64_${CUDAToolkit_VERSION_MAJOR}.dll")
        find_file(helix_${lib}_runtime NAMES "${dll}" PATHS
            "${helix_cuda_root}/bin/x64" "${helix_cuda_root}/bin"
            NO_DEFAULT_PATH NO_CACHE REQUIRED)
        list(APPEND helix_cuda_dlls "${helix_${lib}_runtime}")
    endforeach()
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
    include(InstallRequiredSystemLibraries)
    set(helix_crt_dlls)
    foreach(dll IN ITEMS msvcp140 msvcp140_1 vcruntime140 vcruntime140_1)
        if(NOT EXISTS "${MSVC_CRT_DIR}/${dll}.dll")
            message(FATAL_ERROR "Missing Visual C++ redistributable: ${MSVC_CRT_DIR}/${dll}.dll")
        endif()
        list(APPEND helix_crt_dlls "${MSVC_CRT_DIR}/${dll}.dll")
    endforeach()
    add_custom_target(helix_bundle_runtime
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/licenses/cuda"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${helix_cuda_dlls} ${helix_crt_dlls}
            "$<TARGET_FILE:helix_agent_cli>" "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/"
        COMMAND "${CMAKE_COMMAND}" "-DDEST=${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>"
            "-DCUDA_ROOT=${helix_cuda_root}" -P "${CMAKE_SOURCE_DIR}/third_party/licenses.cmake"
        VERBATIM)
    add_dependencies(Helix helix_bundle_runtime)
    file(WRITE "${CMAKE_BINARY_DIR}/helix-cuda-root.txt" "${helix_cuda_root}")
    file(WRITE "${CMAKE_BINARY_DIR}/helix-cuda-major.txt" "${CUDAToolkit_VERSION_MAJOR}")
endif()
if(WIN32 AND HELIX_NATIVE_TRANSLATOR_ON AND CMAKE_BINARY_DIR STREQUAL "${CMAKE_SOURCE_DIR}/build")
    add_custom_command(TARGET Helix POST_BUILD
        COMMAND powershell.exe -NoProfile -ExecutionPolicy Bypass -File "${CMAKE_SOURCE_DIR}/package.ps1"
                -StageOnly -Configuration "$<CONFIG>"
        VERBATIM)
endif()
