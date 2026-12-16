/* Windows half of the gpu part: run-time loading of d3d11.dll and dxgi.dll (D09 T03 §5).
   Compiled with -include astra_private.h so LoadLibraryW, GetProcAddress, GetModuleHandleW and
   GetModuleFileNameW remap to private import names in libastra_win.a; never includes Windows or
   Direct3D SDK headers and never calls FreeLibrary. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <astra-os/base.h>
#include <astra-os/gpu.h>
#include <astra-os/thread.h>
#include "astra_d3d.h"

#ifdef ASTRA_GPU_TEST_HOOKS
#include "gpu_hooks.h"
#endif

typedef intptr_t (ASTRA_D3D_CALL *astra_win_farproc)(void);

__declspec(dllimport) ASTRA_D3D_HMODULE ASTRA_D3D_CALL GetModuleHandleW(const wchar_t *name);
__declspec(dllimport) uint32_t ASTRA_D3D_CALL GetModuleFileNameW(ASTRA_D3D_HMODULE module, wchar_t *buf, uint32_t size);
__declspec(dllimport) ASTRA_D3D_HMODULE ASTRA_D3D_CALL LoadLibraryW(const wchar_t *name);
__declspec(dllimport) astra_win_farproc ASTRA_D3D_CALL GetProcAddress(ASTRA_D3D_HMODULE module, const char *name);

struct astra_gpu {
    ASTRA_ID3D11Device *device;
    ASTRA_ID3D11DeviceContext *context;
    ASTRA_IDXGIFactory2 *factory;
    uint32_t feature_level;
};

static astra_mutex g_gpu_loader_lock = ASTRA_MUTEX_INIT;
static bool g_d3d11_loaded = false;
static bool g_dxgi_loaded = false;
static PFN_astra_D3D11CreateDevice g_d3d11_create_device = NULL;
static PFN_astra_CreateDXGIFactory1 g_dxgi_create_factory1 = NULL;

/* Loads "<System32>\\<dll_name>" from the already-loaded kernel32.dll directory so LoadLibraryW
   never searches the executable directory or current directory. Self-contained with no helper calls
   so tests/test_seed.py verifies its entire body verbatim alongside literal-basename call sites. */
static ASTRA_D3D_HMODULE astra_gpu_load_system_dll(const wchar_t *dll_name) {
    wchar_t path[512];
    if (!dll_name) return NULL;
    ASTRA_D3D_HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    if (!k32) return NULL;
    uint32_t len = GetModuleFileNameW(k32, path, 512u);
    if (len == 0u || len >= 512u) return NULL;
    size_t slash = (size_t)-1;
    for (size_t i = 0u; i < (size_t)len; i++) {
        if (path[i] == L'\\' || path[i] == L'/') slash = i;
    }
    if (slash == (size_t)-1) return NULL;
    size_t pos = slash + 1u;
    size_t n = 0u;
    while (dll_name[n] != L'\0') n++;
    if (pos + n + 1u > 512u) return NULL;
    for (size_t i = 0u; i <= n; i++) path[pos + i] = dll_name[i];
    return LoadLibraryW(path);
}

#ifdef ASTRA_GPU_TEST_HOOKS
static astra_test_gpu_fault g_gpu_fault = ASTRA_GPU_FAULT_NONE;
static astra_test_gpu_stats g_gpu_stats = {0};

void astra_test_gpu_set_open_fault(astra_test_gpu_fault fault) {
    astra_mutex_lock(&g_gpu_loader_lock);
    g_gpu_fault = fault;
    astra_mutex_unlock(&g_gpu_loader_lock);
}

void astra_test_gpu_reset_loader_cache(void) {
    astra_mutex_lock(&g_gpu_loader_lock);
    g_d3d11_loaded = false;
    g_dxgi_loaded = false;
    g_d3d11_create_device = NULL;
    g_dxgi_create_factory1 = NULL;
    astra_mutex_unlock(&g_gpu_loader_lock);
}

void astra_test_gpu_get_stats(astra_test_gpu_stats *out, bool reset) {
    astra_mutex_lock(&g_gpu_loader_lock);
    if (out) *out = g_gpu_stats;
    if (reset) memset(&g_gpu_stats, 0, sizeof(g_gpu_stats));
    astra_mutex_unlock(&g_gpu_loader_lock);
}

bool astra_test_gpu_has_live_objects(const astra_gpu *gpu, uint32_t *out_feature_level) {
    if (!gpu) return false;
    if (out_feature_level) *out_feature_level = gpu->feature_level;
    return gpu->device != NULL
        && gpu->context != NULL
        && gpu->factory != NULL
        && gpu->feature_level == ASTRA_D3D_FEATURE_LEVEL_11_0;
}

static bool astra_gpu_take_fault(astra_test_gpu_fault expected) {
    astra_mutex_lock(&g_gpu_loader_lock);
    bool matched = (g_gpu_fault == expected);
    if (matched) g_gpu_fault = ASTRA_GPU_FAULT_NONE;
    astra_mutex_unlock(&g_gpu_loader_lock);
    return matched;
}

/* COM vtable spies observe Release() at the real COM vtable dispatch boundary so omitting
   any ASTRA_*_Release call in production fails the balance check. */
typedef struct astra_gpu_dev_spy {
    const ASTRA_ID3D11DeviceVtbl *lpVtbl;
    ASTRA_ID3D11Device *real;
} astra_gpu_dev_spy;

typedef struct astra_gpu_ctx_spy {
    const ASTRA_ID3D11DeviceContextVtbl *lpVtbl;
    ASTRA_ID3D11DeviceContext *real;
} astra_gpu_ctx_spy;

typedef struct astra_gpu_fac_spy {
    const ASTRA_IDXGIFactory2Vtbl *lpVtbl;
    ASTRA_IDXGIFactory2 *real;
} astra_gpu_fac_spy;

static uint32_t ASTRA_D3D_CALL astra_spy_dev_release(ASTRA_ID3D11Device *self) {
    astra_gpu_dev_spy *spy = (astra_gpu_dev_spy *)(void *)self;
    uint32_t rc = ASTRA_ID3D11Device_Release(spy->real);
    astra_mutex_lock(&g_gpu_loader_lock);
    g_gpu_stats.device_released++;
    astra_mutex_unlock(&g_gpu_loader_lock);
    astra_free(spy);
    return rc;
}

static uint32_t ASTRA_D3D_CALL astra_spy_ctx_release(ASTRA_ID3D11DeviceContext *self) {
    astra_gpu_ctx_spy *spy = (astra_gpu_ctx_spy *)(void *)self;
    uint32_t rc = ASTRA_ID3D11DeviceContext_Release(spy->real);
    astra_mutex_lock(&g_gpu_loader_lock);
    g_gpu_stats.context_released++;
    astra_mutex_unlock(&g_gpu_loader_lock);
    astra_free(spy);
    return rc;
}

static uint32_t ASTRA_D3D_CALL astra_spy_fac_release(ASTRA_IDXGIFactory2 *self) {
    astra_gpu_fac_spy *spy = (astra_gpu_fac_spy *)(void *)self;
    uint32_t rc = ASTRA_IDXGIFactory2_Release(spy->real);
    astra_mutex_lock(&g_gpu_loader_lock);
    g_gpu_stats.factory_released++;
    astra_mutex_unlock(&g_gpu_loader_lock);
    astra_free(spy);
    return rc;
}

static const ASTRA_ID3D11DeviceVtbl g_spy_dev_vtbl = { .Release = astra_spy_dev_release };
static const ASTRA_ID3D11DeviceContextVtbl g_spy_ctx_vtbl = { .Release = astra_spy_ctx_release };
static const ASTRA_IDXGIFactory2Vtbl g_spy_fac_vtbl = { .Release = astra_spy_fac_release };

static ASTRA_ID3D11Device *astra_spy_wrap_device(ASTRA_ID3D11Device *real) {
    astra_gpu_dev_spy *spy = (astra_gpu_dev_spy *)astra_alloc(sizeof(*spy));
    if (!spy) return real;
    spy->lpVtbl = &g_spy_dev_vtbl;
    spy->real = real;
    return (ASTRA_ID3D11Device *)(void *)spy;
}

static ASTRA_ID3D11DeviceContext *astra_spy_wrap_context(ASTRA_ID3D11DeviceContext *real) {
    astra_gpu_ctx_spy *spy = (astra_gpu_ctx_spy *)astra_alloc(sizeof(*spy));
    if (!spy) return real;
    spy->lpVtbl = &g_spy_ctx_vtbl;
    spy->real = real;
    return (ASTRA_ID3D11DeviceContext *)(void *)spy;
}

static ASTRA_IDXGIFactory2 *astra_spy_wrap_factory(ASTRA_IDXGIFactory2 *real) {
    astra_gpu_fac_spy *spy = (astra_gpu_fac_spy *)astra_alloc(sizeof(*spy));
    if (!spy) return real;
    spy->lpVtbl = &g_spy_fac_vtbl;
    spy->real = real;
    return (ASTRA_IDXGIFactory2 *)(void *)spy;
}
#endif

static astra_gpu_status astra_gpu_ensure_loaded(
    PFN_astra_D3D11CreateDevice *out_create_device,
    PFN_astra_CreateDXGIFactory1 *out_create_factory) {
    astra_gpu_status status = ASTRA_GPU_OK;
    astra_mutex_lock(&g_gpu_loader_lock);

    /* Load dxgi.dll from System32 before d3d11.dll: d3d11.dll imports dxgi.dll by basename, so
       having System32\dxgi.dll already loaded prevents Windows from resolving it to an app-local decoy. */
    if (!g_dxgi_loaded) {
        bool allow_load = true;
        void *raw_dxgi = NULL;
        ASTRA_D3D_HMODULE dxgi_mod = NULL;
#ifdef ASTRA_GPU_TEST_HOOKS
        g_gpu_stats.load_dxgi_calls++;
        if (g_gpu_fault == ASTRA_GPU_FAULT_LOAD_DXGI) {
            g_gpu_fault = ASTRA_GPU_FAULT_NONE;
            allow_load = false;
        }
#endif
        if (allow_load) {
            ASTRA_D3D_HMODULE loaded_dxgi = astra_gpu_load_system_dll(L"dxgi.dll");
            if (loaded_dxgi) raw_dxgi = (void *)GetProcAddress(loaded_dxgi, "CreateDXGIFactory1");
            dxgi_mod = loaded_dxgi;
        }
        if (!dxgi_mod) {
            status = ASTRA_GPU_NO_DLL;
            goto unlock;
        }
        g_dxgi_loaded = true;
        PFN_astra_CreateDXGIFactory1 fn_dxgi = (PFN_astra_CreateDXGIFactory1)raw_dxgi;
#ifdef ASTRA_GPU_TEST_HOOKS
        g_gpu_stats.lookup_dxgi_calls++;
        if (g_gpu_fault == ASTRA_GPU_FAULT_EXPORT_DXGI) {
            g_gpu_fault = ASTRA_GPU_FAULT_NONE;
            fn_dxgi = NULL;
        }
#endif
        g_dxgi_create_factory1 = fn_dxgi;
    }
    if (!g_dxgi_create_factory1) {
        status = ASTRA_GPU_NO_EXPORT;
        goto unlock;
    }

    if (!g_d3d11_loaded) {
        bool allow_load = true;
        void *raw_d3d = NULL;
        ASTRA_D3D_HMODULE d3d11_mod = NULL;
#ifdef ASTRA_GPU_TEST_HOOKS
        g_gpu_stats.load_d3d11_calls++;
        if (g_gpu_fault == ASTRA_GPU_FAULT_LOAD_D3D11) {
            g_gpu_fault = ASTRA_GPU_FAULT_NONE;
            allow_load = false;
        }
#endif
        if (allow_load) {
            ASTRA_D3D_HMODULE loaded_d3d = astra_gpu_load_system_dll(L"d3d11.dll");
            if (loaded_d3d) raw_d3d = (void *)GetProcAddress(loaded_d3d, "D3D11CreateDevice");
            d3d11_mod = loaded_d3d;
        }
        if (!d3d11_mod) {
            status = ASTRA_GPU_NO_DLL;
            goto unlock;
        }
        g_d3d11_loaded = true;
        PFN_astra_D3D11CreateDevice fn_d3d = (PFN_astra_D3D11CreateDevice)raw_d3d;
#ifdef ASTRA_GPU_TEST_HOOKS
        g_gpu_stats.lookup_d3d11_calls++;
        if (g_gpu_fault == ASTRA_GPU_FAULT_EXPORT_D3D11) {
            g_gpu_fault = ASTRA_GPU_FAULT_NONE;
            fn_d3d = NULL;
        }
#endif
        g_d3d11_create_device = fn_d3d;
    }
    if (!g_d3d11_create_device) {
        status = ASTRA_GPU_NO_EXPORT;
        goto unlock;
    }

    *out_create_device = g_d3d11_create_device;
    *out_create_factory = g_dxgi_create_factory1;

unlock:
    astra_mutex_unlock(&g_gpu_loader_lock);
    return status;
}

astra_gpu_status astra_gpu_open(astra_gpu **out) {
    if (!out) return ASTRA_GPU_INVALID;
    *out = NULL;

    PFN_astra_D3D11CreateDevice fn_create_device = NULL;
    PFN_astra_CreateDXGIFactory1 fn_create_factory = NULL;
    astra_gpu_status load_status = astra_gpu_ensure_loaded(&fn_create_device, &fn_create_factory);
    if (load_status != ASTRA_GPU_OK) return load_status;

    const uint32_t required_level = ASTRA_D3D_FEATURE_LEVEL_11_0;
    uint32_t actual_level = 0u;
    ASTRA_ID3D11Device *device = NULL;
    ASTRA_ID3D11DeviceContext *context = NULL;
    ASTRA_D3D_HRESULT hr = ASTRA_DXGI_ERROR_UNSUPPORTED;

    bool inject_no_fl = false;
#ifdef ASTRA_GPU_TEST_HOOKS
    astra_mutex_lock(&g_gpu_loader_lock);
    g_gpu_stats.create_device_calls++;
    astra_mutex_unlock(&g_gpu_loader_lock);
    inject_no_fl = astra_gpu_take_fault(ASTRA_GPU_FAULT_FEATURE_LEVEL);
#endif

    if (!inject_no_fl) {
        hr = fn_create_device(
            NULL,
            ASTRA_D3D_DRIVER_TYPE_HARDWARE,
            NULL,
            0u,
            &required_level,
            1u,
            ASTRA_D3D11_SDK_VERSION,
            &device,
            &actual_level,
            &context);
    }
    if (ASTRA_D3D_FAILED(hr) || !device || !context || actual_level != ASTRA_D3D_FEATURE_LEVEL_11_0) {
        if (context) {
            ASTRA_ID3D11DeviceContext_Release(context);
            context = NULL;
        }
        if (device) {
            ASTRA_ID3D11Device_Release(device);
            device = NULL;
        }
        actual_level = 0u;
        hr = ASTRA_DXGI_ERROR_UNSUPPORTED;
        if (!inject_no_fl) {
            hr = fn_create_device(
                NULL,
                ASTRA_D3D_DRIVER_TYPE_WARP,
                NULL,
                0u,
                &required_level,
                1u,
                ASTRA_D3D11_SDK_VERSION,
                &device,
                &actual_level,
                &context);
        }
    }
    if (ASTRA_D3D_FAILED(hr) || !device || !context || actual_level != ASTRA_D3D_FEATURE_LEVEL_11_0) {
        if (context) ASTRA_ID3D11DeviceContext_Release(context);
        if (device) ASTRA_ID3D11Device_Release(device);
        return ASTRA_GPU_NO_FEATURE_LEVEL;
    }
#ifdef ASTRA_GPU_TEST_HOOKS
    device = astra_spy_wrap_device(device);
    context = astra_spy_wrap_context(context);
    astra_mutex_lock(&g_gpu_loader_lock);
    g_gpu_stats.device_acquired++;
    g_gpu_stats.context_acquired++;
    astra_mutex_unlock(&g_gpu_loader_lock);
#endif

    ASTRA_IDXGIFactory2 *factory = NULL;
    hr = ASTRA_DXGI_ERROR_UNSUPPORTED;
    bool inject_fac_fail = false;
#ifdef ASTRA_GPU_TEST_HOOKS
    astra_mutex_lock(&g_gpu_loader_lock);
    g_gpu_stats.create_factory_calls++;
    astra_mutex_unlock(&g_gpu_loader_lock);
    inject_fac_fail = astra_gpu_take_fault(ASTRA_GPU_FAULT_FACTORY);
#endif
    if (!inject_fac_fail) {
        hr = fn_create_factory(&ASTRA_IID_IDXGIFactory2, (void **)&factory);
    }
    if (ASTRA_D3D_FAILED(hr) || !factory) {
        if (factory) ASTRA_IDXGIFactory2_Release(factory);
        ASTRA_ID3D11DeviceContext_Release(context);
        ASTRA_ID3D11Device_Release(device);
        return ASTRA_GPU_NO_FEATURE_LEVEL;
    }
#ifdef ASTRA_GPU_TEST_HOOKS
    factory = astra_spy_wrap_factory(factory);
    astra_mutex_lock(&g_gpu_loader_lock);
    g_gpu_stats.factory_acquired++;
    astra_mutex_unlock(&g_gpu_loader_lock);
#endif

    astra_gpu *gpu = NULL;
    bool inject_alloc_fail = false;
#ifdef ASTRA_GPU_TEST_HOOKS
    inject_alloc_fail = astra_gpu_take_fault(ASTRA_GPU_FAULT_ALLOC);
#endif
    if (!inject_alloc_fail) {
        gpu = (astra_gpu *)astra_alloc(sizeof(*gpu));
    }
    if (!gpu) {
        ASTRA_IDXGIFactory2_Release(factory);
        ASTRA_ID3D11DeviceContext_Release(context);
        ASTRA_ID3D11Device_Release(device);
        return ASTRA_GPU_NO_MEMORY;
    }

    gpu->device = device;
    gpu->context = context;
    gpu->factory = factory;
    gpu->feature_level = actual_level;
    *out = gpu;
    return ASTRA_GPU_OK;
}

void astra_gpu_close(astra_gpu *gpu) {
    if (!gpu) return;
    if (gpu->factory) ASTRA_IDXGIFactory2_Release(gpu->factory);
    if (gpu->context) ASTRA_ID3D11DeviceContext_Release(gpu->context);
    if (gpu->device) ASTRA_ID3D11Device_Release(gpu->device);
    gpu->factory = NULL;
    gpu->context = NULL;
    gpu->device = NULL;
    gpu->feature_level = 0u;
    astra_free(gpu);
}
