cmake_minimum_required(VERSION 3.30)
project(HelixUI LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)

add_executable(Helix WIN32 main.cpp settings.cpp workspace.hpp preferences.hpp backend_registry.cpp backend_registry.hpp)
target_compile_definitions(Helix PRIVATE NOMINMAX UNICODE _UNICODE WIN32_LEAN_AND_MEAN)
target_compile_options(Helix PRIVATE /utf-8 /W4 /Zc:__cplusplus)
target_include_directories(Helix PRIVATE ../include)
target_link_libraries(Helix PRIVATE
    helix_imgui
    helix_editor
    helix_imgui_platform
    helix_backend_basalt
    helix_core
    dwmapi
    shlwapi
    ole32
    shell32
)

add_executable(HelixOverlay rtss_profile.cpp)
target_link_libraries(HelixOverlay PRIVATE advapi32)
add_dependencies(Helix HelixOverlay)
