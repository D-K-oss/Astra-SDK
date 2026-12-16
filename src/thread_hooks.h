/* Test-only fault and clock hooks for src/thread.c (D07 T01 §17).
   Compiled in only with -DASTRA_THREADING_TEST_HOOKS; a test fixture defines g_astra_thread_hooks. */
#pragma once

#ifdef ASTRA_THREADING_TEST_HOOKS
#include <stdbool.h>
#include <stdint.h>

struct astra_thread;

typedef struct astra_thread_hooks {
    bool fail_alloc;          /* astra_thread_start: the control block allocation fails (ASTRA_ERR_NO_MEMORY). */
    bool fail_create;         /* astra_thread_start: one-shot system thread refusal (ASTRA_ERR_NO_RESOURCES). */
    bool fail_wait;           /* astra_thread_join: the system wait fails. */
    bool fail_close;          /* astra_thread_join and astra_thread_detach: the system close fails. */
    bool fail_tls_create;     /* astra_tls_create: simulates TLS key exhaustion (ASTRA_ERR_NO_RESOURCES). */
    bool fail_fls_set;        /* Every worker identity store fails. */
    bool fail_fls_set_once;   /* The next worker identity store fails. */
    bool fail_fls_alloc;      /* Simulates FLS key allocation failure (astra_os_ensure_tid_fls returns false). */
    bool override_unix_ns;    /* astra_clock_wall_ns returns fake_unix_ns. */
    int64_t fake_unix_ns;
    bool override_mono_ns;    /* astra_clock_monotonic_ns returns fake_mono_ns. */
    int64_t fake_mono_ns;
    bool fake_cond_waits;     /* astra_cond_wait_ms: each system wait times out at once and advances fake_mono_ns. */
    int sleep_calls;
    uint32_t last_sleep_ms;
    int cond_wait_calls;
    uint32_t last_cond_wait_ms;
    bool force_cond_chunk_timeout_then_advance; /* astra_cond_wait_ms times out at once and advances fake_unix_ns. */
    uint64_t alloc_count;
    uint64_t free_count;
} astra_thread_hooks;

extern astra_thread_hooks g_astra_thread_hooks;

/* True once the OS thread for t has finished running (kernel handle signalled on Windows, kernel tgkill ESRCH on Linux). */
bool __astra_test_thread_has_exited(const struct astra_thread *t);
#endif
