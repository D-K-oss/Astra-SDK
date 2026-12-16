/* Test-only loader fault and telemetry hooks for src/gpu/gpu_win.c.
   Compiled only when ASTRA_GPU_TEST_HOOKS is defined (AstraOSGpuTest); never linked into shipping targets. */
#pragma once
#include <astra-os/gpu.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum astra_test_gpu_fault {
    ASTRA_GPU_FAULT_NONE = 0,
    ASTRA_GPU_FAULT_LOAD_D3D11 = 1,
    ASTRA_GPU_FAULT_EXPORT_D3D11 = 2,
    ASTRA_GPU_FAULT_LOAD_DXGI = 3,
    ASTRA_GPU_FAULT_EXPORT_DXGI = 4,
    ASTRA_GPU_FAULT_FEATURE_LEVEL = 5,
    ASTRA_GPU_FAULT_FACTORY = 6,
    ASTRA_GPU_FAULT_ALLOC = 7
} astra_test_gpu_fault;

typedef struct astra_test_gpu_stats {
    uint32_t load_d3d11_calls;
    uint32_t lookup_d3d11_calls;
    uint32_t load_dxgi_calls;
    uint32_t lookup_dxgi_calls;
    uint32_t create_device_calls;
    uint32_t create_factory_calls;
    uint32_t device_acquired;
    uint32_t context_acquired;
    uint32_t factory_acquired;
    uint32_t device_released;
    uint32_t context_released;
    uint32_t factory_released;
} astra_test_gpu_stats;

/* Arms one-shot fault injection at the specified loader/creation operation boundary. */
void astra_test_gpu_set_open_fault(astra_test_gpu_fault fault);

/* Resets the cached module/export pointers so subsequent calls re-enter LoadLibraryW/GetProcAddress. */
void astra_test_gpu_reset_loader_cache(void);

/* Copies and optionally zeroes the accumulated loader and COM ownership counters. */
void astra_test_gpu_get_stats(astra_test_gpu_stats *out, bool reset);

/* Returns true when gpu holds a non-null D3D11 device, immediate context, and DXGI factory at feature level 11.0. */
bool astra_test_gpu_has_live_objects(const astra_gpu *gpu, uint32_t *out_feature_level);

#ifdef __cplusplus
}
#endif
