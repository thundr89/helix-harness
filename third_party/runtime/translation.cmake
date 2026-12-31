# CPU translation runtime. Keep ONNX and SentencePiece private to the adapter.
include_guard(GLOBAL)
set(runtime "${CMAKE_CURRENT_LIST_DIR}")
set(ort "${runtime}/onnxruntime")
set(spm "${runtime}/sentencepiece")
set(HELIX_NATIVE_TRANSLATOR_ON OFF)
foreach(file IN ITEMS "${ort}/include/onnxruntime_cxx_api.h" "${ort}/lib/onnxruntime.lib"
        "${ort}/lib/onnxruntime.dll" "${spm}/include/sentencepiece_processor.h"
        "${spm}/lib/sentencepiece.lib" "${spm}/lib/libprotobuf.lib"
        "${spm}/lib/utf8_validity.lib" "${spm}/lib/utf8_range.lib")
    if(NOT EXISTS "${file}")
        message(STATUS "Native translation disabled, missing ${file}")
        return()
    endif()
endforeach()
file(GLOB absl "${spm}/lib/absl_*.lib")
if(NOT absl)
    message(STATUS "Native translation disabled, missing Abseil libraries")
    return()
endif()
set(HELIX_NATIVE_TRANSLATOR_ON ON)
add_library(helix_opus_mt STATIC "${runtime}/opus_mt/model.cpp")
target_compile_features(helix_opus_mt PUBLIC cxx_std_20)
target_compile_definitions(helix_opus_mt PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(helix_opus_mt PRIVATE /utf-8 /W4 /Zc:__cplusplus)
target_include_directories(helix_opus_mt PUBLIC "${runtime}" PRIVATE "${ort}/include" "${spm}/include")
target_link_libraries(helix_opus_mt PRIVATE "${ort}/lib/onnxruntime.lib"
    "${spm}/lib/sentencepiece.lib" "${spm}/lib/libprotobuf.lib"
    "${spm}/lib/utf8_validity.lib" "${spm}/lib/utf8_range.lib" ${absl})

function(helix_translation_deps target)
    set(dir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    target_link_libraries(${target} PRIVATE helix_translator)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${dir}/onnxruntime/lib/onnxruntime.dll" "$<TARGET_FILE_DIR:${target}>/"
        VERBATIM)
    foreach(dep IN ITEMS onnxruntime sentencepiece)
        file(GLOB notices "${dir}/${dep}/*.txt")
        set(dest "$<TARGET_FILE_DIR:${target}>/licenses/${dep}")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${dest}"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${notices} "${dest}/" VERBATIM)
    endforeach()
endfunction()
