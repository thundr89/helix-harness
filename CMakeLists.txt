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
    src/core/build_triage.cpp
    src/core/change_review.cpp
    src/core/git_triage.cpp
    src/core/shell_tools.cpp
    src/core/trace_logger.cpp
    src/core/connectors.cpp
    src/core/agent_core.cpp
    src/core/git_tools.cpp
)
target_include_directories(helix_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(helix_core PRIVATE libgit2package)
target_compile_features(helix_core PUBLIC cxx_std_20)
if(WIN32)
    target_link_libraries(helix_core PUBLIC shell32 ole32 uuid user32 userenv advapi32 CURL::libcurl ws2_32)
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
    # net_test exercises real denial and path constraints, without contacting external hosts.
    add_executable(net_test EXCLUDE_FROM_ALL tests/net_test.cpp)
    target_link_libraries(net_test PRIVATE helix_core helix_backend_privacy helix_backend_cloud)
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

add_executable(helix_build_triage_test EXCLUDE_FROM_ALL tests/build_triage_test.cpp)
target_link_libraries(helix_build_triage_test PRIVATE helix_core)
if(MSVC)
    target_compile_options(helix_build_triage_test PRIVATE /utf-8 /W4)
endif()

add_executable(helix_change_review_test EXCLUDE_FROM_ALL tests/change_review_test.cpp)
target_link_libraries(helix_change_review_test PRIVATE helix_core)
if(MSVC)
    target_compile_options(helix_change_review_test PRIVATE /utf-8 /W4)
endif()

add_executable(helix_git_triage_test EXCLUDE_FROM_ALL tests/git_triage_test.cpp)
target_link_libraries(helix_git_triage_test PRIVATE helix_core)
if(MSVC)
    target_compile_options(helix_git_triage_test PRIVATE /utf-8 /W4)
endif()

# Qwen4 standalone serving returns before the CLI's raw allocation cleanup.
# Select the HELIX allocator only for these host-side loader translation units.
foreach(loader IN ITEMS weights sessions token_path vision)
    set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/basalt/src/models/qwen4exp/load/${loader}.cpp"
        TARGET_DIRECTORY model_qwen4exp APPEND PROPERTY COMPILE_OPTIONS
        "/FI${CMAKE_CURRENT_SOURCE_DIR}/src/backend/qwen4_allocations.hpp")
endforeach()

# ---- helix_backend_basalt_dll (in-process Basalt CUDA runtime DLL) ------
add_library(helix_backend_basalt_dll SHARED
    src/backend/basalt_dll_entry.cpp
    src/backend/basalt_local_backend.cpp
    src/backend/qwen4_native.cpp
)
set_target_properties(helix_backend_basalt_dll PROPERTIES
    OUTPUT_NAME helix_backend_basalt
    ARCHIVE_OUTPUT_NAME helix_backend_basalt_dll_import
)
target_include_directories(helix_backend_basalt_dll PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_compile_definitions(helix_backend_basalt_dll PRIVATE HELIX_BASALT_DLL_EXPORT)
target_link_libraries(model_qwen4exp PRIVATE CUDA::cuda_driver)

# ---- helix_backend_basalt (thin host-side proxy, no CUDA dependency) ----
add_library(helix_backend_basalt STATIC
    src/backend/basalt_dll_proxy.cpp
)
target_include_directories(helix_backend_basalt PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(helix_backend_basalt
    PUBLIC
        helix_core
)

include(third_party/http.cmake)
target_link_libraries(helix_core PRIVATE nlohmann_json::nlohmann_json)
target_link_libraries(helix_backend_basalt PRIVATE nlohmann_json::nlohmann_json)
target_link_libraries(helix_backend_basalt_dll
    PRIVATE
        helix_core
        nlohmann_json::nlohmann_json
        models
        tokenizer
        grammar
        core
        platform
        CUDA::cuda_driver
        CUDA::cudart
)
add_library(helix_backend_privacy STATIC src/backend/cloud_privacy.cpp)
target_include_directories(helix_backend_privacy PUBLIC include)
target_link_libraries(helix_backend_privacy PRIVATE nlohmann_json::nlohmann_json)
add_library(helix_backend_cloud STATIC src/backend/cloud_provider.cpp)
target_include_directories(helix_backend_cloud PUBLIC include)
target_link_libraries(helix_backend_cloud PRIVATE helix_backend_privacy CURL::libcurl nlohmann_json::nlohmann_json)

if(MSVC)
    target_compile_options(helix_backend_basalt PRIVATE /W4 /utf-8 /Zc:__cplusplus)
    target_compile_options(helix_backend_basalt_dll PRIVATE /W4 /utf-8 /Zc:__cplusplus)
endif()

function(helix_attach_basalt_backend target)
    set(stage helix_basalt_stage)
    if(NOT CMAKE_CURRENT_BINARY_DIR STREQUAL CMAKE_BINARY_DIR)
        set(stage helix_basalt_stage_ui)
    endif()
    if(NOT TARGET ${stage})
        add_custom_target(${stage}
            COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:${target}>"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:helix_backend_basalt_dll>" "$<TARGET_FILE_DIR:${target}>/"
            VERBATIM)
        add_dependencies(${stage} helix_backend_basalt_dll)
    endif()
    add_dependencies(${target} ${stage})
endfunction()

# ---- Strata in-process backend (helix_backend_strata.dll) -----------------
# Opt-in: third_party/strata.cmake only produces the helix_strata_native
# target when a Strata checkout (third_party/strata-source or the
# HELIX_STRATA_SOURCE fallback) is present and the backend patch applies.
# When it is, the adapter joins the thin host proxy library and the PUBLIC
# define reaches every target that links helix_backend_basalt - Helix.exe,
# the CLIs and the tests - through helix/strata_local_backend.hpp.
include(third_party/strata.cmake)
if(TARGET helix_strata_native)
    target_sources(helix_backend_basalt PRIVATE src/backend/strata_local_backend.cpp)
    target_include_directories(helix_backend_basalt PRIVATE ${CUDAToolkit_INCLUDE_DIRS})
    # The adapter parses GGUF metadata and run-config JSON using pure-C++ Basalt
    # helpers (tokenizer + core); no CUDA libraries are pulled into the host.
    target_link_libraries(helix_backend_basalt PRIVATE nlohmann_json::nlohmann_json tokenizer core)
    target_compile_definitions(helix_backend_basalt PUBLIC HELIX_NATIVE_STRATA)
endif()

add_executable(helix_basalt_proxy_test EXCLUDE_FROM_ALL tests/basalt_dll_proxy_test.cpp)
target_link_libraries(helix_basalt_proxy_test PRIVATE helix_backend_basalt)
if(MSVC)
    target_compile_options(helix_basalt_proxy_test PRIVATE /utf-8 /W4)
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
target_link_libraries(helix_agent_cli PRIVATE helix_backend_cloud
    helix_backend_basalt
    helix_core
)
if(MSVC)
    target_compile_options(helix_agent_cli PRIVATE /W4 /utf-8 /Zc:__cplusplus)
endif()
basalt_embed_manifest(helix_agent_cli)
function(helix_http_licenses target)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_SOURCE_DIR}/third_party/curl-COPYING.txt"
            "${CMAKE_SOURCE_DIR}/third_party/nlohmann-json-LICENSE.txt"
            "$<TARGET_FILE_DIR:${target}>/")
endfunction()
helix_http_licenses(helix_agent_cli)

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
helix_attach_basalt_backend(helix_qwen4_test)
helix_attach_basalt_backend(helix_agent_cli)
helix_attach_basalt_backend(helix_0b_cli)
helix_attach_basalt_backend(helix_0c_cli)
# The in-process Strata backend ships as helix_backend_strata.dll beside the
# executable (plus cudart, which the DLL links): same targets as the Basalt
# runtime, so every binary that can reach make_strata_backend() carries it.
helix_attach_strata_backend(helix_agent_cli)
helix_attach_strata_backend(helix_0b_cli)
helix_attach_strata_backend(helix_0c_cli)

# ---- strata_protocol_test (in-process DLL, line protocol end to end) ------
# EXCLUDE_FROM_ALL: it needs a real Qwen4 model pack on disk, so it is never
# part of a default build - build it explicitly to exercise the backend.
if(TARGET helix_strata_native)
    add_executable(strata_protocol_test EXCLUDE_FROM_ALL tests/strata_protocol_smoke.cpp ui/backend_registry.cpp)
    target_link_libraries(strata_protocol_test PRIVATE helix_backend_basalt helix_backend_cloud shell32)
    if(MSVC)
        target_compile_options(strata_protocol_test PRIVATE /W4 /utf-8)
    endif()
    helix_attach_strata_backend(strata_protocol_test)
endif()

# ---- Native Dear ImGui + Vulkan UI (Helix.exe) -------------------------

if(HELIX_BUILD_UI)
    add_subdirectory(ui)
endif()
