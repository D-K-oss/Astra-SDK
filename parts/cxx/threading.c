/* External threading primitives for libc++ (D09 T01 §4), as an adapter over base's <astra-os/thread.h>
   (D07 T01 §17). It calls no system function: every thread, lock, wait, once, key and clock is base's.
   What stays here is libc++'s own contract: errno-style results, the recursive mutex, the absolute
   wall-clock deadline of a timed wait, and nanosecond sleeps. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>
#include <astra-os/base.h>
#include <astra-os/thread.h>
#include "threading_abi.h"

#ifdef _WIN32
#define ASTRA_EPERM     1
#define ASTRA_EAGAIN    11
#define ASTRA_ENOMEM    12
#define ASTRA_EBUSY     16
#define ASTRA_EINVAL    22
#define ASTRA_EDEADLK   36
#define ASTRA_ETIMEDOUT 138
#else
#include <errno.h>
#define ASTRA_EPERM     EPERM
#define ASTRA_EAGAIN    EAGAIN
#define ASTRA_ENOMEM    ENOMEM
#define ASTRA_EBUSY     EBUSY
#define ASTRA_EINVAL    EINVAL
#define ASTRA_EDEADLK   EDEADLK
#define ASTRA_ETIMEDOUT ETIMEDOUT
#endif

/* The longest finite wait base takes in one call, in milliseconds. */
#define ASTRA_MS_CHUNK_MAX 0xFFFFFFFEULL

_Static_assert(sizeof(__libcpp_mutex_t) == sizeof(astra_mutex), "mutex storage size");
_Static_assert(_Alignof(__libcpp_mutex_t) == _Alignof(astra_mutex), "mutex storage align");
_Static_assert(sizeof(__libcpp_condvar_t) == sizeof(astra_cond), "condvar storage size");
_Static_assert(_Alignof(__libcpp_condvar_t) == _Alignof(astra_cond), "condvar storage align");
_Static_assert(sizeof(__libcpp_exec_once_flag) == sizeof(astra_once), "once storage size");
_Static_assert(_Alignof(__libcpp_exec_once_flag) == _Alignof(astra_once), "once storage align");

static inline astra_mutex *astra_as_mutex(__libcpp_mutex_t *m) { return (astra_mutex *)(void *)m; }
static inline astra_cond *astra_as_cond(__libcpp_condvar_t *cv) { return (astra_cond *)(void *)cv; }
static inline astra_once *astra_as_once(__libcpp_exec_once_flag *flag) { return (astra_once *)(void *)flag; }

extern bool __astra_mutex_is_owned(const astra_mutex *mutex);

/* base's results as the errno values libc++ expects. */
static int astra_errno(astra_status s) {
    switch (s) {
    case ASTRA_STATUS_OK: return 0;
    case ASTRA_ERR_NO_MEMORY: return ASTRA_ENOMEM;
    case ASTRA_ERR_NO_RESOURCES: return ASTRA_EAGAIN;
    case ASTRA_ERR_TIMEOUT: return ASTRA_ETIMEDOUT;
    case ASTRA_ERR_NOT_OWNER: return ASTRA_EPERM;
    case ASTRA_ERR_DEADLOCK: return ASTRA_EDEADLK;
    case ASTRA_ERR_BUSY: return ASTRA_EBUSY;
    case ASTRA_ERR_INVALID: return ASTRA_EINVAL;
    }
    return ASTRA_EINVAL;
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
/* Mutexes                                                                    */
/* -------------------------------------------------------------------------- */

int __libcpp_mutex_lock(__libcpp_mutex_t *m) {
    if (!m) return ASTRA_EINVAL;
    return astra_errno(astra_mutex_lock(astra_as_mutex(m)));
}

bool __libcpp_mutex_trylock(__libcpp_mutex_t *m) {
    if (!m) return false;
    return astra_mutex_trylock(astra_as_mutex(m));
}

int __libcpp_mutex_unlock(__libcpp_mutex_t *m) {
    if (!m) return ASTRA_EINVAL;
    return astra_errno(astra_mutex_unlock(astra_as_mutex(m)));
}

int __libcpp_mutex_destroy(__libcpp_mutex_t *m) {
    if (!m) return ASTRA_EINVAL;
    return astra_errno(astra_mutex_destroy(astra_as_mutex(m)));
}

int __libcpp_recursive_mutex_init(__libcpp_recursive_mutex_t *m) {
    if (!m) return ASTRA_EINVAL;
    *astra_as_mutex(&m->__m) = (astra_mutex)ASTRA_MUTEX_INIT;
    __atomic_store_n(&m->__owner, 0ULL, __ATOMIC_RELAXED);
    m->__depth = 0u;
    return 0;
}

int __libcpp_recursive_mutex_lock(__libcpp_recursive_mutex_t *m) {
    if (!m) return ASTRA_EINVAL;
    if (__astra_mutex_is_owned(astra_as_mutex(&m->__m))) {
        if (m->__depth == UINT32_MAX) return ASTRA_EAGAIN;
        m->__depth++;
        return 0;
    }
    int err = astra_errno(astra_mutex_lock(astra_as_mutex(&m->__m)));
    if (err != 0) return err;
    m->__depth = 1u;
    return 0;
}

bool __libcpp_recursive_mutex_trylock(__libcpp_recursive_mutex_t *m) {
    if (!m) return false;
    if (__astra_mutex_is_owned(astra_as_mutex(&m->__m))) {
        if (m->__depth == UINT32_MAX) return false;
        m->__depth++;
        return true;
    }
    if (!astra_mutex_trylock(astra_as_mutex(&m->__m))) return false;
    m->__depth = 1u;
    return true;
}

int __libcpp_recursive_mutex_unlock(__libcpp_recursive_mutex_t *m) {
    if (!m) return ASTRA_EINVAL;
    if (!__astra_mutex_is_owned(astra_as_mutex(&m->__m))) {
        return ASTRA_EPERM;
    }
    if (m->__depth > 1u) {
        m->__depth--;
        return 0;
    }
    m->__depth = 0u;
    return astra_errno(astra_mutex_unlock(astra_as_mutex(&m->__m)));
}

int __libcpp_recursive_mutex_destroy(__libcpp_recursive_mutex_t *m) {
    if (!m) return ASTRA_EINVAL;
    return astra_errno(astra_mutex_destroy(astra_as_mutex(&m->__m)));
}

/* -------------------------------------------------------------------------- */
/* Condition variables                                                        */
/* -------------------------------------------------------------------------- */

int __libcpp_condvar_signal(__libcpp_condvar_t *cv) {
    if (!cv) return ASTRA_EINVAL;
    return astra_errno(astra_cond_signal(astra_as_cond(cv)));
}

int __libcpp_condvar_broadcast(__libcpp_condvar_t *cv) {
    if (!cv) return ASTRA_EINVAL;
    return astra_errno(astra_cond_broadcast(astra_as_cond(cv)));
}

int __libcpp_condvar_wait(__libcpp_condvar_t *cv, __libcpp_mutex_t *m) {
    if (!cv || !m) return ASTRA_EINVAL;
    return astra_errno(astra_cond_wait(astra_as_cond(cv), astra_as_mutex(m)));
}

/* libc++ gives an absolute wall-clock deadline: wait in finite steps and read the wall clock again after each,
   so a step that ends early, a long deadline and a clock set back all end at the deadline. */
int __libcpp_condvar_timedwait(__libcpp_condvar_t *cv, __libcpp_mutex_t *m, __libcpp_timespec_t *ts) {
    if (!cv || !m || !ts) return ASTRA_EINVAL;
    if (ts->tv_nsec < 0 || ts->tv_nsec >= 1000000000L) return ASTRA_EINVAL;
    if (!__astra_mutex_is_owned(astra_as_mutex(m))) {
        return ASTRA_EPERM;
    }
    for (;;) {
        int64_t now_ns = astra_clock_wall_ns();
        int64_t now_sec = now_ns / 1000000000LL;
        int64_t now_rem = now_ns % 1000000000LL;
        if (now_rem < 0) { now_sec -= 1; now_rem += 1000000000LL; }

        /* Compare before subtracting so an extreme tv_sec (INT64_MIN) cannot overflow. */
        int64_t tsec = (int64_t)ts->tv_sec;
        int64_t tnsec = (int64_t)ts->tv_nsec;
        if (tsec < now_sec || (tsec == now_sec && tnsec <= now_rem)) {
            return ASTRA_ETIMEDOUT;
        }

        uint64_t sec_diff = (uint64_t)(tsec - now_sec);
        int64_t nsec_diff = tnsec - now_rem;
        if (nsec_diff < 0) { sec_diff -= 1ULL; nsec_diff += 1000000000LL; }

        uint32_t chunk_ms;
        if (sec_diff > (ASTRA_MS_CHUNK_MAX / 1000ULL)) {
            chunk_ms = (uint32_t)ASTRA_MS_CHUNK_MAX;
        } else {
            chunk_ms = astra_ns_to_chunk_ms(sec_diff * 1000000000ULL + (uint64_t)nsec_diff);
        }

        astra_status r = astra_cond_wait_ms(astra_as_cond(cv), astra_as_mutex(m), chunk_ms);
        if (r == ASTRA_STATUS_OK) return 0;
        if (r != ASTRA_ERR_TIMEOUT) return astra_errno(r);
    }
}

int __libcpp_condvar_destroy(__libcpp_condvar_t *cv) {
    if (!cv) return ASTRA_EINVAL;
    return astra_errno(astra_cond_destroy(astra_as_cond(cv)));
}

/* -------------------------------------------------------------------------- */
/* Once                                                                       */
/* -------------------------------------------------------------------------- */

static void astra_cxx_once_call(void *context) {
    void (*routine)(void) = (void (*)(void))context;
    routine();
}

int __libcpp_execute_once(__libcpp_exec_once_flag *flag, void (*init_routine)(void)) {
    if (!flag || !init_routine) return ASTRA_EINVAL;
    return astra_errno(astra_once_run(astra_as_once(flag), astra_cxx_once_call, (void *)init_routine));
}

/* -------------------------------------------------------------------------- */
/* Threads                                                                    */
/* -------------------------------------------------------------------------- */

bool __libcpp_thread_id_equal(__libcpp_thread_id t1, __libcpp_thread_id t2) {
    return t1 == t2;
}

bool __libcpp_thread_id_less(__libcpp_thread_id t1, __libcpp_thread_id t2) {
    return t1 < t2;
}

bool __libcpp_thread_isnull(const __libcpp_thread_t *t) {
    return !t || *t == 0u;
}

/* libc++'s routine returns a value base's does not take; this box carries it to the thread and is freed there. */
typedef struct astra_cxx_thread_start {
    void *(*func)(void *);
    void *arg;
} astra_cxx_thread_start;

static void astra_cxx_thread_entry(void *context) {
    astra_cxx_thread_start start = *(const astra_cxx_thread_start *)context;
    astra_free(context);
    (void)start.func(start.arg);
}

int __libcpp_thread_create(__libcpp_thread_t *t, void *(*func)(void *), void *arg) {
    if (!t || !func) return ASTRA_EINVAL;
    astra_cxx_thread_start *start = (astra_cxx_thread_start *)astra_alloc(sizeof(*start));
    if (!start) return ASTRA_ENOMEM;
    start->func = func;
    start->arg = arg;
    astra_thread *thread = NULL;
    astra_status s = astra_thread_start(&thread, astra_cxx_thread_entry, start);
    if (s != ASTRA_STATUS_OK) {
        astra_free(start);
        return astra_errno(s);
    }
    *t = (uintptr_t)thread;
    return 0;
}

__libcpp_thread_id __libcpp_thread_get_current_id(void) {
    return astra_thread_id();
}

__libcpp_thread_id __libcpp_thread_get_id(const __libcpp_thread_t *t) {
    if (!t || *t == 0u) return 0ULL;
    return astra_thread_handle_id((const astra_thread *)*t);
}

int __libcpp_thread_join(__libcpp_thread_t *t) {
    if (!t || *t == 0u) return ASTRA_EINVAL;
    astra_thread *thread = (astra_thread *)*t;
    astra_status s = astra_thread_join(&thread);
    if (s == ASTRA_STATUS_OK) *t = 0u;
    return s == ASTRA_ERR_NO_RESOURCES ? ASTRA_EINVAL : astra_errno(s);
}

int __libcpp_thread_detach(__libcpp_thread_t *t) {
    if (!t || *t == 0u) return ASTRA_EINVAL;
    astra_thread *thread = (astra_thread *)*t;
    astra_status s = astra_thread_detach(&thread);
    if (s == ASTRA_STATUS_OK) *t = 0u;
    return s == ASTRA_ERR_NO_RESOURCES ? ASTRA_EINVAL : astra_errno(s);
}

void __libcpp_thread_yield(void) {
    astra_thread_yield();
}

/* Sleeps at least `ns` nanoseconds of monotonic time, in whole-millisecond steps rounded up. */
void __astra_thread_sleep_ns(long long ns) {
    if (ns <= 0) return;
    int64_t start = astra_clock_monotonic_ns();
    uint64_t target_delta = (uint64_t)ns;
    for (;;) {
        int64_t now = astra_clock_monotonic_ns();
        uint64_t elapsed = (now > start) ? (uint64_t)(now - start) : 0ULL;
        if (elapsed >= target_delta) break;
        astra_thread_sleep_ms(astra_ns_to_chunk_ms(target_delta - elapsed));
    }
}

/* -------------------------------------------------------------------------- */
/* Thread-local keys                                                          */
/* -------------------------------------------------------------------------- */

int __libcpp_tls_create(__libcpp_tls_key *key, void (*at_exit)(void *)) {
    if (!key) return ASTRA_EINVAL;
    return astra_errno(astra_tls_create(key, at_exit));
}

void *__libcpp_tls_get(__libcpp_tls_key key) {
    return astra_tls_get(key);
}

int __libcpp_tls_set(__libcpp_tls_key key, void *val) {
    return astra_errno(astra_tls_set(key, val));
}
