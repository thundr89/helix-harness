#pragma once
#include <cuda_runtime.h>
#include <cuda.h>
#include <vector>

// Unqualified cudaMalloc in Qwen4's loader only. No macros and no changes
// to Basalt's sources or kernels. The CLI has no active scope and retains
// its original ownership. Some loader paths transfer buffers to RAII
// objects. Compare CUDA allocation IDs so a released or reused address
// can never result in freeing another allocation.
namespace helix {
class Qwen4Allocations {
    struct Buffer { CUdeviceptr ptr; unsigned long long id; };
    std::vector<Buffer> buffers;
public:
    static inline thread_local Qwen4Allocations* current = nullptr;
    cudaStream_t main_stream = nullptr;
    cudaEvent_t hit_done = nullptr;
    Qwen4Allocations() { current = this; }
    Qwen4Allocations(const Qwen4Allocations&) = delete;
    Qwen4Allocations& operator=(const Qwen4Allocations&) = delete;
    ~Qwen4Allocations() {
        current = nullptr;
        if (main_stream) {
            (void)::cudaStreamSynchronize(main_stream);
            (void)::cudaStreamDestroy(main_stream);
        }
        if (hit_done) (void)::cudaEventDestroy(hit_done);
        for (auto it = buffers.rbegin(); it != buffers.rend(); ++it) {
            unsigned long long id = 0;
            if (cuPointerGetAttribute(&id, CU_POINTER_ATTRIBUTE_BUFFER_ID, it->ptr) == CUDA_SUCCESS && id == it->id)
                (void)::cudaFree(reinterpret_cast<void*>(it->ptr));
        }
    }
    void record(void* addr) {
        Buffer b{reinterpret_cast<CUdeviceptr>(addr), 0};
        if (cuPointerGetAttribute(&b.id, CU_POINTER_ATTRIBUTE_BUFFER_ID, b.ptr) == CUDA_SUCCESS)
            buffers.push_back(b);
    }
};
}

namespace basalt::models::qwen4exp::generate {
// Only the single-card path is admitted. No peer stream is created.
inline constexpr auto cudaStreamCreateWithFlags = [](cudaStream_t* out, unsigned flags) {
    auto rc = ::cudaStreamCreateWithFlags(out, flags);
    if (rc == cudaSuccess && helix::Qwen4Allocations::current)
        helix::Qwen4Allocations::current->main_stream = *out;
    return rc;
};
inline constexpr auto cudaEventCreate = [](cudaEvent_t* out) {
    auto rc = ::cudaEventCreate(out);
    if (rc == cudaSuccess && helix::Qwen4Allocations::current)
        helix::Qwen4Allocations::current->hit_done = *out;
    return rc;
};
template<class T> inline cudaError_t cudaMalloc(T** out, size_t size) {
    auto rc = ::cudaMalloc(out, size);
    if (rc == cudaSuccess && helix::Qwen4Allocations::current)
        helix::Qwen4Allocations::current->record(*out);
    return rc;
}
}
