cmake_minimum_required(VERSION 3.30)

set(CMAKE_CUDA_ARCHITECTURES 120 CACHE STRING "Blackwell sm_120" FORCE)
set(BASALT_MODELS "gemma4;qwen35;qwen4exp" CACHE STRING "Models built into Basalt" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)

project(helix_tool VERSION 0.1.0 LANGUAGES C CXX CUDA)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

find_package(CUDAToolkit REQUIRED)

option(HELIX_BUILD_UI "Build native Dear ImGui + Vulkan UI" ON)
add_subdirectory(third_party)

# ---- helix_core (pure C++20, no CUDA / UI dependency) ----------------
add_library(helix_core STATIC
    src/backend/gemma4_dialect.cpp
    src/backend/qwen35_dialect.cpp
    src/core/tool_schema.cpp
    src/core/skills.cpp
    src/core/guardrails.cpp
    src/core/permission_manager.cpp
    src/core/read_tools.cpp
    src/core/web_tools.cpp
    src/core/snapshot_manager.cpp
    src/core/edit_tools.cpp
    src/core/loop_guard.cpp
    src/core/shell_tools.cpp
    src/core/trace_logger.cpp
    src/core/agent_core.cpp
    src/core/git_tools.cpp
)
target_include_directories(helix_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(helix_core PRIVATE libgit2package)
target_compile_features(helix_core PUBLIC cxx_std_20)
if(WIN32)
    target_link_libraries(helix_core PUBLIC shell32 ole32 uuid user32 userenv advapi32 winhttp ws2_32)
    add_executable(helix_history_test EXCLUDE_FROM_ALL tests/history_test.cpp)
    target_include_directories(helix_history_test PRIVATE include)
    target_compile_definitions(helix_history_test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_options(helix_history_test PRIVATE /utf-8 /W4)
    target_link_libraries(helix_history_test PRIVATE ole32 winsqlite3)
    add_executable(helix_web_test EXCLUDE_FROM_ALL tests/web_test.cpp)
    target_link_libraries(helix_web_test PRIVATE helix_core)
    add_executable(helix_shell_test EXCLUDE_FROM_ALL tests/shell_test.cpp)
    target_link_libraries(helix_shell_test PRIVATE helix_core)
    # POL-02: the network-isolation probe run by helix_shell_test, both on the
    # host (control) and inside the AppContainer sandbox (renamed/nested/scripted/build hook).
    add_executable(helix_net_probe EXCLUDE_FROM_ALL tests/net_probe.cpp)
    target_link_libraries(helix_net_probe PRIVATE ws2_32)
    # NET-01 / POL-02: network isolation test that runs probe inside AppContainer via run_cmd
    add_executable(net_test EXCLUDE_FROM_ALL tests/net_test.cpp)
    target_link_libraries(net_test PRIVATE shell32 ole32 uuid user32 advapi32 ws2_32 userenv)
    add_executable(helix_guardrails_test EXCLUDE_FROM_ALL tests/guardrails_test.cpp)
    target_link_libraries(helix_guardrails_test PRIVATE helix_core)
endif()
if(MSVC)
    target_compile_options(helix_core PRIVATE /W4 /utf-8 /Zc:__cplusplus)
endif()

add_executable(helix_read_tools_test EXCLUDE_FROM_ALL tests/read_tools_test.cpp)
target_link_libraries(helix_read_tools_test PRIVATE helix_core)
if(MSVC)
    target_compile_options(helix_read_tools_test PRIVATE /utf-8 /W4)
endif()

# TOOL-03: dual-backend Git inspection compared on a rename/untracked/Unicode/binary fixture.
add_executable(helix_git_test EXCLUDE_FROM_ALL tests/git_inspect_test.cpp)
target_link_libraries(helix_git_test PRIVATE helix_core libgit2package)
if(MSVC)
    target_compile_options(helix_git_test PRIVATE /utf-8 /W4)
endif()

# TOOL-04: libgit2 write-side semantics on fixture repositories
# (stage/unstage/commit/branch, guards, cancellation, conflict handling).
add_executable(helix_git_change_test EXCLUDE_FROM_ALL tests/git_change_test.cpp)
target_link_libraries(helix_git_change_test PRIVATE helix_core libgit2package)
if(MSVC)
    target_compile_options(helix_git_change_test PRIVATE /utf-8 /W4)
endif()

add_executable(helix_skills_test EXCLUDE_FROM_ALL tests/skills_test.cpp)
target_link_libraries(helix_skills_test PRIVATE helix_core)

# Qwen4 standalone serving returns before the CLI's raw allocation cleanup.
# Select the HELIX allocator only for these host-side loader translation units.
foreach(loader IN ITEMS weights sessions token_path vision)
    set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/basalt/src/models/qwen4exp/load/${loader}.cpp"
        TARGET_DIRECTORY model_qwen4exp APPEND PROPERTY COMPILE_OPTIONS
        "/FI${CMAKE_CURRENT_SOURCE_DIR}/src/backend/qwen4_allocations.hpp")
endforeach()

# ---- helix_backend_basalt (in-process Basalt ModelAdapter/ModelSession) --
add_library(helix_backend_basalt STATIC
    src/backend/basalt_local_backend.cpp
    src/backend/qwen4_native.cpp
)
target_include_directories(helix_backend_basalt PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(model_qwen4exp PRIVATE CUDA::cuda_driver)
target_link_libraries(helix_backend_basalt
    PUBLIC
        helix_core
    PRIVATE
        models
        tokenizer
        grammar
        core
        platform
        CUDA::cuda_driver
        CUDA::cudart_static
)

# ---- helix_backend_cloud (Azure/OpenAI API backend, API-01) -----
add_library(helix_backend_cloud STATIC
    src/backend/cloud_provider.cpp
    src/backend/azure_backend.cpp  # New: Azure/OpenAI HTTP API implementation
)
target_include_directories(helix_backend_cloud PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/backend
)
target_link_libraries(helix_backend_cloud
    PRIVATE
        helix_core
)

# ---- helix_backend_privacy (API-02: Privacy & Reliability controls) -----
add_library(helix_backend_privacy STATIC
    src/backend/cloud_privacy.cpp  # Privacy redaction, rate limiting, metrics
)
target_include_directories(helix_backend_privacy PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# ---- helix_app_blender (APP-01: Creative application tools) ----
add_library(helix_app_blender STATIC
    app/blender_adapter.cpp  # Blender integration adapter for creative tools
)
target_include_directories(helix_app_blender PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/app
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

if(MSVC)
    target_compile_options(helix_backend_basalt PRIVATE /W4 /utf-8 /Zc:__cplusplus)
endif()

# ---- helix_0b_cli (Phase 0B acceptance & interactive test CLI) --------
add_executable(helix_0b_cli
    src/cli/helix_0b_cli.cpp
)
target_link_libraries(helix_0b_cli PRIVATE
    helix_backend_basalt
    helix_core
)
if(MSVC)
    target_compile_options(helix_0b_cli PRIVATE /W4 /utf-8 /Zc:__cplusplus)
endif()
basalt_embed_manifest(helix_0b_cli)

# ---- helix_0c_cli (Phase 0C schema validator + grammar tool-call tests) -
add_executable(helix_0c_cli
    src/cli/helix_0c_cli.cpp
)
target_link_libraries(helix_0c_cli PRIVATE
    helix_backend_basalt
    helix_core
)
if(MSVC)
    target_compile_options(helix_0c_cli PRIVATE /W4 /utf-8 /Zc:__cplusplus)
endif()
basalt_embed_manifest(helix_0c_cli)

# ---- helix_agent_cli (Phase 1A interactive & self-test Agent CLI) ------
add_executable(helix_agent_cli
    src/cli/helix_agent_cli.cpp
)
target_link_libraries(helix_agent_cli PRIVATE
    helix_backend_basalt
    helix_core
)
if(MSVC)
    target_compile_options(helix_agent_cli PRIVATE /W4 /utf-8 /Zc:__cplusplus)
endif()
basalt_embed_manifest(helix_agent_cli)

function(helix_attach_qwen4 target)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/third_party/basalt/data/profiles/qwen4exp-40x256.prof" "$<TARGET_FILE_DIR:${target}>/qwen4exp-40x256.prof")
endfunction()
add_executable(helix_qwen4_test EXCLUDE_FROM_ALL tests/qwen4_native_test.cpp)
target_link_libraries(helix_qwen4_test PRIVATE helix_backend_basalt CUDA::cudart_static)
basalt_embed_manifest(helix_qwen4_test)
helix_attach_qwen4(helix_qwen4_test)
helix_attach_qwen4(helix_agent_cli)
helix_attach_qwen4(helix_0b_cli)
helix_attach_qwen4(helix_0c_cli)

# ---- Native Dear ImGui + Vulkan UI (Helix.exe) -------------------------

if(HELIX_BUILD_UI)
    add_subdirectory(ui)
endif()
