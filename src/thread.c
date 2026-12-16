/* Threads, locks, condition variables, once, thread-local keys and clocks (D07 T01 §17).
   The only place threading reaches the system. On _WIN32 it uses tier 0 kernel32.dll functions from
   abi/tiers.json, declared here without a Windows header; elsewhere a POSIX backend runs the same interface,
   which is the test host (ThreadSanitizer) and this service's fake. Moved from parts/cxx/threading.c, which is
   now an adapter over this interface. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <astra-os/base.h>
#include <astra-os/thread.h>
#include "thread_hooks.h"

#ifndef _WIN32
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdlib.h>
#include <time.h>
#if defined(__linux__) && defined(ASTRA_THREADING_TEST_HOOKS)
#include <sys/syscall.h>
#include <unistd.h>
#endif
#endif

#define ASTRA_WAIT_OK      0
#define ASTRA_WAIT_TIMEOUT 1
#define ASTRA_WAIT_ERROR   2
#define ASTRA_WAIT_NOMEM   3

/* The longest finite system wait step, in milliseconds (strictly below UINT32_MAX - 1 so the largest
   finite timeout splits into multiple finite steps and never approaches the system's infinite value). */
#define ASTRA_MS_CHUNK_MAX 0x7FFFFFFFu
#define ASTRA_OS_INFINITE  0xFFFFFFFFu

#ifdef ASTRA_THREADING_TEST_HOOKS
static void *astra_thr_alloc(size_t n) {
    if (g_astra_thread_hooks.fail_alloc) return NULL;
    void *p = astra_alloc(n);
    if (p) __atomic_fetch_add(&g_astra_thread_hooks.alloc_count, 1ULL, __ATOMIC_RELAXED);
    return p;
}

static void astra_thr_free(void *p) {
    if (p) {
        __atomic_fetch_add(&g_astra_thread_hooks.free_count, 1ULL, __ATOMIC_RELAXED);
        astra_free(p);
    }
}
#else
static void *astra_thr_alloc(size_t n) { return astra_alloc(n); }
static void astra_thr_free(void *p) { astra_free(p); }
#endif

/* A thread's control block, shared by its handle and the running thread, so the thread's number stays
   unambiguous after the system thread has ended. */
struct astra_thread {
    uintptr_t os_handle;
    uint64_t unique_id;
    uint32_t os_tid;
    uint32_t refs;
    void (*routine)(void *);
    void *context;
    struct astra_thread *fallback_next;
};

static uint64_t g_astra_next_unique_tid = 1ULL;
static void (*g_astra_emutls_exit_hook)(void) = NULL;

/* Run at each SDK thread's end before its keys' destructors (parts/cxx/tls.c drains emulated TLS here). */
void __astra_set_emutls_exit_hook(void (*fn)(void)) {
    __atomic_store_n(&g_astra_emutls_exit_hook, fn, __ATOMIC_RELEASE);
}

static void astra_thread_release(struct astra_thread *t) {
    if (__atomic_sub_fetch(&t->refs, 1u, __ATOMIC_ACQ_REL) == 0u) {
        astra_thr_free(t);
    }
}

static void astra_thread_run_body(struct astra_thread *t) {
    void (*routine)(void *) = t->routine;
    void *context = t->context;
    routine(context);
    void (*emutls_exit)(void) = __atomic_load_n(&g_astra_emutls_exit_hook, __ATOMIC_ACQUIRE);
    if (emutls_exit) emutls_exit();
}

/* -------------------------------------------------------------------------- */
/* System backend: Windows tier 0 kernel32.dll                                */
/* -------------------------------------------------------------------------- */
#ifdef _WIN32

typedef void *astra_win_handle;
typedef unsigned long astra_win_dword;
typedef int astra_win_bool;
typedef unsigned char astra_win_boolean;
typedef struct { astra_win_dword lo; astra_win_dword hi; } astra_win_filetime;
typedef struct { long long quad; } astra_win_large_int;

typedef astra_win_bool (*astra_win_init_once_fn)(uintptr_t *, void *, void **);
typedef astra_win_dword (*astra_win_thread_fn)(void *);
typedef void (*astra_win_fls_fn)(void *);

/* SRWLOCK, CONDITION_VARIABLE and INIT_ONCE are one pointer-sized word; they are declared as uintptr_t here,
   which has the same size and calling convention. */
__declspec(dllimport) void AcquireSRWLockExclusive(uintptr_t *lock);
__declspec(dllimport) astra_win_boolean TryAcquireSRWLockExclusive(uintptr_t *lock);
__declspec(dllimport) void ReleaseSRWLockExclusive(uintptr_t *lock);
__declspec(dllimport) astra_win_bool SleepConditionVariableSRW(uintptr_t *cv, uintptr_t *lock, astra_win_dword ms, astra_win_dword flags);
__declspec(dllimport) void WakeConditionVariable(uintptr_t *cv);
__declspec(dllimport) void WakeAllConditionVariable(uintptr_t *cv);
__declspec(dllimport) astra_win_bool InitOnceExecuteOnce(uintptr_t *once, astra_win_init_once_fn fn, void *param, void **ctx);
__declspec(dllimport) astra_win_handle CreateThread(void *sec, size_t stack, astra_win_thread_fn fn, void *param, astra_win_dword flags, astra_win_dword *tid);
__declspec(dllimport) astra_win_dword WaitForSingleObject(astra_win_handle h, astra_win_dword ms);
__declspec(dllimport) astra_win_bool CloseHandle(astra_win_handle h);
__declspec(dllimport) astra_win_dword GetCurrentThreadId(void);
__declspec(dllimport) astra_win_bool SwitchToThread(void);
__declspec(dllimport) void Sleep(astra_win_dword ms);
__declspec(dllimport) astra_win_dword GetLastError(void);
__declspec(dllimport) void GetSystemTimeAsFileTime(astra_win_filetime *ft);
__declspec(dllimport) astra_win_bool QueryPerformanceCounter(astra_win_large_int *cnt);
__declspec(dllimport) astra_win_bool QueryPerformanceFrequency(astra_win_large_int *freq);
__declspec(dllimport) astra_win_dword FlsAlloc(astra_win_fls_fn cb);
__declspec(dllimport) void *FlsGetValue(astra_win_dword idx);
__declspec(dllimport) astra_win_bool FlsSetValue(astra_win_dword idx, void *val);

#define ASTRA_WIN_WAIT_OBJECT_0  0x00000000u
#define ASTRA_WIN_WAIT_TIMEOUT   0x00000102u
#define ASTRA_WIN_ERROR_TIMEOUT  1460u
#define ASTRA_WIN_FLS_INVALID    0xFFFFFFFFu

static uintptr_t g_astra_tid_fls_once = 0;
static astra_win_dword g_astra_tid_fls_key = ASTRA_WIN_FLS_INVALID;
static uintptr_t g_astra_fallback_srw = 0;
static struct astra_thread *g_astra_fallback_head = NULL;

/* Static fallback table for host-created Windows threads when FLS is unavailable.
   Tier 0 has no non-FLS exit hook for host-created threads, so entries avoid heap allocation
   (surviving simultaneous FLS exhaustion and OOM with zero lifetime heap leak) and match both
   native_tid and TEB StackBase (gs:8) so a reused native_tid on a new stack never inherits an
   exited host thread's public ID. */
#define ASTRA_NONWORKER_FB_CAP 256u
struct astra_nonworker_slot {
    uint32_t native_tid;
    uintptr_t stack_base;
    uint64_t unique_id;
};
static struct astra_nonworker_slot g_astra_nonworker_fb[ASTRA_NONWORKER_FB_CAP];

static uintptr_t astra_win_current_stack_base(void) {
    uintptr_t base = 0u;
    __asm__("movq %%gs:8, %0" : "=r"(base));
    return base;
}

static uint64_t astra_win_nonworker_fb_find(uint32_t native_tid, uintptr_t stack_base, bool remove) {
    uint64_t found = 0ULL;
    AcquireSRWLockExclusive(&g_astra_fallback_srw);
    for (size_t i = 0u; i < ASTRA_NONWORKER_FB_CAP; i++) {
        struct astra_nonworker_slot *slot = &g_astra_nonworker_fb[i];
        if (slot->native_tid == native_tid && slot->stack_base == stack_base) {
            found = slot->unique_id;
            if (remove) {
                slot->native_tid = 0u;
                slot->stack_base = 0u;
                slot->unique_id = 0ULL;
            }
            break;
        }
    }
    ReleaseSRWLockExclusive(&g_astra_fallback_srw);
    return found;
}

static uint64_t astra_win_nonworker_fb_get_or_mint(uint32_t native_tid, uintptr_t stack_base) {
    AcquireSRWLockExclusive(&g_astra_fallback_srw);
    size_t free_idx = ASTRA_NONWORKER_FB_CAP;
    for (size_t i = 0u; i < ASTRA_NONWORKER_FB_CAP; i++) {
        struct astra_nonworker_slot *slot = &g_astra_nonworker_fb[i];
        if (slot->native_tid == native_tid && slot->stack_base == stack_base) {
            uint64_t id = slot->unique_id;
            ReleaseSRWLockExclusive(&g_astra_fallback_srw);
            return id;
        }
        if (slot->native_tid == 0u && free_idx == ASTRA_NONWORKER_FB_CAP) {
            free_idx = i;
        }
    }
    if (free_idx < ASTRA_NONWORKER_FB_CAP) {
        uint64_t fresh = __atomic_fetch_add(&g_astra_next_unique_tid, 1ULL, __ATOMIC_RELAXED);
        g_astra_nonworker_fb[free_idx].native_tid = native_tid;
        g_astra_nonworker_fb[free_idx].stack_base = stack_base;
        g_astra_nonworker_fb[free_idx].unique_id = fresh;
        ReleaseSRWLockExclusive(&g_astra_fallback_srw);
        return fresh;
    }
    ReleaseSRWLockExclusive(&g_astra_fallback_srw);
    return (uint64_t)native_tid | (1ULL << 63);
}

static astra_win_bool astra_win_init_tid_fls(uintptr_t *once, void *param, void **ctx) {
    (void)once; (void)param; (void)ctx;
    g_astra_tid_fls_key = FlsAlloc(NULL);
    return g_astra_tid_fls_key != ASTRA_WIN_FLS_INVALID ? 1 : 0;
}

static bool astra_os_ensure_tid_fls(void) {
#ifdef ASTRA_THREADING_TEST_HOOKS
    if (__atomic_load_n(&g_astra_thread_hooks.fail_fls_alloc, __ATOMIC_ACQUIRE)) return false;
#endif
    return InitOnceExecuteOnce(&g_astra_tid_fls_once, astra_win_init_tid_fls, NULL, NULL) != 0;
}

static bool astra_os_set_self_unique_id(uint64_t id) {
#ifdef ASTRA_THREADING_TEST_HOOKS
    if (g_astra_thread_hooks.fail_fls_set) return false;
    if (g_astra_thread_hooks.fail_fls_set_once) {
        g_astra_thread_hooks.fail_fls_set_once = false;
        return false;
    }
#endif
    if (!astra_os_ensure_tid_fls()) return false;
    return FlsSetValue(g_astra_tid_fls_key, (void *)(uintptr_t)id) != 0;
}

static uint32_t astra_os_current_native_tid(void) {
    return (uint32_t)GetCurrentThreadId();
}

static void astra_win_fallback_register(struct astra_thread *t) {
    AcquireSRWLockExclusive(&g_astra_fallback_srw);
    t->fallback_next = g_astra_fallback_head;
    g_astra_fallback_head = t;
    ReleaseSRWLockExclusive(&g_astra_fallback_srw);
}

static void astra_win_fallback_unregister(struct astra_thread *t) {
    AcquireSRWLockExclusive(&g_astra_fallback_srw);
    struct astra_thread **pp = &g_astra_fallback_head;
    while (*pp) {
        if (*pp == t) {
            *pp = t->fallback_next;
            t->fallback_next = NULL;
            break;
        }
        pp = &(*pp)->fallback_next;
    }
    ReleaseSRWLockExclusive(&g_astra_fallback_srw);
}

static uint64_t astra_win_fallback_lookup(uint32_t native_tid) {
    uint64_t found = 0ULL;
    AcquireSRWLockExclusive(&g_astra_fallback_srw);
    for (struct astra_thread *p = g_astra_fallback_head; p; p = p->fallback_next) {
        if (p->os_tid == native_tid) {
            found = p->unique_id;
            break;
        }
    }
    ReleaseSRWLockExclusive(&g_astra_fallback_srw);
    return found;
}

static uint64_t astra_os_mutex_owner_id(void) {
    /* Live-thread native TID never allocates, never fails, and never changes across FLS failure/recovery. */
    return (uint64_t)GetCurrentThreadId();
}

static uint64_t astra_os_current_unique_id(void) {
    uint32_t native_tid = (uint32_t)GetCurrentThreadId();
    uintptr_t stack_base = astra_win_current_stack_base();
    if (!astra_os_ensure_tid_fls()) {
        uint64_t fb = astra_win_fallback_lookup(native_tid);
        if (fb != 0ULL) return fb;
        return astra_win_nonworker_fb_get_or_mint(native_tid, stack_base);
    }
    uint64_t id = (uint64_t)(uintptr_t)FlsGetValue(g_astra_tid_fls_key);
    if (id == 0ULL) {
        /* If a worker's identity store failed for lack of memory, recover the number its control block holds
           instead of making a second one. */
        id = astra_win_fallback_lookup(native_tid);
        if (id != 0ULL) {
            (void)astra_os_set_self_unique_id(id);
            return id;
        }
        /* If this non-SDK thread already recorded a fallback id while FLS was unavailable, cache it in FLS
           and retire the fallback slot so post-recovery threads mint fresh ids. */
        uint64_t fb_id = astra_win_nonworker_fb_find(native_tid, stack_base, false);
        if (fb_id != 0ULL) {
            if (astra_os_set_self_unique_id(fb_id)) {
                (void)astra_win_nonworker_fb_find(native_tid, stack_base, true);
            }
            return fb_id;
        }
        /* A thread the SDK did not start (the main thread, or a native Windows worker) gets a fresh
           process-unique number stored in its FLS slot so native thread-id reuse never aliases a public id. */
        uint64_t fresh = __atomic_fetch_add(&g_astra_next_unique_tid, 1ULL, __ATOMIC_RELAXED);
        if (astra_os_set_self_unique_id(fresh)) {
            return fresh;
        }
        return astra_win_nonworker_fb_get_or_mint(native_tid, stack_base);
    }
    return id;
}

static int astra_os_lock(uintptr_t *slot) { AcquireSRWLockExclusive(slot); return ASTRA_STATUS_OK; }
static bool astra_os_trylock(uintptr_t *slot) { return TryAcquireSRWLockExclusive(slot) != 0; }
static void astra_os_unlock(uintptr_t *slot) { ReleaseSRWLockExclusive(slot); }
static void astra_os_mutex_destroy(uintptr_t *slot) { *slot = 0u; }

static int astra_os_cond_signal(uintptr_t *cv) { WakeConditionVariable(cv); return ASTRA_STATUS_OK; }
static int astra_os_cond_broadcast(uintptr_t *cv) { WakeAllConditionVariable(cv); return ASTRA_STATUS_OK; }
static void astra_os_cond_destroy(uintptr_t *cv) { *cv = 0u; }

static int astra_os_cond_wait_ms(uintptr_t *cv, uintptr_t *lock, uint32_t ms) {
    if (SleepConditionVariableSRW(cv, lock, (astra_win_dword)ms, 0u) != 0) {
        return ASTRA_WAIT_OK;
    }
    return GetLastError() == ASTRA_WIN_ERROR_TIMEOUT ? ASTRA_WAIT_TIMEOUT : ASTRA_WAIT_ERROR;
}

typedef struct astra_once_call {
    void (*routine)(void *);
    void *context;
} astra_once_call;

static astra_win_bool astra_win_once_trampoline(uintptr_t *once, void *param, void **ctx) {
    (void)once; (void)ctx;
    const astra_once_call *call = (const astra_once_call *)param;
    call->routine(call->context);
    return 1;
}

static int astra_os_once(uintptr_t *flag, void (*routine)(void *), void *context) {
    astra_once_call call = {routine, context};
    return InitOnceExecuteOnce(flag, astra_win_once_trampoline, &call, NULL) != 0 ? ASTRA_STATUS_OK : ASTRA_ERR_NO_RESOURCES;
}

static int astra_os_thread_wait(uintptr_t h, uint32_t ms) {
#ifdef ASTRA_THREADING_TEST_HOOKS
    if (g_astra_thread_hooks.fail_wait) return ASTRA_WAIT_ERROR;
#endif
    astra_win_dword r = WaitForSingleObject((astra_win_handle)h, (astra_win_dword)ms);
    if (r == ASTRA_WIN_WAIT_OBJECT_0) return ASTRA_WAIT_OK;
    if (r == ASTRA_WIN_WAIT_TIMEOUT) return ASTRA_WAIT_TIMEOUT;
    return ASTRA_WAIT_ERROR;
}

static bool astra_os_thread_close(uintptr_t h) {
#ifdef ASTRA_THREADING_TEST_HOOKS
    if (g_astra_thread_hooks.fail_close) return false;
#endif
    return CloseHandle((astra_win_handle)h) != 0;
}

static void astra_os_yield(void) { (void)SwitchToThread(); }
static void astra_os_sleep_ms(uint32_t ms) { Sleep((astra_win_dword)ms); }

static int64_t astra_os_now_unix_ns(void) {
    astra_win_filetime ft;
    GetSystemTimeAsFileTime(&ft);
    uint64_t t100 = ((uint64_t)ft.hi << 32) | (uint64_t)ft.lo;
    const uint64_t epoch_diff = 116444736000000000ULL;
    if (t100 <= epoch_diff) return 0;
    return (int64_t)((t100 - epoch_diff) * 100ULL);
}

static int64_t astra_os_now_mono_ns(void) {
    astra_win_large_int cnt, freq;
    if (!QueryPerformanceCounter(&cnt) || !QueryPerformanceFrequency(&freq) || freq.quad <= 0) {
        return astra_os_now_unix_ns();
    }
    int64_t sec = cnt.quad / freq.quad;
    int64_t rem = cnt.quad % freq.quad;
    return sec * 1000000000LL + (rem * 1000000000LL) / freq.quad;
}

static int astra_os_tls_create(uint32_t *key, void (*destructor)(void *)) {
    astra_win_dword idx = ASTRA_WIN_FLS_INVALID;
#ifdef ASTRA_THREADING_TEST_HOOKS
    if (!g_astra_thread_hooks.fail_tls_create)
#endif
        idx = FlsAlloc(destructor);
    if (idx == ASTRA_WIN_FLS_INVALID) return ASTRA_ERR_NO_RESOURCES;
    *key = (uint32_t)idx;
    return ASTRA_STATUS_OK;
}

static void *astra_os_tls_get(uint32_t key) { return FlsGetValue((astra_win_dword)key); }

static int astra_os_tls_set(uint32_t key, void *val) {
    /* Install a worker's number in fiber-local storage before arming any key value and destructor, so no
       destructor can run after the fallback entry is gone without the worker's number. */
    if (val != NULL && astra_os_ensure_tid_fls() && FlsGetValue(g_astra_tid_fls_key) == NULL) {
        uint64_t fb = astra_win_fallback_lookup((uint32_t)GetCurrentThreadId());
        if (fb != 0ULL && !astra_os_set_self_unique_id(fb)) {
            return ASTRA_ERR_NO_MEMORY;
        }
    }
    return FlsSetValue((astra_win_dword)key, val) != 0 ? ASTRA_STATUS_OK : ASTRA_ERR_INVALID;
}

static astra_win_dword astra_win_thread_trampoline(void *raw) {
    struct astra_thread *t = (struct astra_thread *)raw;
    __atomic_store_n(&t->os_tid, (uint32_t)GetCurrentThreadId(), __ATOMIC_RELEASE);
    bool registered_fallback = false;
    if (!astra_os_set_self_unique_id(t->unique_id)) {
        astra_win_fallback_register(t);
        registered_fallback = true;
    }
    astra_thread_run_body(t);
    if (registered_fallback) {
        astra_win_fallback_unregister(t);
    }
    astra_thread_release(t);
    return 0u;
}

static int astra_os_thread_spawn(uintptr_t *out_h, struct astra_thread *t) {
#ifdef ASTRA_THREADING_TEST_HOOKS
    if (__atomic_exchange_n(&g_astra_thread_hooks.fail_create, false, __ATOMIC_ACQ_REL)) return ASTRA_ERR_NO_RESOURCES;
#endif
    astra_win_handle h = CreateThread(NULL, 0, astra_win_thread_trampoline, t, 0u, NULL);
    if (!h) return ASTRA_ERR_NO_RESOURCES;
    *out_h = (uintptr_t)h;
    return ASTRA_STATUS_OK;
}

#else
/* -------------------------------------------------------------------------- */
/* POSIX backend: the test host under ThreadSanitizer, and this service's fake */
/* -------------------------------------------------------------------------- */

static pthread_mutex_t astra_posix_init_mu = PTHREAD_MUTEX_INITIALIZER;
static _Thread_local uint64_t astra_posix_self_uid = 0ULL;

static bool astra_os_ensure_tid_fls(void) { return true; }
static bool astra_os_set_self_unique_id(uint64_t id) { astra_posix_self_uid = id; return true; }
static uint32_t astra_os_current_native_tid(void) { return 0u; }

static uint64_t astra_os_current_unique_id(void) {
    if (astra_posix_self_uid == 0ULL) {
        astra_posix_self_uid = __atomic_fetch_add(&g_astra_next_unique_tid, 1ULL, __ATOMIC_RELAXED);
    }
    return astra_posix_self_uid;
}

static pthread_mutex_t *astra_posix_mutex(uintptr_t *slot) {
    pthread_mutex_t *pm = (pthread_mutex_t *)__atomic_load_n(slot, __ATOMIC_ACQUIRE);
    if (pm) return pm;
    pthread_mutex_lock(&astra_posix_init_mu);
    pm = (pthread_mutex_t *)__atomic_load_n(slot, __ATOMIC_RELAXED);
    if (!pm) {
        pm = (pthread_mutex_t *)astra_thr_alloc(sizeof(*pm));
        if (pm) {
            if (pthread_mutex_init(pm, NULL) != 0) {
                astra_thr_free(pm);
                pm = NULL;
            } else {
                __atomic_store_n(slot, (uintptr_t)pm, __ATOMIC_RELEASE);
            }
        }
    }
    pthread_mutex_unlock(&astra_posix_init_mu);
    return pm;
}

static pthread_cond_t *astra_posix_cond(uintptr_t *slot) {
    pthread_cond_t *pc = (pthread_cond_t *)__atomic_load_n(slot, __ATOMIC_ACQUIRE);
    if (pc) return pc;
    pthread_mutex_lock(&astra_posix_init_mu);
    pc = (pthread_cond_t *)__atomic_load_n(slot, __ATOMIC_RELAXED);
    if (!pc) {
        pc = (pthread_cond_t *)astra_thr_alloc(sizeof(*pc));
        if (pc) {
            pthread_condattr_t attr;
            bool ok = pthread_condattr_init(&attr) == 0;
            ok = ok && pthread_condattr_setclock(&attr, CLOCK_MONOTONIC) == 0;
            ok = ok && pthread_cond_init(pc, &attr) == 0;
            pthread_condattr_destroy(&attr);
            if (!ok) {
                astra_thr_free(pc);
                pc = NULL;
            } else {
                __atomic_store_n(slot, (uintptr_t)pc, __ATOMIC_RELEASE);
            }
        }
    }
    pthread_mutex_unlock(&astra_posix_init_mu);
    return pc;
}

static int astra_os_lock(uintptr_t *slot) {
    pthread_mutex_t *pm = astra_posix_mutex(slot);
    if (!pm) return ASTRA_ERR_NO_MEMORY;
    return pthread_mutex_lock(pm) == 0 ? ASTRA_STATUS_OK : ASTRA_ERR_INVALID;
}

static bool astra_os_trylock(uintptr_t *slot) {
    pthread_mutex_t *pm = astra_posix_mutex(slot);
    if (!pm) return false;
    return pthread_mutex_trylock(pm) == 0;
}

static void astra_os_unlock(uintptr_t *slot) {
    pthread_mutex_t *pm = (pthread_mutex_t *)__atomic_load_n(slot, __ATOMIC_ACQUIRE);
    if (pm) pthread_mutex_unlock(pm);
}

static void astra_os_mutex_destroy(uintptr_t *slot) {
    pthread_mutex_t *pm = (pthread_mutex_t *)__atomic_exchange_n(slot, (uintptr_t)0, __ATOMIC_ACQ_REL);
    if (pm) {
        pthread_mutex_destroy(pm);
        astra_thr_free(pm);
    }
}

static int astra_os_cond_signal(uintptr_t *cv) {
    pthread_cond_t *pc = astra_posix_cond(cv);
    if (!pc) return ASTRA_ERR_NO_MEMORY;
    return pthread_cond_signal(pc) == 0 ? ASTRA_STATUS_OK : ASTRA_ERR_INVALID;
}

static int astra_os_cond_broadcast(uintptr_t *cv) {
    pthread_cond_t *pc = astra_posix_cond(cv);
    if (!pc) return ASTRA_ERR_NO_MEMORY;
    return pthread_cond_broadcast(pc) == 0 ? ASTRA_STATUS_OK : ASTRA_ERR_INVALID;
}

static void astra_os_cond_destroy(uintptr_t *cv) {
    pthread_cond_t *pc = (pthread_cond_t *)__atomic_exchange_n(cv, (uintptr_t)0, __ATOMIC_ACQ_REL);
    if (pc) {
        pthread_cond_destroy(pc);
        astra_thr_free(pc);
    }
}

static int64_t astra_os_now_unix_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

static int64_t astra_os_now_mono_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

static int astra_os_cond_wait_ms(uintptr_t *cv, uintptr_t *lock, uint32_t ms) {
    pthread_cond_t *pc = astra_posix_cond(cv);
    pthread_mutex_t *pm = astra_posix_mutex(lock);
    if (!pc || !pm) return ASTRA_WAIT_NOMEM;
    if (ms == ASTRA_OS_INFINITE) {
        return pthread_cond_wait(pc, pm) == 0 ? ASTRA_WAIT_OK : ASTRA_WAIT_ERROR;
    }
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t ns = (uint64_t)ts.tv_nsec + (uint64_t)ms * 1000000ULL;
    ts.tv_sec += (time_t)(ns / 1000000000ULL);
    ts.tv_nsec = (long)(ns % 1000000000ULL);
    int r = pthread_cond_timedwait(pc, pm, &ts);
    if (r == 0) return ASTRA_WAIT_OK;
    if (r == ETIMEDOUT) return ASTRA_WAIT_TIMEOUT;
    return ASTRA_WAIT_ERROR;
}

/* Per-flag once state (0 not run, 1 running, 2 done); the lock is released while the routine runs, so a once
   on another flag inside it never deadlocks. */
static pthread_mutex_t astra_posix_once_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t astra_posix_once_cv = PTHREAD_COND_INITIALIZER;

static void astra_posix_once_unlock_mu(void *arg) {
    (void)arg;
    pthread_mutex_unlock(&astra_posix_once_mu);
}

static void astra_posix_once_cancel_init(void *arg) {
    uintptr_t *flag = (uintptr_t *)arg;
    pthread_mutex_lock(&astra_posix_once_mu);
    __atomic_store_n(flag, 0u, __ATOMIC_RELEASE);
    pthread_cond_broadcast(&astra_posix_once_cv);
    pthread_mutex_unlock(&astra_posix_once_mu);
}

static int astra_os_once(uintptr_t *flag, void (*routine)(void *), void *context) {
    if (__atomic_load_n(flag, __ATOMIC_ACQUIRE) == 2u) return ASTRA_STATUS_OK;
    pthread_mutex_lock(&astra_posix_once_mu);
    for (;;) {
        uintptr_t st = __atomic_load_n(flag, __ATOMIC_RELAXED);
        if (st == 2u) {
            pthread_mutex_unlock(&astra_posix_once_mu);
            return ASTRA_STATUS_OK;
        }
        if (st == 0u) {
            __atomic_store_n(flag, 1u, __ATOMIC_RELAXED);
            pthread_mutex_unlock(&astra_posix_once_mu);
            pthread_cleanup_push(astra_posix_once_cancel_init, flag);
            routine(context);
            pthread_cleanup_pop(0);
            pthread_mutex_lock(&astra_posix_once_mu);
            __atomic_store_n(flag, 2u, __ATOMIC_RELEASE);
            pthread_cond_broadcast(&astra_posix_once_cv);
            pthread_mutex_unlock(&astra_posix_once_mu);
            return ASTRA_STATUS_OK;
        }
        pthread_cleanup_push(astra_posix_once_unlock_mu, NULL);
        pthread_cond_wait(&astra_posix_once_cv, &astra_posix_once_mu);
        pthread_cleanup_pop(0);
    }
}

typedef struct astra_posix_thread {
    pthread_t pt;
    pthread_mutex_t mu;
    int os_tid;
    bool done;
    bool joined;
    bool detached;
    struct astra_thread *t;
} astra_posix_thread;

static void astra_posix_thread_cleanup(void *raw) {
    astra_posix_thread *pt_obj = (astra_posix_thread *)raw;
    astra_thread_release(pt_obj->t);
    pthread_mutex_lock(&pt_obj->mu);
    pt_obj->done = true;
    bool should_free = pt_obj->detached;
    pthread_mutex_unlock(&pt_obj->mu);
    if (should_free) {
        pthread_mutex_destroy(&pt_obj->mu);
        astra_thr_free(pt_obj);
    }
}

static void *astra_posix_thread_trampoline(void *raw) {
    astra_posix_thread *pt_obj = (astra_posix_thread *)raw;
#if defined(__linux__) && defined(ASTRA_THREADING_TEST_HOOKS)
    __atomic_store_n(&pt_obj->os_tid, (int)syscall(SYS_gettid), __ATOMIC_RELEASE);
#endif
    struct astra_thread *t = pt_obj->t;
    astra_os_set_self_unique_id(t->unique_id);
    pthread_cleanup_push(astra_posix_thread_cleanup, pt_obj);
    astra_thread_run_body(t);
    pthread_cleanup_pop(1);
    return NULL;
}

static int astra_os_thread_spawn(uintptr_t *out_h, struct astra_thread *t) {
#ifdef ASTRA_THREADING_TEST_HOOKS
    if (__atomic_exchange_n(&g_astra_thread_hooks.fail_create, false, __ATOMIC_ACQ_REL)) return ASTRA_ERR_NO_RESOURCES;
#endif
    astra_posix_thread *pt_obj = (astra_posix_thread *)astra_thr_alloc(sizeof(*pt_obj));
    if (!pt_obj) return ASTRA_ERR_NO_MEMORY;
    if (pthread_mutex_init(&pt_obj->mu, NULL) != 0) {
        astra_thr_free(pt_obj);
        return ASTRA_ERR_NO_RESOURCES;
    }
    pt_obj->os_tid = 0;
    pt_obj->done = false;
    pt_obj->joined = false;
    pt_obj->detached = false;
    pt_obj->t = t;
    if (pthread_create(&pt_obj->pt, NULL, astra_posix_thread_trampoline, pt_obj) != 0) {
        pthread_mutex_destroy(&pt_obj->mu);
        astra_thr_free(pt_obj);
        return ASTRA_ERR_NO_RESOURCES;
    }
    *out_h = (uintptr_t)pt_obj;
    return ASTRA_STATUS_OK;
}

static int astra_os_thread_wait(uintptr_t h, uint32_t ms) {
#ifdef ASTRA_THREADING_TEST_HOOKS
    if (g_astra_thread_hooks.fail_wait) return ASTRA_WAIT_ERROR;
#endif
    astra_posix_thread *pt_obj = (astra_posix_thread *)h;
    if (pt_obj->joined) return ASTRA_WAIT_OK;
    if (ms == 0u) {
        pthread_mutex_lock(&pt_obj->mu);
        bool done = pt_obj->done;
        pthread_mutex_unlock(&pt_obj->mu);
        if (!done) return ASTRA_WAIT_TIMEOUT;
    }
    if (pthread_join(pt_obj->pt, NULL) != 0) return ASTRA_WAIT_ERROR;
    pt_obj->joined = true;
    return ASTRA_WAIT_OK;
}

static bool astra_os_thread_close(uintptr_t h) {
#ifdef ASTRA_THREADING_TEST_HOOKS
    if (g_astra_thread_hooks.fail_close) return false;
#endif
    astra_posix_thread *pt_obj = (astra_posix_thread *)h;
    if (pt_obj->joined) {
        pthread_mutex_destroy(&pt_obj->mu);
        astra_thr_free(pt_obj);
        return true;
    }
    pthread_detach(pt_obj->pt);
    pthread_mutex_lock(&pt_obj->mu);
    pt_obj->detached = true;
    bool should_free = pt_obj->done;
    pthread_mutex_unlock(&pt_obj->mu);
    if (should_free) {
        pthread_mutex_destroy(&pt_obj->mu);
        astra_thr_free(pt_obj);
    }
    return true;
}

static void astra_os_yield(void) { sched_yield(); }

static void astra_os_sleep_ms(uint32_t ms) {
    struct timespec req;
    req.tv_sec = (time_t)(ms / 1000u);
    req.tv_nsec = (long)((ms % 1000u) * 1000000u);
    (void)nanosleep(&req, NULL);
}

static pthread_key_t astra_posix_tls_keys[1024];
static uint32_t astra_posix_tls_count = 0u;
static pthread_mutex_t astra_posix_tls_mu = PTHREAD_MUTEX_INITIALIZER;

static int astra_os_tls_create(uint32_t *key, void (*destructor)(void *)) {
    pthread_mutex_lock(&astra_posix_tls_mu);
    uint32_t idx = __atomic_load_n(&astra_posix_tls_count, __ATOMIC_RELAXED);
    if (idx >= 1024u) {
        pthread_mutex_unlock(&astra_posix_tls_mu);
        return ASTRA_ERR_NO_RESOURCES;
    }
    pthread_key_t pk;
    int rc = EAGAIN;
#ifdef ASTRA_THREADING_TEST_HOOKS
    if (!g_astra_thread_hooks.fail_tls_create)
#endif
        rc = pthread_key_create(&pk, destructor);
    if (rc != 0) {
        pthread_mutex_unlock(&astra_posix_tls_mu);
        return ASTRA_ERR_NO_RESOURCES;
    }
    /* Publish the key before the count, so a reader that sees the count sees the key. */
    astra_posix_tls_keys[idx] = pk;
    __atomic_store_n(&astra_posix_tls_count, idx + 1u, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&astra_posix_tls_mu);
    *key = idx;
    return ASTRA_STATUS_OK;
}

static void *astra_os_tls_get(uint32_t key) {
    if (key >= __atomic_load_n(&astra_posix_tls_count, __ATOMIC_ACQUIRE)) return NULL;
    return pthread_getspecific(astra_posix_tls_keys[key]);
}

static int astra_os_tls_set(uint32_t key, void *val) {
    if (key >= __atomic_load_n(&astra_posix_tls_count, __ATOMIC_ACQUIRE)) return ASTRA_ERR_INVALID;
    return pthread_setspecific(astra_posix_tls_keys[key], val) == 0 ? ASTRA_STATUS_OK : ASTRA_ERR_INVALID;
}

static uint64_t astra_os_mutex_owner_id(void) {
    return astra_os_current_unique_id();
}

#endif /* _WIN32 */

#ifdef ASTRA_THREADING_TEST_HOOKS
bool __astra_test_thread_has_exited(const struct astra_thread *t) {
    if (!t || !t->os_handle) return false;
#ifdef _WIN32
    return WaitForSingleObject((astra_win_handle)t->os_handle, 0u) == ASTRA_WIN_WAIT_OBJECT_0;
#elif defined(__linux__)
    astra_posix_thread *pt_obj = (astra_posix_thread *)t->os_handle;
    pthread_mutex_lock(&pt_obj->mu);
    bool done = pt_obj->done;
    pthread_mutex_unlock(&pt_obj->mu);
    if (!done) return false;
    int tid = __atomic_load_n(&pt_obj->os_tid, __ATOMIC_ACQUIRE);
    if (tid <= 0) return false;
    return syscall(SYS_tgkill, getpid(), tid, 0) == -1 && errno == ESRCH;
#else
    astra_posix_thread *pt_obj = (astra_posix_thread *)t->os_handle;
    pthread_mutex_lock(&pt_obj->mu);
    bool done = pt_obj->done;
    pthread_mutex_unlock(&pt_obj->mu);
    return done;
#endif
}
#endif

/* -------------------------------------------------------------------------- */
/* Clocks                                                                     */
/* -------------------------------------------------------------------------- */

int64_t astra_clock_wall_ns(void) {
#ifdef ASTRA_THREADING_TEST_HOOKS
    if (g_astra_thread_hooks.override_unix_ns) return g_astra_thread_hooks.fake_unix_ns;
#endif
    return astra_os_now_unix_ns();
}

int64_t astra_clock_monotonic_ns(void) {
#ifdef ASTRA_THREADING_TEST_HOOKS
    if (g_astra_thread_hooks.override_mono_ns) return __atomic_load_n(&g_astra_thread_hooks.fake_mono_ns, __ATOMIC_RELAXED);
#endif
    return astra_os_now_mono_ns();
}

/* A positive nanosecond span as a finite millisecond wait: part of a millisecond rounds up to 1, and a span
   longer than the longest finite wait is cut to it. */
static uint32_t astra_ns_to_chunk_ms(uint64_t rem_ns) {
    if (rem_ns == 0ULL) return 0u;
    uint64_t ms = (rem_ns - 1ULL) / 1000000ULL + 1ULL;
    if (ms > ASTRA_MS_CHUNK_MAX) ms = ASTRA_MS_CHUNK_MAX;
    return (uint32_t)ms;
}

/* -------------------------------------------------------------------------- */
/* Mutex                                                                      */
/* -------------------------------------------------------------------------- */

astra_status astra_mutex_lock(astra_mutex *mutex) {
    if (!mutex) return ASTRA_ERR_INVALID;
    int err = astra_os_lock(&mutex->state_);
    if (err != ASTRA_STATUS_OK) return (astra_status)err;
    __atomic_store_n(&mutex->owner_, astra_os_mutex_owner_id(), __ATOMIC_RELAXED);
    return ASTRA_STATUS_OK;
}

bool astra_mutex_trylock(astra_mutex *mutex) {
    if (!mutex) return false;
    if (!astra_os_trylock(&mutex->state_)) return false;
    __atomic_store_n(&mutex->owner_, astra_os_mutex_owner_id(), __ATOMIC_RELAXED);
    return true;
}

astra_status astra_mutex_unlock(astra_mutex *mutex) {
    if (!mutex) return ASTRA_ERR_INVALID;
    if (__atomic_load_n(&mutex->owner_, __ATOMIC_RELAXED) != astra_os_mutex_owner_id()) {
        return ASTRA_ERR_NOT_OWNER;
    }
    __atomic_store_n(&mutex->owner_, 0ULL, __ATOMIC_RELAXED);
    astra_os_unlock(&mutex->state_);
    return ASTRA_STATUS_OK;
}

astra_status astra_mutex_destroy(astra_mutex *mutex) {
    if (!mutex) return ASTRA_ERR_INVALID;
    if (__atomic_load_n(&mutex->owner_, __ATOMIC_RELAXED) != 0ULL) {
        return ASTRA_ERR_BUSY;
    }
    astra_os_mutex_destroy(&mutex->state_);
    return ASTRA_STATUS_OK;
}

/* True when the calling thread currently holds mutex (used by parts/cxx/threading.c for expired timedwaits
   without touching astra_mutex's private fields). */
bool __astra_mutex_is_owned(const astra_mutex *mutex) {
    if (!mutex) return false;
    return __atomic_load_n(&mutex->owner_, __ATOMIC_RELAXED) == astra_os_mutex_owner_id();
}

/* -------------------------------------------------------------------------- */
/* Condition variable                                                         */
/* -------------------------------------------------------------------------- */

#ifndef _WIN32
typedef struct astra_posix_owner_restore {
    astra_mutex *mutex;
    uint64_t self;
} astra_posix_owner_restore;

static void astra_posix_restore_mutex_owner(void *raw) {
    astra_posix_owner_restore *ctx = (astra_posix_owner_restore *)raw;
    __atomic_store_n(&ctx->mutex->owner_, ctx->self, __ATOMIC_RELAXED);
}
#endif

/* One system wait with the mutex's owner cleared for its length. */
static int astra_cond_wait_once(astra_cond *cond, astra_mutex *mutex, uint64_t self, uint32_t ms) {
    __atomic_store_n(&mutex->owner_, 0ULL, __ATOMIC_RELAXED);
    int r;
#ifndef _WIN32
    astra_posix_owner_restore restore = {mutex, self};
    pthread_cleanup_push(astra_posix_restore_mutex_owner, &restore);
#endif
#ifdef ASTRA_THREADING_TEST_HOOKS
    __atomic_fetch_add(&g_astra_thread_hooks.cond_wait_calls, 1, __ATOMIC_RELAXED);
    __atomic_store_n(&g_astra_thread_hooks.last_cond_wait_ms, ms, __ATOMIC_RELAXED);
    if (g_astra_thread_hooks.fake_cond_waits && ms != ASTRA_OS_INFINITE) {
        /* The wait times out at once and the fake monotonic clock moves by its length; the mutex is kept. */
        __atomic_fetch_add(&g_astra_thread_hooks.fake_mono_ns, (int64_t)ms * 1000000LL, __ATOMIC_RELAXED);
        r = ASTRA_WAIT_TIMEOUT;
    } else {
        r = astra_os_cond_wait_ms(&cond->state_, &mutex->state_, ms);
    }
#else
    r = astra_os_cond_wait_ms(&cond->state_, &mutex->state_, ms);
#endif
#ifndef _WIN32
    pthread_cleanup_pop(1);
#else
    __atomic_store_n(&mutex->owner_, self, __ATOMIC_RELAXED);
#endif
    return r;
}

astra_status astra_cond_wait(astra_cond *cond, astra_mutex *mutex) {
    return astra_cond_wait_ms(cond, mutex, ASTRA_WAIT_FOREVER);
}

astra_status astra_cond_wait_ms(astra_cond *cond, astra_mutex *mutex, uint32_t milliseconds) {
    if (!cond || !mutex) return ASTRA_ERR_INVALID;
    uint64_t self = astra_os_mutex_owner_id();
    if (__atomic_load_n(&mutex->owner_, __ATOMIC_RELAXED) != self) {
        return ASTRA_ERR_NOT_OWNER;
    }
#ifdef ASTRA_THREADING_TEST_HOOKS
    if (g_astra_thread_hooks.force_cond_chunk_timeout_then_advance) {
        /* The whole wait times out at once and the fake wall clock moves by its length (the cxx adapter's
           deadline-chunking tests). */
        g_astra_thread_hooks.cond_wait_calls++;
        g_astra_thread_hooks.last_cond_wait_ms = milliseconds;
        g_astra_thread_hooks.fake_unix_ns += (int64_t)milliseconds * 1000000LL;
        return ASTRA_ERR_TIMEOUT;
    }
#endif
    if (milliseconds == ASTRA_WAIT_FOREVER) {
        int r = astra_cond_wait_once(cond, mutex, self, ASTRA_OS_INFINITE);
        if (r == ASTRA_WAIT_OK) return ASTRA_STATUS_OK;
        return r == ASTRA_WAIT_NOMEM ? ASTRA_ERR_NO_MEMORY : ASTRA_ERR_INVALID;
    }
    if (milliseconds == 0u) {
        int r = astra_cond_wait_once(cond, mutex, self, 0u);
        if (r == ASTRA_WAIT_OK) return ASTRA_STATUS_OK;
        if (r == ASTRA_WAIT_TIMEOUT) return ASTRA_ERR_TIMEOUT;
        return r == ASTRA_WAIT_NOMEM ? ASTRA_ERR_NO_MEMORY : ASTRA_ERR_INVALID;
    }
    /* The system may end a timed wait a little early; wait again for what remains so a timeout result always
       means at least `milliseconds` of monotonic time has passed. */
    int64_t start = astra_clock_monotonic_ns();
    uint64_t want = (uint64_t)milliseconds * 1000000ULL;
    uint32_t chunk = astra_ns_to_chunk_ms(want);
    for (;;) {
        int r = astra_cond_wait_once(cond, mutex, self, chunk);
        if (r == ASTRA_WAIT_OK) return ASTRA_STATUS_OK;
        if (r == ASTRA_WAIT_NOMEM) return ASTRA_ERR_NO_MEMORY;
        if (r != ASTRA_WAIT_TIMEOUT) return ASTRA_ERR_INVALID;
        int64_t now = astra_clock_monotonic_ns();
        uint64_t elapsed = now > start ? (uint64_t)(now - start) : 0ULL;
        if (elapsed >= want) return ASTRA_ERR_TIMEOUT;
        chunk = astra_ns_to_chunk_ms(want - elapsed);
    }
}

astra_status astra_cond_signal(astra_cond *cond) {
    if (!cond) return ASTRA_ERR_INVALID;
    return (astra_status)astra_os_cond_signal(&cond->state_);
}

astra_status astra_cond_broadcast(astra_cond *cond) {
    if (!cond) return ASTRA_ERR_INVALID;
    return (astra_status)astra_os_cond_broadcast(&cond->state_);
}

astra_status astra_cond_destroy(astra_cond *cond) {
    if (!cond) return ASTRA_ERR_INVALID;
    astra_os_cond_destroy(&cond->state_);
    return ASTRA_STATUS_OK;
}

/* -------------------------------------------------------------------------- */
/* Once                                                                       */
/* -------------------------------------------------------------------------- */

astra_status astra_once_run(astra_once *once, void (*routine)(void *context), void *context) {
    if (!once || !routine) return ASTRA_ERR_INVALID;
    return (astra_status)astra_os_once(&once->state_, routine, context);
}

/* -------------------------------------------------------------------------- */
/* Threads                                                                    */
/* -------------------------------------------------------------------------- */

astra_status astra_thread_start(astra_thread **thread, void (*routine)(void *context), void *context) {
    if (!thread || !routine) return ASTRA_ERR_INVALID;
    if (!astra_os_ensure_tid_fls()) return ASTRA_ERR_NO_RESOURCES;
    struct astra_thread *t = (struct astra_thread *)astra_thr_alloc(sizeof(*t));
    if (!t) return ASTRA_ERR_NO_MEMORY;
    t->os_handle = 0u;
    t->unique_id = __atomic_fetch_add(&g_astra_next_unique_tid, 1ULL, __ATOMIC_RELAXED);
    t->os_tid = 0u;
    t->refs = 2u; /* the caller's handle and the running thread */
    t->routine = routine;
    t->context = context;
    t->fallback_next = NULL;

    uintptr_t h = 0u;
    int err = astra_os_thread_spawn(&h, t);
    if (err != ASTRA_STATUS_OK) {
        astra_thr_free(t);
        return (astra_status)err;
    }
    t->os_handle = h;
    *thread = t;
    return ASTRA_STATUS_OK;
}

astra_status astra_thread_join(astra_thread **thread) {
    if (!thread || !*thread) return ASTRA_ERR_INVALID;
    struct astra_thread *t = *thread;
    if (t->unique_id == astra_os_current_unique_id()) {
        return ASTRA_ERR_DEADLOCK;
    }
    /* If the thread's identity store failed for lack of memory, a live system thread id match still catches a
       self-join. */
    uint32_t self_os_tid = astra_os_current_native_tid();
    uint32_t t_os_tid = __atomic_load_n(&t->os_tid, __ATOMIC_ACQUIRE);
    if (self_os_tid != 0u && t_os_tid == self_os_tid) {
        int probe = astra_os_thread_wait(t->os_handle, 0u);
        if (probe == ASTRA_WAIT_TIMEOUT) return ASTRA_ERR_DEADLOCK;
        if (probe != ASTRA_WAIT_OK) return ASTRA_ERR_NO_RESOURCES;
    }
    if (astra_os_thread_wait(t->os_handle, ASTRA_OS_INFINITE) != ASTRA_WAIT_OK) {
        return ASTRA_ERR_NO_RESOURCES;
    }
    if (!astra_os_thread_close(t->os_handle)) {
        return ASTRA_ERR_NO_RESOURCES;
    }
    *thread = NULL;
    astra_thread_release(t);
    return ASTRA_STATUS_OK;
}

astra_status astra_thread_detach(astra_thread **thread) {
    if (!thread || !*thread) return ASTRA_ERR_INVALID;
    struct astra_thread *t = *thread;
    if (!astra_os_thread_close(t->os_handle)) {
        return ASTRA_ERR_NO_RESOURCES;
    }
    *thread = NULL;
    astra_thread_release(t);
    return ASTRA_STATUS_OK;
}

uint64_t astra_thread_id(void) {
    return astra_os_current_unique_id();
}

uint64_t astra_thread_handle_id(const astra_thread *thread) {
    return thread ? thread->unique_id : 0ULL;
}

void astra_thread_yield(void) {
    astra_os_yield();
}

void astra_thread_sleep_ms(uint32_t milliseconds) {
    if (milliseconds == 0u) {
        astra_os_yield();
        return;
    }
    int64_t start = astra_clock_monotonic_ns();
    uint64_t want = (uint64_t)milliseconds * 1000000ULL;
    for (;;) {
        int64_t now = astra_clock_monotonic_ns();
        uint64_t elapsed = now > start ? (uint64_t)(now - start) : 0ULL;
        if (elapsed >= want) return;
        uint32_t chunk = astra_ns_to_chunk_ms(want - elapsed);
#ifdef ASTRA_THREADING_TEST_HOOKS
        g_astra_thread_hooks.sleep_calls++;
        g_astra_thread_hooks.last_sleep_ms = chunk;
        if (g_astra_thread_hooks.override_mono_ns) {
            g_astra_thread_hooks.fake_mono_ns += (int64_t)chunk * 1000000LL;
            continue;
        }
#endif
        astra_os_sleep_ms(chunk);
    }
}

/* -------------------------------------------------------------------------- */
/* Thread-local keys                                                          */
/* -------------------------------------------------------------------------- */

astra_status astra_tls_create(astra_tls_key *key, void (*destructor)(void *value)) {
    if (!key) return ASTRA_ERR_INVALID;
    return (astra_status)astra_os_tls_create(key, destructor);
}

void *astra_tls_get(astra_tls_key key) {
    return astra_os_tls_get(key);
}

astra_status astra_tls_set(astra_tls_key key, void *value) {
    return (astra_status)astra_os_tls_set(key, value);
}
