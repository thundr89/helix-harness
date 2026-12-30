if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "Configure the merged project from TOOL: cmake -S . -B build")
endif()

add_executable(HelixOverlay rtss_profile.cpp)
target_link_libraries(HelixOverlay PRIVATE advapi32)

add_executable(Helix WIN32 main.cpp state.hpp view.hpp)
target_compile_definitions(Helix PRIVATE NOMINMAX UNICODE _UNICODE WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(Helix PRIVATE /utf-8 /W4 /Zc:__cplusplus)
endif()
target_link_libraries(Helix PRIVATE
    helix_backend_basalt helix_core
    helix_imgui_platform helix_editor
    dwmapi shlwapi shell32 comdlg32
)
add_dependencies(Helix HelixOverlay)

add_custom_command(TARGET Helix POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${PROJECT_SOURCE_DIR}/third_party/THIRD_PARTY.txt"
        "$<TARGET_FILE_DIR:Helix>/THIRD_PARTY.txt"
    VERBATIM
)
