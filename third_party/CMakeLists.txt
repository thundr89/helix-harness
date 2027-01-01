# All upstream checkouts are pinned by the parent repository's gitlinks.
function(require_submodule path file)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${path}/${file}")
        message(FATAL_ERROR "Missing third_party/${path}. From TOOL run: git submodule update --init --recursive")
    endif()
endfunction()

require_submodule(basalt CMakeLists.txt)
# Qwen 3.5 9B needs both the 4096 dispatch and its CUDA specialization.
find_package(Git REQUIRED)
set(qwen_patch "${CMAKE_CURRENT_SOURCE_DIR}/patches/basalt-qwen35-9b.patch")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${qwen_patch}"
    basalt/src/kernels/cuda/gdn_window.cu basalt/src/kernels/cuda/gdn_window_launch.cuh)
function(check_basalt_patch)
    execute_process(COMMAND "${GIT_EXECUTABLE}" apply --reverse --check "${qwen_patch}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/basalt"
        RESULT_VARIABLE missing ERROR_QUIET)
    if(missing)
        message(STATUS "Applying HELIX Qwen 3.5 9B patch to third_party/basalt")
        execute_process(COMMAND "${GIT_EXECUTABLE}" apply "${qwen_patch}"
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/basalt"
            COMMAND_ERROR_IS_FATAL ANY)
    endif()
endfunction()
check_basalt_patch()
add_subdirectory(basalt)

# libgit2 backs helix_core's read-only Git inspection backend (TOOL-03), so
# it is configured even when the UI is disabled.
require_submodule(libgit2 CMakeLists.txt)
block()
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
    set(BUILD_SHARED_LIBS OFF)
    set(BUILD_CLI OFF)
    set(BUILD_TESTS OFF)
    set(BUILD_EXAMPLES OFF)
    set(USE_BUNDLED_ZLIB ON)
    set(USE_HTTPS OFF CACHE STRING "libgit2 local backend" FORCE)
    set(USE_SSH OFF CACHE STRING "libgit2 local backend" FORCE)
    set(USE_SHA256 Builtin CACHE STRING "libgit2 bundled hash provider" FORCE)
    add_subdirectory(libgit2 EXCLUDE_FROM_ALL)
endblock()
target_include_directories(libgit2package SYSTEM INTERFACE "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/libgit2/include>")

if(NOT HELIX_BUILD_UI)
    return()
endif()

require_submodule(imgui imgui.cpp)
require_submodule(ImGuiColorTextEdit TextEditor.cpp)
if(NOT DEFINED ENV{VULKAN_SDK} AND NOT DEFINED Vulkan_ROOT)
    file(GLOB _vk_sdks "C:/VulkanSDK/*")
    list(SORT _vk_sdks COMPARE NATURAL ORDER DESCENDING)
    foreach(sdk IN LISTS _vk_sdks)
        if(EXISTS "${sdk}/Include/vulkan/vulkan.h" AND EXISTS "${sdk}/Lib/vulkan-1.lib")
            set(Vulkan_ROOT "${sdk}")
            break()
        endif()
    endforeach()
endif()
find_package(Vulkan REQUIRED)

add_library(helix_imgui STATIC
    imgui/imgui.cpp
    imgui/imgui_draw.cpp
    imgui/imgui_tables.cpp
    imgui/imgui_widgets.cpp
    imgui/misc/cpp/imgui_stdlib.cpp
)
target_include_directories(helix_imgui SYSTEM PUBLIC imgui imgui/misc/cpp)


set(editor_dir "${CMAKE_CURRENT_BINARY_DIR}/editor")
set(editor_patch "${CMAKE_CURRENT_SOURCE_DIR}/patches/editor-shift.patch")
file(MAKE_DIRECTORY "${editor_dir}/staging")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${editor_patch}" ImGuiColorTextEdit/TextEditor.cpp)
set(replace_patch "${CMAKE_CURRENT_SOURCE_DIR}/patches/editor-replace.patch")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${replace_patch}" ImGuiColorTextEdit/TextEditor.h)
file(READ ImGuiColorTextEdit/TextEditor.h editor_header)
file(WRITE "${editor_dir}/staging/TextEditor.h" "${editor_header}")
file(READ ImGuiColorTextEdit/TextEditor.cpp editor_source)
file(WRITE "${editor_dir}/staging/TextEditor.cpp" "${editor_source}")
execute_process(COMMAND "${CMAKE_COMMAND}" -E env "GIT_CEILING_DIRECTORIES=${CMAKE_CURRENT_BINARY_DIR}"
    "${GIT_EXECUTABLE}" apply --no-index --whitespace=nowarn "${editor_patch}"
    WORKING_DIRECTORY "${editor_dir}/staging" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" -E env "GIT_CEILING_DIRECTORIES=${CMAKE_CURRENT_BINARY_DIR}"
    "${GIT_EXECUTABLE}" apply --no-index --whitespace=nowarn "${replace_patch}"
    WORKING_DIRECTORY "${editor_dir}/staging" COMMAND_ERROR_IS_FATAL ANY)
configure_file("${editor_dir}/staging/TextEditor.h" "${editor_dir}/TextEditor.h" COPYONLY)
configure_file("${editor_dir}/staging/TextEditor.cpp" "${editor_dir}/TextEditor.cpp" COPYONLY)
file(READ "${editor_dir}/TextEditor.cpp" patched_source)
if(NOT patched_source MATCHES "IDE-01: Shift")
    message(FATAL_ERROR "Editor selection patch did not apply")
endif()
# Empty block delimiters otherwise match every byte in plain text and Python.
string(REPLACE "!withinSingleLineComment && currentIndex + startStr.size()" "!startStr.empty() && !withinSingleLineComment && currentIndex + startStr.size()" patched_source "${patched_source}")
string(REPLACE "if (currentIndex + 1 >= (int)endStr.size()" "if (!endStr.empty() && currentIndex + 1 >= (int)endStr.size()" patched_source "${patched_source}")
file(WRITE "${editor_dir}/TextEditor.cpp" "${patched_source}")
add_library(helix_editor STATIC "${editor_dir}/TextEditor.cpp")
target_include_directories(helix_editor SYSTEM PUBLIC "${editor_dir}" ImGuiColorTextEdit)
target_link_libraries(helix_editor PUBLIC helix_imgui)

add_library(helix_imgui_platform STATIC
    imgui/backends/imgui_impl_win32.cpp
    imgui/backends/imgui_impl_vulkan.cpp
    imgui_win32_vulkan/imgui_window.cpp
)
target_include_directories(helix_imgui_platform PUBLIC imgui_win32_vulkan PRIVATE imgui/backends)
target_link_libraries(helix_imgui_platform PUBLIC helix_imgui PRIVATE Vulkan::Vulkan dwmapi)
target_compile_definitions(helix_imgui_platform PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)

if(MSVC)
    foreach(dep IN ITEMS helix_imgui helix_editor helix_imgui_platform)
        target_compile_options(${dep} PRIVATE /MP /utf-8)
    endforeach()
endif()
