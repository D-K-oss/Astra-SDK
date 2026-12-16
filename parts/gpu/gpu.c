/* Portable half of the gpu part: status names and CPU-fallback classification. */
#include <astra-os/gpu.h>

const char *astra_gpu_status_name(astra_gpu_status status) {
    switch (status) {
    case ASTRA_GPU_OK:
        return "ok";
    case ASTRA_GPU_NO_DLL:
        return "no_dll";
    case ASTRA_GPU_NO_EXPORT:
        return "no_export";
    case ASTRA_GPU_NO_FEATURE_LEVEL:
        return "no_feature_level";
    case ASTRA_GPU_NO_MEMORY:
        return "no_memory";
    case ASTRA_GPU_INVALID:
        return "invalid";
    default:
        return "unknown";
    }
}

bool astra_gpu_status_is_no_gpu(astra_gpu_status status) {
    return status == ASTRA_GPU_NO_DLL
        || status == ASTRA_GPU_NO_EXPORT
        || status == ASTRA_GPU_NO_FEATURE_LEVEL;
}
