# Native, CPU-only search reranker. Never fetch model data during a build.
set(HELIX_RANKER_DIR "${CMAKE_BINARY_DIR}/cpu-ranker/multi" CACHE PATH "Pinned multilingual MiniLM files")
set(rank_files "${HELIX_RANKER_DIR}/model_quint8_avx2.onnx" "${HELIX_RANKER_DIR}/sentencepiece.bpe.model")
file(WRITE "${CMAKE_BINARY_DIR}/helix-ranker-enabled.txt" "0")
if(NOT HELIX_NATIVE_TRANSLATOR_ON)
    return()
endif()
foreach(path IN LISTS rank_files)
    if(NOT EXISTS "${path}")
        message(STATUS "CPU ranker disabled. Run python dev/cpu_agent/models.py and configure again.")
        return()
    endif()
endforeach()
add_executable(helix_cpu_ranker ../src/cli/cpu_ranker.cpp)
target_compile_definitions(helix_cpu_ranker PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(helix_cpu_ranker PRIVATE /utf-8 /bigobj)
target_include_directories(helix_cpu_ranker PRIVATE "${ort}/include" "${spm}/include")
target_link_libraries(helix_cpu_ranker PRIVATE nlohmann_json::nlohmann_json bcrypt helix_opus_mt)
add_custom_target(helix_rank_assets
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/ranker"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${rank_files} "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/ranker/"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${ort}/lib/onnxruntime.dll" "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/"
    VERBATIM)
add_dependencies(helix_cpu_ranker helix_rank_assets)
add_dependencies(Helix helix_cpu_ranker)
target_compile_definitions(Helix PRIVATE HELIX_CPU_RANKER)
file(WRITE "${CMAKE_BINARY_DIR}/helix-ranker-enabled.txt" "1")

add_executable(helix_cpu_ranker_test EXCLUDE_FROM_ALL ../tests/cpu_ranker_test.cpp)
target_link_libraries(helix_cpu_ranker_test PRIVATE helix_core)
add_dependencies(helix_cpu_ranker_test helix_cpu_ranker)
