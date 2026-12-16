/* Tests base's public thread interface, <astra-os/thread.h> (D07 T01 §17), through that interface only.
   Builds two ways: for Windows against AstraSDK (tier 0, the test-only path for ExitProcess and the handle
   count), and natively on Linux with -fsanitize=thread against src/thread.c's POSIX backend. With
   -DASTRA_THREADING_TEST_HOOKS it also runs the cases that need the fault and clock hooks of src/thread_hooks.h.
   Before each step it prints "step: <name>", so a harness that stops it at a watchdog can say which step stalled. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <astra-os/base.h>
#include <astra-os/thread.h>

#ifdef ASTRA_THREADING_TEST_HOOKS
#include "../../src/thread_hooks.h"
astra_thread_hooks g_astra_thread_hooks;
#endif

#ifdef _WIN32
__declspec(dllimport) void ExitProcess(unsigned int code);
__declspec(dllimport) int GetProcessHandleCount(void *process, unsigned long *count);
__declspec(dllimport) void *GetCurrentProcess(void);
__declspec(dllimport) void *CreateThread(void *sec, size_t stack, unsigned long (*fn)(void *), void *param, unsigned long flags, unsigned long *tid);
__declspec(dllimport) unsigned long WaitForSingleObject(void *h, unsigned long ms);
__declspec(dllimport) int CloseHandle(void *h);
static void test_exit(int code) { ExitProcess((unsigned int)code); }
static long handle_count(void) {
    unsigned long n = 0;
    return GetProcessHandleCount(GetCurrentProcess(), &n) ? (long)n : -1;
}
#else
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
void *astra_alloc(size_t bytes) { return calloc(1, bytes); }
void astra_free(void *p) { free(p); }
bool astra_print(const char *s) { return fputs(s, stdout) >= 0 && fflush(stdout) == 0; }
static void test_exit(int code) { exit(code); }
static long handle_count(void) { return -1; }
#endif

static void put_u64(uint64_t v) {
    char buf[24];
    int i = 23;
    buf[i] = 0;
    do {
        buf[--i] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v && i > 0);
    astra_print(&buf[i]);
}

static void fail_at(int code, const char *msg) {
    astra_print("FAIL: ");
    astra_print(msg);
    astra_print("\n");
    test_exit(code);
}

static void step(const char *name) {
    astra_print("step: ");
    astra_print(name);
    astra_print("\n");
}

#define CHECK(code, cond, msg) do { if (!(cond)) fail_at((code), (msg)); } while (0)

static void lock_ok(astra_mutex *m) { CHECK(90, astra_mutex_lock(m) == ASTRA_STATUS_OK, "lock"); }
static void unlock_ok(astra_mutex *m) { CHECK(91, astra_mutex_unlock(m) == ASTRA_STATUS_OK, "unlock"); }

static void join_ok(astra_thread **t) { CHECK(92, astra_thread_join(t) == ASTRA_STATUS_OK && *t == NULL, "join"); }

/* -------------------------------------------------------------------------- */
/* Mutex                                                                      */
/* -------------------------------------------------------------------------- */

#define STRESS_THREADS 8
#define STRESS_ROUNDS 100000

static astra_mutex g_mu = ASTRA_MUTEX_INIT;
static uint64_t g_total = 0;

static void stress_worker(void *ctx) {
    (void)ctx;
    for (int i = 0; i < STRESS_ROUNDS; i++) {
        lock_ok(&g_mu);
        g_total++;
        unlock_ok(&g_mu);
    }
}

typedef struct holder {
    astra_mutex *m;
    astra_mutex gate;
    astra_cond cv;
    int state; /* 0 starting, 1 holding, 2 released */
} holder;

static void hold_until_told(void *ctx) {
    holder *h = (holder *)ctx;
    lock_ok(h->m);
    lock_ok(&h->gate);
    h->state = 1;
    CHECK(10, astra_cond_broadcast(&h->cv) == ASTRA_STATUS_OK, "holder broadcast");
    while (h->state == 1) CHECK(11, astra_cond_wait(&h->cv, &h->gate) == ASTRA_STATUS_OK, "holder wait");
    unlock_ok(&h->gate);
    unlock_ok(h->m);
}

static void test_mutex(void) {
    step("mutex");
    astra_mutex m = ASTRA_MUTEX_INIT;
    CHECK(1, astra_mutex_trylock(&m), "trylock on a free mutex");
    CHECK(2, !astra_mutex_trylock(&m), "trylock on a held mutex is not recursive");
    unlock_ok(&m);
    CHECK(196, astra_mutex_trylock(&m), "trylock succeeds after unlock");
    unlock_ok(&m);

    /* Contention from another thread, and a foreign unlock. */
    holder h = {&m, ASTRA_MUTEX_INIT, ASTRA_COND_INIT, 0};
    astra_thread *t = NULL;
    CHECK(3, astra_thread_start(&t, hold_until_told, &h) == ASTRA_STATUS_OK, "start holder");
    lock_ok(&h.gate);
    while (h.state != 1) CHECK(4, astra_cond_wait(&h.cv, &h.gate) == ASTRA_STATUS_OK, "wait for holder");
    CHECK(5, !astra_mutex_trylock(&m), "trylock under contention");
    CHECK(6, astra_mutex_unlock(&m) == ASTRA_ERR_NOT_OWNER, "foreign unlock refused");
    CHECK(7, astra_mutex_destroy(&m) == ASTRA_ERR_BUSY, "destroy of a held mutex refused");
    h.state = 2;
    CHECK(8, astra_cond_broadcast(&h.cv) == ASTRA_STATUS_OK, "release holder");
    unlock_ok(&h.gate);
    join_ok(&t);
    CHECK(9, astra_mutex_trylock(&m), "free after holder released");
    unlock_ok(&m);
    CHECK(12, astra_mutex_unlock(&m) == ASTRA_ERR_NOT_OWNER, "unlock of a free mutex refused");
    CHECK(13, astra_mutex_destroy(&m) == ASTRA_STATUS_OK && astra_mutex_destroy(&h.gate) == ASTRA_STATUS_OK && astra_cond_destroy(&h.cv) == ASTRA_STATUS_OK, "destroy");

    step("mutex-stress");
    astra_thread *ts[STRESS_THREADS];
    for (int i = 0; i < STRESS_THREADS; i++) CHECK(14, astra_thread_start(&ts[i], stress_worker, NULL) == ASTRA_STATUS_OK, "start worker");
    for (int i = 0; i < STRESS_THREADS; i++) join_ok(&ts[i]);
    CHECK(15, g_total == (uint64_t)STRESS_THREADS * STRESS_ROUNDS, "counted total");
}

/* -------------------------------------------------------------------------- */
/* Condition variable                                                         */
/* -------------------------------------------------------------------------- */

typedef struct waiters {
    astra_mutex m;
    astra_cond cv;     /* workers wait here */
    astra_cond seen;   /* main waits here for the workers' bookkeeping */
    int waiting;
    int woken;
    int go;
} waiters;

static void waiting_worker(void *ctx) {
    waiters *w = (waiters *)ctx;
    lock_ok(&w->m);
    w->waiting++;
    CHECK(20, astra_cond_broadcast(&w->seen) == ASTRA_STATUS_OK, "announce waiting");
    while (!w->go) CHECK(21, astra_cond_wait(&w->cv, &w->m) == ASTRA_STATUS_OK, "worker wait");
    /* The wait returned holding the mutex: unlocking it is legal only for the holder. */
    w->woken++;
    CHECK(22, astra_cond_broadcast(&w->seen) == ASTRA_STATUS_OK, "announce woken");
    unlock_ok(&w->m);
}

/* Waits up to 5 s for `*count` to reach `want`; returns whether it did. Called with w->m held. */
static bool wait_count(waiters *w, int *count, int want) {
    int64_t deadline = astra_clock_monotonic_ns() + 5000000000LL;
    while (*count < want) {
        int64_t now = astra_clock_monotonic_ns();
        if (now >= deadline) return false;
        astra_status s = astra_cond_wait_ms(&w->seen, &w->m, (uint32_t)((deadline - now) / 1000000LL) + 1u);
        CHECK(23, s == ASTRA_STATUS_OK || s == ASTRA_ERR_TIMEOUT, "bookkeeping wait");
    }
    return true;
}

typedef struct foreign_cond_ctx {
    astra_mutex *m;
    astra_cond *cv;
    astra_status s_wait;
    astra_status s_timed;
} foreign_cond_ctx;

static void foreign_cond_worker(void *ctx) {
    foreign_cond_ctx *fc = (foreign_cond_ctx *)ctx;
    fc->s_wait = astra_cond_wait(fc->cv, fc->m);
    fc->s_timed = astra_cond_wait_ms(fc->cv, fc->m, 10u);
}

#ifndef _WIN32
typedef struct cancel_cond_ctx {
    astra_mutex *m;
    astra_cond *cv;
    int waiting;
} cancel_cond_ctx;

static void cancel_unlock_cleanup(void *raw) {
    astra_mutex *m = (astra_mutex *)raw;
    CHECK(202, astra_mutex_unlock(m) == ASTRA_STATUS_OK, "cancelled waiter cleanup unlocks mutex");
}

static void *cancel_cond_worker(void *raw) {
    cancel_cond_ctx *cc = (cancel_cond_ctx *)raw;
    lock_ok(cc->m);
    pthread_cleanup_push(cancel_unlock_cleanup, cc->m);
    __atomic_store_n(&cc->waiting, 1, __ATOMIC_RELEASE);
    for (;;) (void)astra_cond_wait(cc->cv, cc->m);
    pthread_cleanup_pop(0);
    return NULL;
}
#endif

static void test_cond(void) {
    step("cond-signal");
    waiters w = {ASTRA_MUTEX_INIT, ASTRA_COND_INIT, ASTRA_COND_INIT, 0, 0, 0};
    astra_thread *t = NULL;
    CHECK(24, astra_thread_start(&t, waiting_worker, &w) == ASTRA_STATUS_OK, "start waiter");
    lock_ok(&w.m);
    CHECK(25, wait_count(&w, &w.waiting, 1), "waiter registered");
    /* The worker is inside astra_cond_wait, so it released the mutex we now hold. */
    w.go = 1;
    CHECK(26, astra_cond_signal(&w.cv) == ASTRA_STATUS_OK, "signal");
    CHECK(27, wait_count(&w, &w.woken, 1), "signal woke the waiting worker");
    unlock_ok(&w.m);
    join_ok(&t);

    step("cond-broadcast");
    waiters b = {ASTRA_MUTEX_INIT, ASTRA_COND_INIT, ASTRA_COND_INIT, 0, 0, 0};
    astra_thread *ts[STRESS_THREADS];
    for (int i = 0; i < STRESS_THREADS; i++) CHECK(28, astra_thread_start(&ts[i], waiting_worker, &b) == ASTRA_STATUS_OK, "start waiters");
    lock_ok(&b.m);
    CHECK(29, wait_count(&b, &b.waiting, STRESS_THREADS), "all waiters registered");
    b.go = 1;
    CHECK(30, astra_cond_broadcast(&b.cv) == ASTRA_STATUS_OK, "broadcast");
    if (!wait_count(&b, &b.woken, STRESS_THREADS)) fail_at(31, "broadcast woke every waiting worker");
    unlock_ok(&b.m);
    for (int i = 0; i < STRESS_THREADS; i++) join_ok(&ts[i]);

    step("cond-not-owner");
    astra_mutex m = ASTRA_MUTEX_INIT;
    astra_cond cv = ASTRA_COND_INIT;
    CHECK(32, astra_cond_wait(&cv, &m) == ASTRA_ERR_NOT_OWNER, "wait without the mutex refused");
    CHECK(33, astra_cond_wait_ms(&cv, &m, 10u) == ASTRA_ERR_NOT_OWNER, "timed wait without the mutex refused");
    lock_ok(&m);
    foreign_cond_ctx fc = {&m, &cv, ASTRA_STATUS_OK, ASTRA_STATUS_OK};
    astra_thread *ft = NULL;
    CHECK(197, astra_thread_start(&ft, foreign_cond_worker, &fc) == ASTRA_STATUS_OK, "start foreign cond worker");
    join_ok(&ft);
    CHECK(198, fc.s_wait == ASTRA_ERR_NOT_OWNER && fc.s_timed == ASTRA_ERR_NOT_OWNER,
          "foreign wait and timed wait refused while another thread holds mutex");
    unlock_ok(&m);
    CHECK(199, astra_cond_destroy(&cv) == ASTRA_STATUS_OK && astra_mutex_destroy(&m) == ASTRA_STATUS_OK, "destroy foreign cond");
#ifndef _WIN32
    {
        astra_mutex cm = ASTRA_MUTEX_INIT;
        astra_cond ccv = ASTRA_COND_INIT;
        cancel_cond_ctx cc = {&cm, &ccv, 0};
        pthread_t cpt;
        CHECK(203, pthread_create(&cpt, NULL, cancel_cond_worker, &cc) == 0, "start cancel cond worker");
        while (!__atomic_load_n(&cc.waiting, __ATOMIC_ACQUIRE)) astra_thread_yield();
        lock_ok(&cm);
        unlock_ok(&cm);
        CHECK(204, pthread_cancel(cpt) == 0, "cancel cond waiter");
        CHECK(205, pthread_join(cpt, NULL) == 0, "join cancelled cond waiter");
        CHECK(206, astra_mutex_trylock(&cm), "mutex available after cancelled cond wait");
        unlock_ok(&cm);
        CHECK(207, astra_cond_destroy(&ccv) == ASTRA_STATUS_OK && astra_mutex_destroy(&cm) == ASTRA_STATUS_OK, "destroy cancel cond");
    }
#endif
    CHECK(34, astra_mutex_destroy(&w.m) == ASTRA_STATUS_OK && astra_cond_destroy(&w.cv) == ASTRA_STATUS_OK && astra_cond_destroy(&w.seen) == ASTRA_STATUS_OK, "destroy w");
    CHECK(35, astra_mutex_destroy(&b.m) == ASTRA_STATUS_OK && astra_cond_destroy(&b.cv) == ASTRA_STATUS_OK && astra_cond_destroy(&b.seen) == ASTRA_STATUS_OK, "destroy b");
}

/* -------------------------------------------------------------------------- */
/* Timed waits                                                                */
/* -------------------------------------------------------------------------- */

typedef struct early {
    astra_mutex m;
    astra_cond cv;
    int ready;
} early;

static void early_signaller(void *ctx) {
    early *e = (early *)ctx;
    astra_thread_sleep_ms(20u);
    lock_ok(&e->m);
    e->ready = 1;
    CHECK(40, astra_cond_signal(&e->cv) == ASTRA_STATUS_OK, "early signal");
    unlock_ok(&e->m);
}

static void test_timed(void) {
    step("timed");
    astra_mutex m = ASTRA_MUTEX_INIT;
    astra_cond cv = ASTRA_COND_INIT;
    lock_ok(&m);
    int64_t t0 = astra_clock_monotonic_ns();
    astra_status s = astra_cond_wait_ms(&cv, &m, 10u);
    int64_t t1 = astra_clock_monotonic_ns();
    CHECK(41, s == ASTRA_ERR_TIMEOUT, "10 ms wait times out");
    CHECK(42, t1 - t0 >= 10000000LL, "10 ms wait lasted at least 10 ms");
    CHECK(43, astra_cond_wait_ms(&cv, &m, 0u) == ASTRA_ERR_TIMEOUT, "zero wait polls");
    unlock_ok(&m); /* held on every return */

    early e = {ASTRA_MUTEX_INIT, ASTRA_COND_INIT, 0};
    astra_thread *t = NULL;
    lock_ok(&e.m);
    CHECK(44, astra_thread_start(&t, early_signaller, &e) == ASTRA_STATUS_OK, "start signaller");
    s = ASTRA_STATUS_OK;
    while (!e.ready && s == ASTRA_STATUS_OK) s = astra_cond_wait_ms(&e.cv, &e.m, 60000u);
    CHECK(45, s == ASTRA_STATUS_OK && e.ready, "an early signal ends a long wait with ASTRA_STATUS_OK");
    unlock_ok(&e.m);
    join_ok(&t);
    CHECK(46, astra_cond_destroy(&cv) == ASTRA_STATUS_OK && astra_mutex_destroy(&m) == ASTRA_STATUS_OK, "destroy timed");

    step("sleep");
    t0 = astra_clock_monotonic_ns();
    astra_thread_sleep_ms(15u);
    CHECK(47, astra_clock_monotonic_ns() - t0 >= 15000000LL, "sleep lasted at least 15 ms");
    int64_t wall = astra_clock_wall_ns();
    CHECK(48, wall > 1577836800LL * 1000000000LL, "wall clock after 2020");
    astra_print("wall_ns: ");
    put_u64((uint64_t)wall);
    astra_print("\n");
}

#ifdef ASTRA_THREADING_TEST_HOOKS
static void test_timed_hooks(void) {
    step("timed-hooks");
    astra_mutex m = ASTRA_MUTEX_INIT;
    astra_cond cv = ASTRA_COND_INIT;
    g_astra_thread_hooks = (astra_thread_hooks){0};
    g_astra_thread_hooks.override_mono_ns = true;
    g_astra_thread_hooks.fake_mono_ns = 1000000000LL;
    g_astra_thread_hooks.fake_cond_waits = true;
    lock_ok(&m);
    astra_status s = astra_cond_wait_ms(&cv, &m, UINT32_MAX - 1u);
    CHECK(49, s == ASTRA_ERR_TIMEOUT, "longest finite wait ends");
    CHECK(50, g_astra_thread_hooks.cond_wait_calls >= 2, "longest finite wait split into multiple steps");
    CHECK(51, g_astra_thread_hooks.last_cond_wait_ms != UINT32_MAX, "no system wait was made infinite");
    CHECK(52, g_astra_thread_hooks.fake_mono_ns - 1000000000LL >= (int64_t)(UINT32_MAX - 1u) * 1000000LL, "waited the whole span");
#ifndef _WIN32
    astra_cond cv_oom = ASTRA_COND_INIT;
    g_astra_thread_hooks = (astra_thread_hooks){0};
    g_astra_thread_hooks.fail_alloc = true;
    CHECK(53, astra_cond_wait_ms(&cv_oom, &m, 10u) == ASTRA_ERR_NO_MEMORY, "cond wait reports OOM on lazy alloc failure");
    g_astra_thread_hooks = (astra_thread_hooks){0};
#endif
    unlock_ok(&m);
    CHECK(54, astra_cond_destroy(&cv) == ASTRA_STATUS_OK && astra_mutex_destroy(&m) == ASTRA_STATUS_OK, "destroy timed-hooks");
    g_astra_thread_hooks = (astra_thread_hooks){0};
}
#endif

/* -------------------------------------------------------------------------- */
/* Once                                                                       */
/* -------------------------------------------------------------------------- */

static astra_once g_once = ASTRA_ONCE_INIT;
static int g_once_runs = 0;
static int g_once_value = 0;
static int g_once_go = 0;
static int g_once_seen[STRESS_THREADS];

static void once_routine(void *ctx) {
    __atomic_fetch_add(&g_once_runs, 1, __ATOMIC_RELAXED);
    astra_thread_sleep_ms(5u); /* let the racers pile up */
    g_once_value = *(int *)ctx;
}

static void once_racer(void *ctx) {
    int idx = (int)(intptr_t)ctx;
    while (!__atomic_load_n(&g_once_go, __ATOMIC_ACQUIRE)) astra_thread_yield();
    static int published = 4242;
    CHECK(60, astra_once_run(&g_once, once_routine, &published) == ASTRA_STATUS_OK, "once run");
    g_once_seen[idx] = g_once_value;
}

static void test_once(void) {
    step("once");
    astra_thread *ts[STRESS_THREADS];
    for (int i = 0; i < STRESS_THREADS; i++) CHECK(61, astra_thread_start(&ts[i], once_racer, (void *)(intptr_t)i) == ASTRA_STATUS_OK, "start racer");
    __atomic_store_n(&g_once_go, 1, __ATOMIC_RELEASE);
    for (int i = 0; i < STRESS_THREADS; i++) join_ok(&ts[i]);
    CHECK(62, g_once_runs == 1, "the routine ran once");
    for (int i = 0; i < STRESS_THREADS; i++) CHECK(63, g_once_seen[i] == 4242, "every caller saw the published value");
}

/* -------------------------------------------------------------------------- */
/* Thread ownership                                                           */
/* -------------------------------------------------------------------------- */

typedef struct gate {
    astra_mutex m;
    astra_cond cv;
    int open;
    int done;
    uint64_t inner_id;
    astra_thread *self;
    astra_status self_join;
} gate;

static void gated(void *ctx) {
    gate *g = (gate *)ctx;
    lock_ok(&g->m);
    g->inner_id = astra_thread_id();
    while (!g->open) CHECK(70, astra_cond_wait(&g->cv, &g->m) == ASTRA_STATUS_OK, "gated wait");
    if (g->self) g->self_join = astra_thread_join(&g->self);
    g->done = 1;
    CHECK(71, astra_cond_broadcast(&g->cv) == ASTRA_STATUS_OK, "gated done");
    unlock_ok(&g->m);
}

static astra_tls_key g_exit_key;
static void exit_tls_dtor(void *ctx) {
    __atomic_store_n((int *)ctx, 1, __ATOMIC_RELEASE);
}

static void quick_tls_exit(void *ctx) {
    CHECK(178, astra_tls_set(g_exit_key, ctx) == ASTRA_STATUS_OK, "arm exit tls");
}

static void quick(void *ctx) {
    __atomic_store_n((int *)ctx, 1, __ATOMIC_RELEASE);
}

static void test_ownership(void) {
    step("detach-running");
    gate g = {ASTRA_MUTEX_INIT, ASTRA_COND_INIT, 0, 0, 0, NULL, ASTRA_STATUS_OK};
    astra_thread *t = NULL;
    CHECK(72, astra_thread_start(&t, gated, &g) == ASTRA_STATUS_OK, "start gated");
    uint64_t handle_id = astra_thread_handle_id(t);
    CHECK(73, astra_thread_detach(&t) == ASTRA_STATUS_OK && t == NULL, "detach a running thread");
    CHECK(74, astra_thread_detach(&t) == ASTRA_ERR_INVALID, "detach a consumed handle refused");
    lock_ok(&g.m);
    g.open = 1;
    CHECK(75, astra_cond_broadcast(&g.cv) == ASTRA_STATUS_OK, "open gate");
    while (!g.done) CHECK(76, astra_cond_wait(&g.cv, &g.m) == ASTRA_STATUS_OK, "wait for detached");
    unlock_ok(&g.m);
    CHECK(77, g.inner_id == handle_id && handle_id != 0u && handle_id != astra_thread_id(), "thread numbers");

    step("join-finished");
    int flag = 0;
    CHECK(177, astra_tls_create(&g_exit_key, exit_tls_dtor) == ASTRA_STATUS_OK, "create exit tls key");
    CHECK(78, astra_thread_start(&t, quick_tls_exit, &flag) == ASTRA_STATUS_OK, "start quick");
    while (!__atomic_load_n(&flag, __ATOMIC_ACQUIRE)) astra_thread_yield();
    astra_thread_sleep_ms(5u);
    join_ok(&t);
    CHECK(79, astra_thread_join(&t) == ASTRA_ERR_INVALID, "join a consumed handle refused");
    CHECK(80, astra_thread_join(NULL) == ASTRA_ERR_INVALID && astra_thread_start(NULL, quick, &flag) == ASTRA_ERR_INVALID, "null arguments");

    step("self-join");
    gate s = {ASTRA_MUTEX_INIT, ASTRA_COND_INIT, 0, 0, 0, NULL, ASTRA_STATUS_OK};
    CHECK(81, astra_thread_start(&t, gated, &s) == ASTRA_STATUS_OK, "start self-joiner");
    lock_ok(&s.m);
    s.self = t; /* the thread joins its own handle */
    s.open = 1;
    CHECK(82, astra_cond_broadcast(&s.cv) == ASTRA_STATUS_OK, "open self gate");
    while (!s.done) CHECK(83, astra_cond_wait(&s.cv, &s.m) == ASTRA_STATUS_OK, "wait for self-joiner");
    unlock_ok(&s.m);
    CHECK(84, s.self_join == ASTRA_ERR_DEADLOCK && s.self == t, "self-join refused and the handle kept");
    join_ok(&t);

    step("start-join-cycles");
    long before = handle_count();
    for (int i = 0; i < 1000; i++) {
        flag = 0;
        CHECK(85, astra_thread_start(&t, quick, &flag) == ASTRA_STATUS_OK, "cycle start");
        join_ok(&t);
    }
    long after = handle_count();
#ifdef _WIN32
    CHECK(86, before >= 0 && after >= 0 && after <= before, "1,000 start and join cycles left no handle");
#else
    (void)before;
    (void)after;
#endif
}

#ifdef ASTRA_THREADING_TEST_HOOKS
typedef struct one_shot_racer_ctx {
    int *go;
    int *flag;
    astra_status st;
    astra_thread *t;
} one_shot_racer_ctx;

static void one_shot_start_racer(void *raw) {
    one_shot_racer_ctx *r = (one_shot_racer_ctx *)raw;
    while (!__atomic_load_n(r->go, __ATOMIC_ACQUIRE)) astra_thread_yield();
    r->st = astra_thread_start(&r->t, quick, r->flag);
}

static void test_ownership_hooks(void) {
    step("start-failures");
    int flag = 0;
    astra_thread *t = NULL;
    g_astra_thread_hooks = (astra_thread_hooks){0};
    g_astra_thread_hooks.fail_create = true;
    CHECK(100, astra_thread_start(&t, quick, &flag) == ASTRA_ERR_NO_RESOURCES && t == NULL, "refused thread");
    CHECK(101, g_astra_thread_hooks.alloc_count == g_astra_thread_hooks.free_count, "refused thread leaked nothing");
    CHECK(200, astra_thread_start(&t, quick, &flag) == ASTRA_STATUS_OK && t != NULL, "second start succeeds without reset");
    join_ok(&t);
    {
        int racer_go = 0;
        int racer_flag = 0;
        one_shot_racer_ctx r0 = {&racer_go, &racer_flag, ASTRA_ERR_INVALID, NULL};
        one_shot_racer_ctx r1 = {&racer_go, &racer_flag, ASTRA_ERR_INVALID, NULL};
        astra_thread *h0 = NULL, *h1 = NULL;
        CHECK(208, astra_thread_start(&h0, one_shot_start_racer, &r0) == ASTRA_STATUS_OK, "start racer 0");
        CHECK(209, astra_thread_start(&h1, one_shot_start_racer, &r1) == ASTRA_STATUS_OK, "start racer 1");
        __atomic_store_n(&g_astra_thread_hooks.fail_create, true, __ATOMIC_RELEASE);
        __atomic_store_n(&racer_go, 1, __ATOMIC_RELEASE);
        join_ok(&h0);
        join_ok(&h1);
        int failed = (r0.st == ASTRA_ERR_NO_RESOURCES) + (r1.st == ASTRA_ERR_NO_RESOURCES);
        int passed = (r0.st == ASTRA_STATUS_OK) + (r1.st == ASTRA_STATUS_OK);
        CHECK(210, failed == 1 && passed == 1, "one-shot fail_create failed exactly one concurrent start");
        if (r0.t) join_ok(&r0.t);
        if (r1.t) join_ok(&r1.t);
        CHECK(211, g_astra_thread_hooks.alloc_count == g_astra_thread_hooks.free_count, "concurrent one-shot leaked nothing");
    }
    g_astra_thread_hooks = (astra_thread_hooks){0};
    g_astra_thread_hooks.fail_alloc = true;
    CHECK(102, astra_thread_start(&t, quick, &flag) == ASTRA_ERR_NO_MEMORY && t == NULL, "no memory");
    g_astra_thread_hooks = (astra_thread_hooks){0};

    step("join-retry");
    CHECK(103, astra_thread_start(&t, quick, &flag) == ASTRA_STATUS_OK, "start for retry");
    g_astra_thread_hooks.fail_wait = true;
    CHECK(104, astra_thread_join(&t) == ASTRA_ERR_NO_RESOURCES && t != NULL, "failed wait keeps the handle");
    g_astra_thread_hooks.fail_wait = false;
    g_astra_thread_hooks.fail_close = true;
    CHECK(105, astra_thread_join(&t) == ASTRA_ERR_NO_RESOURCES && t != NULL, "failed close keeps the handle");
    g_astra_thread_hooks.fail_close = false;
    join_ok(&t);

    step("join-after-os-exit");
    gate exit_g = {ASTRA_MUTEX_INIT, ASTRA_COND_INIT, 0, 0, 0, NULL, ASTRA_STATUS_OK};
    CHECK(179, astra_thread_start(&t, gated, &exit_g) == ASTRA_STATUS_OK, "start for os-exit join");
    lock_ok(&exit_g.m);
    while (exit_g.inner_id == 0u) {
        unlock_ok(&exit_g.m);
        astra_thread_yield();
        lock_ok(&exit_g.m);
    }
    CHECK(180, !__astra_test_thread_has_exited(t), "running worker not reported exited");
    exit_g.open = 1;
    CHECK(181, astra_cond_broadcast(&exit_g.cv) == ASTRA_STATUS_OK, "open os-exit gate");
    unlock_ok(&exit_g.m);
    while (!__astra_test_thread_has_exited(t)) astra_thread_yield();
    CHECK(182, __astra_test_thread_has_exited(t), "worker OS thread exited before join");
    join_ok(&t);
    CHECK(183, astra_cond_destroy(&exit_g.cv) == ASTRA_STATUS_OK && astra_mutex_destroy(&exit_g.m) == ASTRA_STATUS_OK, "destroy exit_g");

    step("control-blocks");
    g_astra_thread_hooks = (astra_thread_hooks){0};
    for (int i = 0; i < 1000; i++) {
        CHECK(106, astra_thread_start(&t, quick, &flag) == ASTRA_STATUS_OK, "counted start");
        join_ok(&t);
    }
    CHECK(107, g_astra_thread_hooks.alloc_count >= 1000u, "control blocks counted");
    CHECK(108, g_astra_thread_hooks.alloc_count == g_astra_thread_hooks.free_count, "every control block freed");

    step("destroy-reuse");
    g_astra_thread_hooks = (astra_thread_hooks){0};
    astra_mutex m = ASTRA_MUTEX_INIT;
    astra_cond cv = ASTRA_COND_INIT;
    for (int round = 0; round < 2; round++) {
        lock_ok(&m);
        CHECK(109, astra_cond_signal(&cv) == ASTRA_STATUS_OK, "use cond");
        CHECK(110, astra_cond_wait_ms(&cv, &m, 1u) == ASTRA_ERR_TIMEOUT, "use timed wait");
        unlock_ok(&m);
        CHECK(111, astra_cond_destroy(&cv) == ASTRA_STATUS_OK && astra_mutex_destroy(&m) == ASTRA_STATUS_OK, "destroy");
        CHECK(112, m.state_ == 0u && m.owner_ == 0u && cv.state_ == 0u, "destroy left the initial value");
    }
    CHECK(113, g_astra_thread_hooks.alloc_count == g_astra_thread_hooks.free_count, "destroy freed what use allocated");
    step("tls-exhaustion");
    g_astra_thread_hooks.fail_tls_create = true;
    astra_tls_key ek = 0u;
    CHECK(201, astra_tls_create(&ek, NULL) == ASTRA_ERR_NO_RESOURCES, "tls create reports exhaustion");
    g_astra_thread_hooks = (astra_thread_hooks){0};
}
#endif

/* -------------------------------------------------------------------------- */
/* Thread-local keys                                                          */
/* -------------------------------------------------------------------------- */

static int g_tls_destroyed = 0;
static astra_tls_key g_key;

static void tls_destructor(void *value) {
    CHECK(120, value == (void *)&g_key, "destructor got the thread's value");
    __atomic_fetch_add(&g_tls_destroyed, 1, __ATOMIC_RELAXED);
}

static void tls_worker(void *ctx) {
    (void)ctx;
    CHECK(121, astra_tls_get(g_key) == NULL, "a new thread starts with no value");
    CHECK(122, astra_tls_set(g_key, &g_key) == ASTRA_STATUS_OK && astra_tls_get(g_key) == (void *)&g_key, "set and get");
}

static void test_tls(void) {
    step("tls");
    CHECK(123, astra_tls_create(&g_key, tls_destructor) == ASTRA_STATUS_OK, "create key");
    astra_thread *t = NULL;
    CHECK(124, astra_thread_start(&t, tls_worker, NULL) == ASTRA_STATUS_OK, "start tls worker");
    join_ok(&t);
    CHECK(125, __atomic_load_n(&g_tls_destroyed, __ATOMIC_RELAXED) == 1, "destructor ran at thread exit");
    CHECK(126, astra_tls_get(g_key) == NULL, "main thread value untouched");
}

#ifdef _WIN32
static unsigned long native_tid_worker(void *ctx) {
    uint64_t *out = (uint64_t *)ctx;
    *out = astra_thread_id();
    return 0u;
}

static void test_native_thread_ids_never_reused(void) {
    step("native-tid-unique");
    uint64_t ids[32];
    for (int i = 0; i < 32; i++) {
        ids[i] = 0u;
        void *h = CreateThread(NULL, 0, native_tid_worker, &ids[i], 0u, NULL);
        CHECK(131, h != NULL, "native CreateThread");
        CHECK(132, WaitForSingleObject(h, 0xFFFFFFFFu) == 0u, "native thread join");
        CHECK(133, CloseHandle(h) != 0, "native thread close");
        CHECK(134, ids[i] != 0u && ids[i] != astra_thread_id(), "native worker got non-zero distinct id");
        for (int j = 0; j < i; j++) {
            CHECK(135, ids[i] != ids[j], "native worker id was never reused");
        }
    }
}

#ifdef ASTRA_THREADING_TEST_HOOKS
typedef struct fls_barrier {
    astra_mutex mu;
    astra_cond cv_ready;
    astra_cond cv_release;
    int ready;
    int release;
} fls_barrier;

typedef struct fls_alloc_ctx {
    astra_mutex mu;
    astra_status lock_s;
    astra_status unlock_s;
    uint64_t id1;
    uint64_t id2;
    fls_barrier *barrier;
} fls_alloc_ctx;

static unsigned long fls_alloc_recovery_worker(void *raw) {
    fls_alloc_ctx *c = (fls_alloc_ctx *)raw;
    c->id1 = astra_thread_id();
    c->lock_s = astra_mutex_lock(&c->mu);
    if (c->barrier) {
        lock_ok(&c->barrier->mu);
        c->barrier->ready++;
        CHECK(184, astra_cond_signal(&c->barrier->cv_ready) == ASTRA_STATUS_OK, "signal barrier ready");
        while (!c->barrier->release) {
            CHECK(185, astra_cond_wait(&c->barrier->cv_release, &c->barrier->mu) == ASTRA_STATUS_OK, "wait barrier release");
        }
        unlock_ok(&c->barrier->mu);
    } else {
        /* FLS key allocation (and optional OOM) recovers while the mutex is held. */
        __atomic_store_n(&g_astra_thread_hooks.fail_fls_alloc, false, __ATOMIC_RELEASE);
        __atomic_store_n(&g_astra_thread_hooks.fail_alloc, false, __ATOMIC_RELEASE);
    }
    c->unlock_s = astra_mutex_unlock(&c->mu);
    c->id2 = astra_thread_id();
    return 0u;
}

static void test_fls_alloc_recovery(void) {
    step("fls-alloc-recovery");
    fls_alloc_ctx c = {ASTRA_MUTEX_INIT, ASTRA_ERR_INVALID, ASTRA_ERR_INVALID, 0u, 0u, NULL};
    g_astra_thread_hooks = (astra_thread_hooks){0};
    __atomic_store_n(&g_astra_thread_hooks.fail_fls_alloc, true, __ATOMIC_RELEASE);
    void *h = CreateThread(NULL, 0, fls_alloc_recovery_worker, &c, 0u, NULL);
    CHECK(136, h != NULL, "fls recovery CreateThread");
    CHECK(137, WaitForSingleObject(h, 0xFFFFFFFFu) == 0u, "fls recovery wait");
    CHECK(138, CloseHandle(h) != 0, "fls recovery close");
    g_astra_thread_hooks = (astra_thread_hooks){0};
    CHECK(139, c.lock_s == ASTRA_STATUS_OK && c.unlock_s == ASTRA_STATUS_OK && c.id1 != 0u && c.id1 == c.id2,
          "native caller kept stable id and unlocked mutex across FLS alloc recovery");
    /* A second caller must now acquire and release the same mutex cleanly. */
    CHECK(160, astra_mutex_lock(&c.mu) == ASTRA_STATUS_OK && astra_mutex_unlock(&c.mu) == ASTRA_STATUS_OK,
          "second caller acquired mutex after FLS alloc recovery");
    CHECK(161, astra_mutex_destroy(&c.mu) == ASTRA_STATUS_OK, "destroy recovery mutex");

    /* Simultaneous FLS exhaustion and heap allocation failure (fail_alloc = true). */
    fls_alloc_ctx oom_c = {ASTRA_MUTEX_INIT, ASTRA_ERR_INVALID, ASTRA_ERR_INVALID, 0u, 0u, NULL};
    g_astra_thread_hooks = (astra_thread_hooks){0};
    __atomic_store_n(&g_astra_thread_hooks.fail_fls_alloc, true, __ATOMIC_RELEASE);
    __atomic_store_n(&g_astra_thread_hooks.fail_alloc, true, __ATOMIC_RELEASE);
    void *oom_h = CreateThread(NULL, 0, fls_alloc_recovery_worker, &oom_c, 0u, NULL);
    CHECK(186, oom_h != NULL, "fls+oom recovery CreateThread");
    CHECK(187, WaitForSingleObject(oom_h, 0xFFFFFFFFu) == 0u, "fls+oom recovery wait");
    CHECK(188, CloseHandle(oom_h) != 0, "fls+oom recovery close");
    CHECK(189, oom_c.lock_s == ASTRA_STATUS_OK && oom_c.unlock_s == ASTRA_STATUS_OK &&
               oom_c.id1 != 0u && oom_c.id1 == oom_c.id2,
          "native caller kept stable id and unlocked mutex across simultaneous FLS+OOM recovery");
    CHECK(190, g_astra_thread_hooks.alloc_count == g_astra_thread_hooks.free_count,
          "fls+oom fallback path leaked/allocated no heap");
    CHECK(191, astra_mutex_destroy(&oom_c.mu) == ASTRA_STATUS_OK, "destroy fls+oom mutex");
    g_astra_thread_hooks = (astra_thread_hooks){0};

    /* Barrier-synchronized 70 concurrent native threads (> 64) during FLS exhaustion, then fresh ids on recovery. */
    fls_barrier bar = {ASTRA_MUTEX_INIT, ASTRA_COND_INIT, ASTRA_COND_INIT, 0, 0};
    fls_alloc_ctx many[70];
    void *handles[70];
    g_astra_thread_hooks = (astra_thread_hooks){0};
    __atomic_store_n(&g_astra_thread_hooks.fail_fls_alloc, true, __ATOMIC_RELEASE);
    for (int i = 0; i < 70; i++) {
        many[i] = (fls_alloc_ctx){ASTRA_MUTEX_INIT, ASTRA_ERR_INVALID, ASTRA_ERR_INVALID, 0u, 0u, &bar};
        handles[i] = CreateThread(NULL, 0, fls_alloc_recovery_worker, &many[i], 0u, NULL);
        CHECK(162, handles[i] != NULL, "70-worker CreateThread");
    }
    lock_ok(&bar.mu);
    while (bar.ready < 70) {
        CHECK(192, astra_cond_wait(&bar.cv_ready, &bar.mu) == ASTRA_STATUS_OK, "wait for 70 workers in FLS exhaustion");
    }
    __atomic_store_n(&g_astra_thread_hooks.fail_fls_alloc, false, __ATOMIC_RELEASE);
    bar.release = 1;
    CHECK(193, astra_cond_broadcast(&bar.cv_release) == ASTRA_STATUS_OK, "release 70 workers after FLS recovery");
    unlock_ok(&bar.mu);
    for (int i = 0; i < 70; i++) {
        CHECK(163, WaitForSingleObject(handles[i], 0xFFFFFFFFu) == 0u, "70-worker wait");
        CHECK(164, CloseHandle(handles[i]) != 0, "70-worker close");
        CHECK(165, many[i].lock_s == ASTRA_STATUS_OK && many[i].unlock_s == ASTRA_STATUS_OK &&
                   many[i].id1 != 0u && many[i].id1 == many[i].id2,
              "70-worker kept stable id and unlocked mutex");
        CHECK(166, astra_mutex_destroy(&many[i].mu) == ASTRA_STATUS_OK, "destroy 70-worker mutex");
        for (int j = 0; j < i; j++) {
            CHECK(167, many[i].id1 != many[j].id1, "70-worker ids distinct");
        }
    }
    CHECK(194, astra_cond_destroy(&bar.cv_release) == ASTRA_STATUS_OK &&
               astra_cond_destroy(&bar.cv_ready) == ASTRA_STATUS_OK &&
               astra_mutex_destroy(&bar.mu) == ASTRA_STATUS_OK, "destroy bar");
    CHECK(195, g_astra_thread_hooks.alloc_count == g_astra_thread_hooks.free_count, "70-worker alloc_count == free_count");
    g_astra_thread_hooks = (astra_thread_hooks){0};
    uint64_t post_ids[16];
    for (int i = 0; i < 16; i++) {
        post_ids[i] = 0u;
        void *ph = CreateThread(NULL, 0, native_tid_worker, &post_ids[i], 0u, NULL);
        CHECK(168, ph != NULL, "post-recovery CreateThread");
        CHECK(169, WaitForSingleObject(ph, 0xFFFFFFFFu) == 0u, "post-recovery wait");
        CHECK(170, CloseHandle(ph) != 0, "post-recovery close");
        CHECK(171, post_ids[i] != 0u && post_ids[i] != c.id1 && post_ids[i] != oom_c.id1 && post_ids[i] != astra_thread_id(),
              "post-recovery native worker got fresh non-reused id");
        for (int j = 0; j < 70; j++) {
            CHECK(172, post_ids[i] != many[j].id1, "post-recovery id distinct from exhausted workers");
        }
        for (int j = 0; j < i; j++) {
            CHECK(173, post_ids[i] != post_ids[j], "post-recovery ids distinct from each other");
        }
    }
}
#endif
#else
static void posix_exit_worker(void *ctx) {
    (void)ctx;
    pthread_exit(NULL);
}

static astra_mutex g_cancel_mu = ASTRA_MUTEX_INIT;
static astra_cond g_cancel_cv = ASTRA_COND_INIT;
static int g_cancel_in_init = 0;
static int g_cancel_release_init = 0;
static astra_once g_cancel_once = ASTRA_ONCE_INIT;

static void blocking_once_init(void *ctx) {
    (void)ctx;
    lock_ok(&g_cancel_mu);
    g_cancel_in_init = 1;
    CHECK(140, astra_cond_broadcast(&g_cancel_cv) == ASTRA_STATUS_OK, "signal init entered");
    while (!g_cancel_release_init) CHECK(141, astra_cond_wait(&g_cancel_cv, &g_cancel_mu) == ASTRA_STATUS_OK, "wait release");
    unlock_ok(&g_cancel_mu);
}

static void *cancel_waiter_main(void *ctx) {
    (void)ctx;
    (void)astra_once_run(&g_cancel_once, blocking_once_init, NULL);
    return NULL;
}

static void noop_once_init(void *ctx) {
    *(int *)ctx = 1;
}

static void test_posix_cleanup_and_cancel(void) {
    step("posix-cleanup");
#ifdef ASTRA_THREADING_TEST_HOOKS
    g_astra_thread_hooks = (astra_thread_hooks){0};
#endif
    astra_thread *t = NULL;
    CHECK(142, astra_thread_start(&t, posix_exit_worker, NULL) == ASTRA_STATUS_OK, "start pthread_exit worker");
    join_ok(&t);
#ifdef ASTRA_THREADING_TEST_HOOKS
    CHECK(143, g_astra_thread_hooks.alloc_count == g_astra_thread_hooks.free_count, "pthread_exit worker leaked nothing");
    g_astra_thread_hooks = (astra_thread_hooks){0};
#endif

    /* Exercise real waiter cancellation while another thread holds g_cancel_once in state 1. */
    g_cancel_in_init = 0;
    g_cancel_release_init = 0;
    g_cancel_once = (astra_once)ASTRA_ONCE_INIT;
    pthread_t p_init, p_waiter;
    CHECK(147, pthread_create(&p_init, NULL, cancel_waiter_main, NULL) == 0, "create once init thread");
    lock_ok(&g_cancel_mu);
    while (!g_cancel_in_init) CHECK(148, astra_cond_wait(&g_cancel_cv, &g_cancel_mu) == ASTRA_STATUS_OK, "wait once state 1");
    unlock_ok(&g_cancel_mu);
    CHECK(149, pthread_create(&p_waiter, NULL, cancel_waiter_main, NULL) == 0, "create once waiter");
    astra_thread_sleep_ms(10u);
    CHECK(150, pthread_cancel(p_waiter) == 0, "cancel waiting once caller");
    CHECK(151, pthread_join(p_waiter, NULL) == 0, "join cancelled waiter");
    /* A fresh astra_once_run must not deadlock on astra_posix_once_mu after waiter cancellation. */
    astra_once fresh = ASTRA_ONCE_INIT;
    int ran = 0;
    CHECK(152, astra_once_run(&fresh, noop_once_init, &ran) == ASTRA_STATUS_OK && ran == 1, "fresh once after cancel");
    lock_ok(&g_cancel_mu);
    g_cancel_release_init = 1;
    CHECK(153, astra_cond_broadcast(&g_cancel_cv) == ASTRA_STATUS_OK, "release once init");
    unlock_ok(&g_cancel_mu);
    CHECK(154, pthread_join(p_init, NULL) == 0, "join once init");
    CHECK(155, astra_cond_destroy(&g_cancel_cv) == ASTRA_STATUS_OK && astra_mutex_destroy(&g_cancel_mu) == ASTRA_STATUS_OK, "destroy cancel sync");
}
#endif

static int run_all(void) {
    CHECK(130, astra_thread_id() != 0u && astra_thread_id() == astra_thread_id(), "main thread number");
    test_mutex();
    test_cond();
    test_timed();
    test_once();
    test_ownership();
    test_tls();
#ifdef _WIN32
    test_native_thread_ids_never_reused();
#else
    test_posix_cleanup_and_cancel();
#endif
#ifdef ASTRA_THREADING_TEST_HOOKS
    test_timed_hooks();
    test_ownership_hooks();
#ifdef _WIN32
    test_fls_alloc_recovery();
#endif
#endif
    astra_print("thread_test: OK ");
    put_u64(g_total);
    astra_print("\n");
    return 0;
}

#ifdef _WIN32
int astra_main(void) { return run_all(); }
#else
int main(void) { return run_all(); }
#endif
