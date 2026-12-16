/* Exercises astra_gpu_open / astra_gpu_close, status helpers, operation-boundary faults,
   COM release balance, and bounded process-lifetime module loading (D09 T03 §5). */
#include <astra-os/base.h>
#include <astra-os/gpu.h>
#include "../../src/gpu/gpu_hooks.h"
#include <stdbool.h>
#include <stdint.h>

static bool str_eq(const char *a, const char *b) {
    if (!a || !b) return false;
    while (*a && *b) {
        if (*a != *b) return false;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static int fail(const char *msg) {
    astra_print("FAIL: ");
    astra_print(msg);
    astra_print("\n");
    return 1;
}

static int check_status_helpers(void) {
    if (!str_eq(astra_gpu_status_name(ASTRA_GPU_OK), "ok")) return fail("name ASTRA_GPU_OK");
    if (!str_eq(astra_gpu_status_name(ASTRA_GPU_NO_DLL), "no_dll")) return fail("name ASTRA_GPU_NO_DLL");
    if (!str_eq(astra_gpu_status_name(ASTRA_GPU_NO_EXPORT), "no_export")) return fail("name ASTRA_GPU_NO_EXPORT");
    if (!str_eq(astra_gpu_status_name(ASTRA_GPU_NO_FEATURE_LEVEL), "no_feature_level")) return fail("name ASTRA_GPU_NO_FEATURE_LEVEL");
    if (!str_eq(astra_gpu_status_name(ASTRA_GPU_NO_MEMORY), "no_memory")) return fail("name ASTRA_GPU_NO_MEMORY");
    if (!str_eq(astra_gpu_status_name(ASTRA_GPU_INVALID), "invalid")) return fail("name ASTRA_GPU_INVALID");
    if (!str_eq(astra_gpu_status_name((astra_gpu_status)99), "unknown")) return fail("name out-of-range +99");
    if (!str_eq(astra_gpu_status_name((astra_gpu_status)-1), "unknown")) return fail("name out-of-range -1");

    if (astra_gpu_status_is_no_gpu(ASTRA_GPU_OK)) return fail("is_no_gpu ASTRA_GPU_OK");
    if (!astra_gpu_status_is_no_gpu(ASTRA_GPU_NO_DLL)) return fail("is_no_gpu ASTRA_GPU_NO_DLL");
    if (!astra_gpu_status_is_no_gpu(ASTRA_GPU_NO_EXPORT)) return fail("is_no_gpu ASTRA_GPU_NO_EXPORT");
    if (!astra_gpu_status_is_no_gpu(ASTRA_GPU_NO_FEATURE_LEVEL)) return fail("is_no_gpu ASTRA_GPU_NO_FEATURE_LEVEL");
    if (astra_gpu_status_is_no_gpu(ASTRA_GPU_NO_MEMORY)) return fail("is_no_gpu ASTRA_GPU_NO_MEMORY");
    if (astra_gpu_status_is_no_gpu(ASTRA_GPU_INVALID)) return fail("is_no_gpu ASTRA_GPU_INVALID");
    if (astra_gpu_status_is_no_gpu((astra_gpu_status)99)) return fail("is_no_gpu +99");
    if (astra_gpu_status_is_no_gpu((astra_gpu_status)-1)) return fail("is_no_gpu -1");
    return 0;
}

int astra_main(void) {
    if (check_status_helpers() != 0) return 1;

    astra_gpu *sentinel = (astra_gpu *)(uintptr_t)0x1234u;
    astra_test_gpu_stats st;

    /* 1. Null argument and null close contract. */
    astra_test_gpu_get_stats(&st, true);
    if (astra_gpu_open(NULL) != ASTRA_GPU_INVALID) return fail("astra_gpu_open(NULL) != ASTRA_GPU_INVALID");
    astra_gpu_close(NULL);
    astra_test_gpu_get_stats(&st, true);
    if (st.load_d3d11_calls != 0 || st.device_released != 0 || st.context_released != 0 || st.factory_released != 0) {
        return fail("null open/close touched loader or COM");
    }

    /* 2. dxgi.dll load failure stops before dxgi lookup, d3d11.dll, and device creation. */
    astra_test_gpu_reset_loader_cache();
    astra_test_gpu_get_stats(&st, true);
    astra_test_gpu_set_open_fault(ASTRA_GPU_FAULT_LOAD_DXGI);
    astra_gpu *g = sentinel;
    if (astra_gpu_open(&g) != ASTRA_GPU_NO_DLL) return fail("FAULT_LOAD_DXGI status");
    if (g != NULL) return fail("FAULT_LOAD_DXGI did not clear *out");
    astra_test_gpu_get_stats(&st, true);
    if (st.load_dxgi_calls != 1 || st.lookup_dxgi_calls != 0 || st.load_d3d11_calls != 0 || st.create_device_calls != 0) {
        return fail("FAULT_LOAD_DXGI did not stop before next operation");
    }

    /* 3. CreateDXGIFactory1 export lookup failure stops before d3d11.dll and does not reload on retry. */
    astra_test_gpu_reset_loader_cache();
    astra_test_gpu_set_open_fault(ASTRA_GPU_FAULT_EXPORT_DXGI);
    g = sentinel;
    if (astra_gpu_open(&g) != ASTRA_GPU_NO_EXPORT) return fail("FAULT_EXPORT_DXGI status");
    if (g != NULL) return fail("FAULT_EXPORT_DXGI did not clear *out");
    astra_test_gpu_get_stats(&st, true);
    if (st.load_dxgi_calls != 1 || st.lookup_dxgi_calls != 1 || st.load_d3d11_calls != 0 || st.create_device_calls != 0) {
        return fail("FAULT_EXPORT_DXGI did not stop before next operation");
    }
    g = sentinel;
    if (astra_gpu_open(&g) != ASTRA_GPU_NO_EXPORT || g != NULL) return fail("FAULT_EXPORT_DXGI retry status");
    astra_test_gpu_get_stats(&st, true);
    if (st.load_dxgi_calls != 0 || st.load_d3d11_calls != 0) {
        return fail("FAULT_EXPORT_DXGI retry reloaded dxgi.dll");
    }

    /* 4. d3d11.dll load failure stops before d3d11 lookup and device creation. */
    astra_test_gpu_reset_loader_cache();
    astra_test_gpu_set_open_fault(ASTRA_GPU_FAULT_LOAD_D3D11);
    g = sentinel;
    if (astra_gpu_open(&g) != ASTRA_GPU_NO_DLL) return fail("FAULT_LOAD_D3D11 status");
    if (g != NULL) return fail("FAULT_LOAD_D3D11 did not clear *out");
    astra_test_gpu_get_stats(&st, true);
    if (st.load_dxgi_calls != 1 || st.lookup_dxgi_calls != 1 || st.load_d3d11_calls != 1 || st.lookup_d3d11_calls != 0 || st.create_device_calls != 0) {
        return fail("FAULT_LOAD_D3D11 did not stop before next operation");
    }

    /* 5. D3D11CreateDevice export lookup failure stops before device creation and does not reload on retry. */
    astra_test_gpu_reset_loader_cache();
    astra_test_gpu_set_open_fault(ASTRA_GPU_FAULT_EXPORT_D3D11);
    g = sentinel;
    if (astra_gpu_open(&g) != ASTRA_GPU_NO_EXPORT) return fail("FAULT_EXPORT_D3D11 status");
    if (g != NULL) return fail("FAULT_EXPORT_D3D11 did not clear *out");
    astra_test_gpu_get_stats(&st, true);
    if (st.load_d3d11_calls != 1 || st.lookup_d3d11_calls != 1 || st.create_device_calls != 0) {
        return fail("FAULT_EXPORT_D3D11 did not stop before next operation");
    }
    g = sentinel;
    if (astra_gpu_open(&g) != ASTRA_GPU_NO_EXPORT || g != NULL) return fail("FAULT_EXPORT_D3D11 retry status");
    astra_test_gpu_get_stats(&st, true);
    if (st.load_dxgi_calls != 0 || st.load_d3d11_calls != 0) {
        return fail("FAULT_EXPORT_D3D11 retry reloaded d3d11.dll");
    }
    /* Restore clean loader cache before testing device/factory/alloc paths. */
    astra_test_gpu_reset_loader_cache();

    /* 6. Feature-level / device-create failure stops before factory creation. */
    astra_test_gpu_set_open_fault(ASTRA_GPU_FAULT_FEATURE_LEVEL);
    g = sentinel;
    if (astra_gpu_open(&g) != ASTRA_GPU_NO_FEATURE_LEVEL) return fail("FAULT_FEATURE_LEVEL status");
    if (g != NULL) return fail("FAULT_FEATURE_LEVEL did not clear *out");
    astra_test_gpu_get_stats(&st, true);
    if (st.create_device_calls != 1 || st.create_factory_calls != 0 || st.device_acquired != 0) {
        return fail("FAULT_FEATURE_LEVEL did not stop before factory");
    }

    /* 7. Factory creation partial failure releases acquired device and context. */
    astra_test_gpu_set_open_fault(ASTRA_GPU_FAULT_FACTORY);
    g = sentinel;
    if (astra_gpu_open(&g) != ASTRA_GPU_NO_FEATURE_LEVEL) return fail("FAULT_FACTORY status");
    if (g != NULL) return fail("FAULT_FACTORY did not clear *out");
    astra_test_gpu_get_stats(&st, true);
    if (st.device_acquired != 1 || st.context_acquired != 1 || st.device_released != 1 || st.context_released != 1 || st.factory_acquired != 0) {
        return fail("FAULT_FACTORY leaked device or context");
    }

    /* 8. Allocation failure releases acquired device, context and factory and returns ASTRA_GPU_NO_MEMORY. */
    astra_test_gpu_set_open_fault(ASTRA_GPU_FAULT_ALLOC);
    g = sentinel;
    if (astra_gpu_open(&g) != ASTRA_GPU_NO_MEMORY) return fail("FAULT_ALLOC status");
    if (g != NULL) return fail("FAULT_ALLOC did not clear *out");
    astra_test_gpu_get_stats(&st, true);
    if (st.device_acquired != 1 || st.context_acquired != 1 || st.factory_acquired != 1 ||
        st.device_released != 1 || st.context_released != 1 || st.factory_released != 1) {
        return fail("FAULT_ALLOC leaked COM objects");
    }

    /* 9. Real Windows D3D11CreateDevice (feature level 11.0) + CreateDXGIFactory1, balanced close,
          bounded process-lifetime module cache, and reopen after a device-creation failure. */
    astra_test_gpu_reset_loader_cache();
    astra_test_gpu_get_stats(&st, true);
    g = NULL;
    if (astra_gpu_open(&g) != ASTRA_GPU_OK) return fail("real astra_gpu_open #1 failed");
    uint32_t fl = 0u;
    if (!astra_test_gpu_has_live_objects(g, &fl) || fl != 0xb000u) {
        astra_gpu_close(g);
        return fail("real astra_gpu_open #1 missing live 11.0 objects");
    }
    astra_gpu_close(g);
    astra_test_gpu_get_stats(&st, true);
    if (st.load_d3d11_calls != 1 || st.load_dxgi_calls != 1 ||
        st.device_acquired != 1 || st.device_released != 1 ||
        st.context_acquired != 1 || st.context_released != 1 ||
        st.factory_acquired != 1 || st.factory_released != 1) {
        return fail("real open/close #1 counts unbalanced");
    }

    /* Transient device-creation failure must not poison later opens, and cached modules are not reloaded. */
    astra_test_gpu_set_open_fault(ASTRA_GPU_FAULT_FEATURE_LEVEL);
    g = sentinel;
    if (astra_gpu_open(&g) != ASTRA_GPU_NO_FEATURE_LEVEL || g != NULL) return fail("transient feature-level failure");

    g = NULL;
    if (astra_gpu_open(&g) != ASTRA_GPU_OK) return fail("reopen after device-creation failure");
    fl = 0u;
    if (!astra_test_gpu_has_live_objects(g, &fl) || fl != 0xb000u) {
        astra_gpu_close(g);
        return fail("reopen missing live 11.0 objects");
    }
    astra_gpu_close(g);
    astra_test_gpu_get_stats(&st, true);
    if (st.load_d3d11_calls != 0 || st.load_dxgi_calls != 0 ||
        st.lookup_d3d11_calls != 0 || st.lookup_dxgi_calls != 0 ||
        st.device_acquired != 1 || st.device_released != 1 ||
        st.context_acquired != 1 || st.context_released != 1 ||
        st.factory_acquired != 1 || st.factory_released != 1) {
        return fail("reopen reloaded modules or leaked COM objects");
    }

    astra_print("gpu-loader-test ok\n");
    return 0;
}
