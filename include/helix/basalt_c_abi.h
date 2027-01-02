#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32) && defined(HELIX_BASALT_DLL_EXPORT)
#define HELIX_BASALT_C_API __declspec(dllexport)
#elif defined(_WIN32)
#define HELIX_BASALT_C_API __declspec(dllimport)
#else
#define HELIX_BASALT_C_API
#endif

#define HELIX_BASALT_ABI_VERSION 1

typedef struct HelixBasaltHandle HelixBasaltHandle;

/// Returns 1 to continue streaming, 0 to cancel immediately.
typedef int (*HelixBasaltEventCallback)(const char* event_json, void* user_data);

HELIX_BASALT_C_API int helix_basalt_abi_version(void);
HELIX_BASALT_C_API void helix_basalt_free_string(char* str);

HELIX_BASALT_C_API HelixBasaltHandle* helix_basalt_create(void);
HELIX_BASALT_C_API void helix_basalt_destroy(HelixBasaltHandle* handle);

/// Returns 1 on success, 0 on failure (optional heap-allocated error string in *out_error).
HELIX_BASALT_C_API int helix_basalt_load_model(HelixBasaltHandle* handle,
                                               const char* config_json,
                                               char** out_error);
HELIX_BASALT_C_API void helix_basalt_unload_model(HelixBasaltHandle* handle);
HELIX_BASALT_C_API int helix_basalt_is_loaded(const HelixBasaltHandle* handle);
HELIX_BASALT_C_API void helix_basalt_reset_session(HelixBasaltHandle* handle);

HELIX_BASALT_C_API char* helix_basalt_get_capabilities_json(const HelixBasaltHandle* handle);
HELIX_BASALT_C_API int64_t helix_basalt_get_context_capacity(const HelixBasaltHandle* handle);

/// Returns 1 if token count is available (*out_tokens populated), 0 otherwise.
HELIX_BASALT_C_API int helix_basalt_count_tokens(const HelixBasaltHandle* handle,
                                                 const char* request_json,
                                                 int64_t* out_tokens);

/// Returns 1 on success, 0 on failure. Optional *out_metrics_json and *out_error must be freed with helix_basalt_free_string.
HELIX_BASALT_C_API int helix_basalt_generate_stream(HelixBasaltHandle* handle,
                                                    uint64_t request_id,
                                                    const char* request_json,
                                                    HelixBasaltEventCallback on_event,
                                                    void* user_data,
                                                    char** out_metrics_json,
                                                    char** out_error);

HELIX_BASALT_C_API void helix_basalt_cancel(HelixBasaltHandle* handle, uint64_t request_id);

/// Returns heap-allocated JSON string or NULL if unavailable. Free with helix_basalt_free_string.
HELIX_BASALT_C_API char* helix_basalt_last_metrics_json(const HelixBasaltHandle* handle);
HELIX_BASALT_C_API char* helix_basalt_get_telemetry_json(const HelixBasaltHandle* handle);

/// Returns 1 on success (*out_result_json populated), 0 on failure (*out_error populated).
HELIX_BASALT_C_API int helix_basalt_encode_prompt_tokens(const HelixBasaltHandle* handle,
                                                         const char* request_json,
                                                         char** out_result_json,
                                                         char** out_error);

#ifdef __cplusplus
}
#endif
