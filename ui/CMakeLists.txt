cmake_minimum_required(VERSION 3.30)
project(HelixUI LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)

function(configure_ui target)
    target_sources(${target} PRIVATE artifact.cpp artifact.hpp settings.cpp workspace.hpp preferences.hpp backend_registry.cpp backend_registry.hpp)
    target_compile_definitions(${target} PRIVATE NOMINMAX UNICODE _UNICODE WIN32_LEAN_AND_MEAN)
    target_compile_options(${target} PRIVATE /utf-8 /W4 /Zc:__cplusplus)
    target_include_directories(${target} PRIVATE ../include)
    target_link_libraries(${target} PRIVATE
        helix_imgui
        helix_editor
        helix_imgui_platform
        helix_backend_basalt
        helix_core
        windowscodecs
        dwmapi
        shlwapi
        ole32
        shell32
    )
endfunction()

add_executable(Helix WIN32 main.cpp)
configure_ui(Helix)
add_executable(helix_artifact_test EXCLUDE_FROM_ALL ../tests/artifact_smoke.cpp)
configure_ui(helix_artifact_test)

add_executable(HelixOverlay rtss_profile.cpp)
target_link_libraries(HelixOverlay PRIVATE advapi32)
add_dependencies(Helix HelixOverlay)
