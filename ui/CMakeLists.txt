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

function(configure_ui target)
    if(HELIX_FFMPEG_DIR)
        target_compile_definitions(${target} PRIVATE HELIX_FFMPEG_DIR=L\"${HELIX_FFMPEG_DIR}\")
    endif()
    target_sources(${target} PRIVATE tools_panel.cpp local_process.cpp archive.cpp git.cpp media_runtime.cpp artifact.cpp artifact.hpp image_store.cpp image_store.hpp settings.cpp workspace.hpp workspace_index.hpp preferences.hpp backend_registry.cpp backend_registry.hpp stb_textedit_state.hpp cod1_syntax.cpp cod1_syntax.hpp cod1_gsc_calls.inc)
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
        helix_translation_deps(${target})
    endif()
endfunction()

add_executable(Helix WIN32 main.cpp)
configure_ui(Helix)
if(WIN32)
    # Repair an existing output tree without relinking the UI or building CUDA.
    add_custom_target(helix_runtime
        COMMAND ${stage_runtime_command} "-DDEST=$<TARGET_FILE_DIR:Helix>"
            -DSTRICT=ON -P "${stage_runtime_script}"
        VERBATIM)
endif()
helix_http_licenses(Helix)
helix_attach_qwen4(Helix)
add_custom_command(TARGET Helix POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/THIRD_PARTY.txt" "$<TARGET_FILE_DIR:Helix>/"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/libgit2/COPYING" "$<TARGET_FILE_DIR:Helix>/libgit2-COPYING.txt")
add_executable(helix_settings_focus_test EXCLUDE_FROM_ALL ../tests/settings_focus_test.cpp)
configure_ui(helix_settings_focus_test)

add_executable(helix_artifact_test EXCLUDE_FROM_ALL ../tests/artifact_smoke.cpp)
configure_ui(helix_artifact_test)

add_executable(helix_tools_test EXCLUDE_FROM_ALL ../tests/tools_smoke.cpp)
configure_ui(helix_tools_test)

# LANG-01: translation-switch persistence round-trips (restart simulation).
add_executable(helix_prefs_test EXCLUDE_FROM_ALL ../tests/preferences_smoke.cpp)
target_sources(helix_prefs_test PRIVATE backend_registry.cpp)
target_compile_options(helix_prefs_test PRIVATE /utf-8 /W4 /Zc:__cplusplus)
target_compile_definitions(helix_prefs_test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(helix_prefs_test PRIVATE helix_backend_cloud helix_backend_basalt)

add_executable(HelixOverlay rtss_profile.cpp)
target_link_libraries(HelixOverlay PRIVATE advapi32)
add_dependencies(Helix HelixOverlay)
