/* Astra SDK: threads, locks, condition variables, one-time initialisation, thread-local keys and clocks. Tier 0.
   The SDK's base implements these over the system; a program includes no system header to use them.
   Every function returns an astra_status (ASTRA_STATUS_OK is 0) or a plain value, and none aborts. */
#pragma once

#include <astra-os/base.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The result of a thread or lock call. */
typedef enum astra_status {
    ASTRA_STATUS_OK = 0,         /* The call did what it was asked. */
    ASTRA_ERR_NO_MEMORY = 1,     /* The SDK could not allocate what the call needs. */
    ASTRA_ERR_NO_RESOURCES = 2,  /* The system refused a thread, a key, or a wait on a thread. */
    ASTRA_ERR_TIMEOUT = 3,       /* A timed wait ended before it was woken. */
    ASTRA_ERR_NOT_OWNER = 4,     /* The calling thread does not hold the mutex it unlocks or waits with. */
    ASTRA_ERR_DEADLOCK = 5,      /* A thread tried to join itself. */
    ASTRA_ERR_INVALID = 6,       /* A null argument, or an empty or already consumed thread handle. */
    ASTRA_ERR_BUSY = 7           /* A mutex is destroyed while it is held. */
} astra_status;

/* A non-recursive mutex. Start it as ASTRA_MUTEX_INIT; do not copy or move it after first use. */
typedef struct astra_mutex {
    uintptr_t state_; /* The system lock word, or the test host's lazily made lock. */
    uint64_t owner_;  /* The holder's thread token, 0 when free. */
} astra_mutex;

/* A condition variable. Start it as ASTRA_COND_INIT; do not copy or move it after first use. */
typedef struct astra_cond {
    uintptr_t state_; /* The system condition word, or the test host's lazily made condition. */
} astra_cond;

/* A one-time initialisation flag. Start it as ASTRA_ONCE_INIT. */
typedef struct astra_once {
    uintptr_t state_; /* The system once word. */
} astra_once;

/* A started thread. It is joinable until astra_thread_join or astra_thread_detach consumes it. */
typedef struct astra_thread astra_thread;

/* A thread-local key made by astra_tls_create. */
typedef uint32_t astra_tls_key;

/* The initial value of an astra_mutex. */
#define ASTRA_MUTEX_INIT {0u, 0u}

/* The initial value of an astra_cond. */
#define ASTRA_COND_INIT {0u}

/* The initial value of an astra_once. */
#define ASTRA_ONCE_INIT {0u}

/* A timeout that never ends. */
#define ASTRA_WAIT_FOREVER UINT32_MAX

/* Takes the mutex, waiting for it. ASTRA_ERR_NO_MEMORY only on the test host. */
astra_status astra_mutex_lock(astra_mutex *mutex);

/* Takes the mutex if it is free and returns true, or returns false at once. */
bool astra_mutex_trylock(astra_mutex *mutex);

/* Gives the mutex back. ASTRA_ERR_NOT_OWNER, and nothing changes, when the caller does not hold it. */
astra_status astra_mutex_unlock(astra_mutex *mutex);

/* Frees what the mutex holds and makes it ASTRA_MUTEX_INIT again. ASTRA_ERR_BUSY while it is held. */
astra_status astra_mutex_destroy(astra_mutex *mutex);

/* Releases the mutex, sleeps until woken, and takes the mutex again before returning.
   The caller must hold the mutex (ASTRA_ERR_NOT_OWNER otherwise). A wake may come without a signal:
   check the condition in a loop. */
astra_status astra_cond_wait(astra_cond *cond, astra_mutex *mutex);

/* As astra_cond_wait, with a monotonic timeout of `milliseconds`: 0 polls without sleeping, ASTRA_WAIT_FOREVER never
   times out, and any finite non-zero value waits at least `milliseconds` before returning ASTRA_ERR_TIMEOUT. Returns
   ASTRA_STATUS_OK if woken sooner; the mutex is held again on every return. */
astra_status astra_cond_wait_ms(astra_cond *cond, astra_mutex *mutex, uint32_t milliseconds);

/* Wakes one thread waiting on the condition, if any. */
astra_status astra_cond_signal(astra_cond *cond);

/* Wakes every thread waiting on the condition. */
astra_status astra_cond_broadcast(astra_cond *cond);

/* Frees what the condition holds and makes it ASTRA_COND_INIT again. Call it with no thread waiting. */
astra_status astra_cond_destroy(astra_cond *cond);

/* Runs `routine(context)` once for the flag. Every caller returns after it has finished, and sees what it wrote. */
astra_status astra_once_run(astra_once *once, void (*routine)(ASTRA_CONTEXT void *context), ASTRA_CONTEXT void *context);

/* Starts a thread running `routine(context)` and gives its handle in *thread. `context` belongs to the caller
   and must stay valid until `routine` returns. On failure *thread is untouched and nothing is left behind. */
astra_status astra_thread_start(astra_thread **thread, void (*routine)(ASTRA_CONTEXT void *context), ASTRA_CONTEXT void *context);

/* Waits for the thread to end, frees its handle and sets *thread to NULL. Requires exclusive access to *thread:
   consumption invalidates any alias, and a cleared or NULL handle returns ASTRA_ERR_INVALID. Returns ASTRA_ERR_DEADLOCK
   from the thread itself. When the system fails the wait or close, the handle stays owned and *thread is
   untouched so the call may be repeated. */
astra_status astra_thread_join(astra_thread **thread);

/* Lets the thread run on without a join, frees its handle when it ends and sets *thread to NULL. Requires
   exclusive access to *thread: consumption invalidates any alias, and a cleared or NULL handle returns
   ASTRA_ERR_INVALID. When the system fails the close, the handle stays owned and *thread is untouched so the call
   may be repeated. */
astra_status astra_thread_detach(astra_thread **thread);

/* The calling thread's non-zero 64-bit number: unique in the process and never reused for SDK-started threads
   and all threads while FLS is available (on Windows Tier 0, identity and TLS slots are backed by FLS, so a
   host that switches Windows fibers on one OS thread observes per-fiber FLS state). Under Tier 0 FLS exhaustion
   on Windows, up to 256 host-created threads use a static fallback table keyed by native TID and stack base (an
   exited host thread's slot can match a later host thread reusing both); beyond 256 slots, an overflow caller
   gets a high-bit native TID that can change on FLS recovery or match another overflow caller reusing that TID. */
uint64_t astra_thread_id(void);

/* The number of the thread a handle names, as astra_thread_id gives it inside that thread, or 0 for NULL. */
uint64_t astra_thread_handle_id(const astra_thread *thread);

/* Lets another ready thread run. */
void astra_thread_yield(void);

/* Sleeps for at least `milliseconds` of monotonic time. */
void astra_thread_sleep_ms(uint32_t milliseconds);

/* Makes a process-lifetime thread-local key (create once and reuse; returns ASTRA_ERR_NO_RESOURCES when exhausted;
   on Windows Tier 0, slots are backed by FLS so fiber switching on one OS thread uses per-fiber FLS state).
   `destructor`, when not NULL, runs with a thread's non-NULL value when that thread ends. */
astra_status astra_tls_create(astra_tls_key *key, void (*destructor)(ASTRA_CONTEXT void *value));

/* The calling thread's value for the key, NULL when it has none. */
ASTRA_CONTEXT void *astra_tls_get(astra_tls_key key);

/* Sets the calling thread's value for the key. */
astra_status astra_tls_set(astra_tls_key key, ASTRA_CONTEXT void *value);

/* Nanoseconds on a clock that only moves forward, from an unspecified start. */
int64_t astra_clock_monotonic_ns(void);

/* Nanoseconds since 1970-01-01 00:00 UTC on the system clock, which the user may set. */
int64_t astra_clock_wall_ns(void);

#ifdef __cplusplus
}
#endif
