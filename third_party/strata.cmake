# Build the Strata engine as helix_backend_strata.dll and run it in-process
# inside the HELIX host (no child process).
#
# The checkout lives at third_party/strata-source (a local clone of the Strata
# repository, gitignored).  third_party/patches/strata-backend-dll.patch is
# applied on top of it - the same idempotent opt-in patch pattern as the
# Basalt Qwen 3.5 patch - and adds the DLL target plus the exit redirection
# hooks that keep a fatal engine stop from ending the host process.
#
# HELIX_STRATA_SOURCE is a fallback for a checkout outside third_party/ (a
# stale build/_deps entry included); the in-tree checkout wins whenever it is
# present.  Without either, the backend simply stays off.

set(HELIX_STRATA_SOURCE "" CACHE PATH "Fallback Strata source checkout (third_party/strata-source wins when present)")
set(strata_source "")
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/strata-source/engine/CMakeLists.txt")
    set(strata_source "${CMAKE_CURRENT_LIST_DIR}/strata-source")
elseif(HELIX_STRATA_SOURCE AND EXISTS "${HELIX_STRATA_SOURCE}/engine/CMakeLists.txt")
    set(strata_source "${HELIX_STRATA_SOURCE}")
endif()

if(strata_source)
    if(NOT WIN32 OR NOT MSVC)
        message(FATAL_ERROR "The HELIX Strata backend currently requires Windows and MSVC")
    endif()
    find_package(Git REQUIRED)

    # Opt-in local patch: the DLL target and the exit redirection.  Applied
    # only while it is not already applied (reverse-check pattern, same as the
    # Basalt patch); a failed apply stops the configure with COMMAND_ERROR_IS_FATAL.
    set(strata_patch "${CMAKE_CURRENT_LIST_DIR}/patches/strata-backend-dll.patch")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${strata_patch}")
    execute_process(COMMAND "${GIT_EXECUTABLE}" apply --reverse --check --ignore-whitespace "${strata_patch}"
        WORKING_DIRECTORY "${strata_source}"
        RESULT_VARIABLE missing ERROR_QUIET)
    if(missing)
        message(STATUS "Applying the HELIX Strata backend patch to ${strata_source}")
        execute_process(COMMAND "${GIT_EXECUTABLE}" apply --ignore-whitespace "${strata_patch}"
            WORKING_DIRECTORY "${strata_source}"
            COMMAND_ERROR_IS_FATAL ANY)
    endif()

    include(ExternalProject)
    set(strata_build "${CMAKE_BINARY_DIR}/strata-engine")
    set(HELIX_STRATA_DLL "${strata_build}/$<CONFIG>/helix_backend_strata.dll")
    ExternalProject_Add(helix_strata_native
        SOURCE_DIR "${strata_source}/engine"
        BINARY_DIR "${strata_build}"
        CMAKE_ARGS
            -DSTRATA_ENABLE_CUDA=ON
            -DSTRATA_GEOMETRY=q4_lite
            -DSTRATA_BUILD_TESTS=OFF
            "-DCMAKE_CUDA_ARCHITECTURES=${CMAKE_CUDA_ARCHITECTURES}"
            -DHELIX_STRATA_BACKEND=ON
        BUILD_COMMAND "${CMAKE_COMMAND}" --build <BINARY_DIR> --config $<CONFIG> --target helix_backend_strata
        BUILD_BYPRODUCTS "${HELIX_STRATA_DLL}"
        BUILD_ALWAYS TRUE
        INSTALL_COMMAND ""
        EXCLUDE_FROM_ALL TRUE
    )

    # The CLI, UI and smoke test must work without a developer CUDA PATH.
    get_filename_component(strata_cuda_root "${CUDA_cublas_LIBRARY}/../../.." ABSOLUTE)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
    include(InstallRequiredSystemLibraries)
    set(strata_runtime "${HELIX_STRATA_DLL}")
    foreach(lib IN ITEMS cudart cublas cublasLt)
        find_file(strata_${lib} NAMES "${lib}64_${CUDAToolkit_VERSION_MAJOR}.dll"
            PATHS "${strata_cuda_root}/bin/x64" "${strata_cuda_root}/bin"
            NO_DEFAULT_PATH NO_CACHE REQUIRED)
        list(APPEND strata_runtime "${strata_${lib}}")
    endforeach()
    foreach(lib IN ITEMS msvcp140 msvcp140_1 msvcp140_atomic_wait vcruntime140 vcruntime140_1)
        list(APPEND strata_runtime "${MSVC_CRT_DIR}/${lib}.dll")
    endforeach()
endif()

# One staging target per output directory, including DLL-only rebuilds.
function(helix_attach_strata_backend target)
    if(TARGET helix_strata_native)
        set(stage helix_strata_stage)
        if(NOT CMAKE_CURRENT_BINARY_DIR STREQUAL CMAKE_BINARY_DIR)
            set(stage helix_strata_stage_ui)
        endif()
        if(NOT TARGET ${stage})
            add_custom_target(${stage}
                COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:${target}>"
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${strata_runtime} "$<TARGET_FILE_DIR:${target}>"
                VERBATIM)
            add_dependencies(${stage} helix_strata_native)
        endif()
        add_dependencies(${target} ${stage})
    endif()
endfunction()

if(TARGET helix_strata_native)
    file(WRITE "${CMAKE_BINARY_DIR}/helix-strata-enabled.txt" "1")
else()
    file(WRITE "${CMAKE_BINARY_DIR}/helix-strata-enabled.txt" "0")
endif()
