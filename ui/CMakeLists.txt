cmake_minimum_required(VERSION 3.30)
project(HelixUI LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)

set(HELIX_FFMPEG_DIR "" CACHE PATH "Optional trusted directory with FFmpeg shared libraries for Basalt video")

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
    target_sources(${target} PRIVATE tools_panel.cpp local_process.cpp archive.cpp git.cpp media_runtime.cpp artifact.cpp artifact.hpp image_store.cpp image_store.hpp settings.cpp workspace.hpp workspace_index.hpp preferences.hpp backend_registry.cpp backend_registry.hpp stb_textedit_state.hpp)
    target_compile_definitions(${target} PRIVATE NOMINMAX UNICODE _UNICODE WIN32_LEAN_AND_MEAN)
    target_compile_options(${target} PRIVATE /utf-8 /W4 /Zc:__cplusplus)
    target_include_directories(${target} PRIVATE ../include ${CMAKE_BINARY_DIR}/stamp)
    add_dependencies(${target} helix_build_stamp)
    target_link_libraries(${target} PRIVATE
        helix_imgui
        helix_editor
        helix_imgui_platform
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
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/runtime/ffmpeg")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/runtime/ffmpeg"
                "$<TARGET_FILE_DIR:${target}>/ffmpeg")
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/runtime/7zip")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/runtime/7zip"
                "$<TARGET_FILE_DIR:${target}>/7zip")
    endif()
    if(HELIX_NATIVE_TRANSLATOR_ON)
        helix_translation_deps(${target})
    endif()
endfunction()

add_executable(Helix WIN32 main.cpp)
configure_ui(Helix)
helix_attach_qwen4(Helix)
add_custom_command(TARGET Helix POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/THIRD_PARTY.txt" "$<TARGET_FILE_DIR:Helix>/"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/libgit2/COPYING" "$<TARGET_FILE_DIR:Helix>/libgit2-COPYING.txt")
add_executable(helix_artifact_test EXCLUDE_FROM_ALL ../tests/artifact_smoke.cpp)
configure_ui(helix_artifact_test)

add_executable(helix_tools_test EXCLUDE_FROM_ALL ../tests/tools_smoke.cpp)
configure_ui(helix_tools_test)

# LANG-01: translation-switch persistence round-trips (restart simulation).
add_executable(helix_prefs_test EXCLUDE_FROM_ALL ../tests/preferences_smoke.cpp)
target_sources(helix_prefs_test PRIVATE backend_registry.cpp)
target_compile_options(helix_prefs_test PRIVATE /utf-8 /W4 /Zc:__cplusplus)
target_compile_definitions(helix_prefs_test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(helix_prefs_test PRIVATE helix_backend_basalt)

add_executable(HelixOverlay rtss_profile.cpp)
target_link_libraries(HelixOverlay PRIVATE advapi32)
add_dependencies(Helix HelixOverlay)
