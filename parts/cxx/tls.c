/* Emulated thread-local storage (__emutls_get_address) over §4 TLS keys (D09 T01 §5/§6).
   Each thread's TLS variable storage is allocated on first access and automatically freed on
   thread exit by the FLS destructor registered via __libcpp_tls_create. Zero Windows headers. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <astra-os/base.h>
#include <astra-os/thread.h>

extern void __astra_set_emutls_exit_hook(void (*fn)(void));

typedef struct astra_emutls_control {
    size_t size;
    size_t align;
    union {
        uintptr_t offset;
        void *ptr;
    } object;
    void *templ;
} astra_emutls_control;

typedef struct astra_thread_dtor_node {
    void (*dtor)(void *);
    void *obj;
    struct astra_thread_dtor_node *next;
} astra_thread_dtor_node;

typedef struct astra_emutls_array {
    size_t cap;
    void **slots;
    astra_thread_dtor_node *atexit_head;
} astra_emutls_array;

void *__dso_handle = (void *)&__dso_handle;

static astra_mutex g_emutls_mu = ASTRA_MUTEX_INIT;
static astra_once g_emutls_once = ASTRA_ONCE_INIT;
static astra_tls_key g_emutls_key = 0;
static uintptr_t g_emutls_next_idx = 0;
static bool g_emutls_key_ready = false;

static void astra_emutls_free_aligned(void *ptr) {
    if (!ptr) return;
    void *raw = ((void **)ptr)[-1];
    astra_free(raw);
}

static void *astra_emutls_alloc_aligned(size_t size, size_t align) {
    if (align < sizeof(void *)) align = sizeof(void *);
    if (size == 0u) size = 1u;
    size_t extra = align - 1u + sizeof(void *);
    if (size > SIZE_MAX - extra) return NULL;
    unsigned char *raw = (unsigned char *)astra_alloc(size + extra);
    if (!raw) return NULL;
    uintptr_t base = (uintptr_t)(raw + sizeof(void *));
    uintptr_t aligned = (base + (align - 1u)) & ~(uintptr_t)(align - 1u);
    ((void **)aligned)[-1] = raw;
    return (void *)aligned;
}

static void astra_emutls_free_array(astra_emutls_array *arr) {
    if (!arr) return;
    /* Run non-trivial thread_local destructors in LIFO order before freeing TLS backing storage. */
    while (arr->atexit_head) {
        astra_thread_dtor_node *node = arr->atexit_head;
        arr->atexit_head = node->next;
        void (*fn)(void *) = node->dtor;
        void *arg = node->obj;
        astra_free(node);
        if (fn) fn(arg);
    }
    for (size_t i = 0; i < arr->cap; i++) {
        if (arr->slots[i]) {
            astra_emutls_free_aligned(arr->slots[i]);
        }
    }
    astra_free(arr->slots);
    astra_free(arr);
}

static void astra_emutls_drain_current_thread(void) {
    if (!g_emutls_key_ready) return;
    astra_emutls_array *arr = (astra_emutls_array *)astra_tls_get(g_emutls_key);
    if (!arr) return;
    /* Drain LIFO destructors while g_emutls_key still holds arr, then clear FLS before freeing. */
    while (arr->atexit_head) {
        astra_thread_dtor_node *node = arr->atexit_head;
        arr->atexit_head = node->next;
        void (*fn)(void *) = node->dtor;
        void *arg = node->obj;
        astra_free(node);
        if (fn) fn(arg);
    }
    (void)astra_tls_set(g_emutls_key, NULL);
    for (size_t i = 0; i < arr->cap; i++) {
        if (arr->slots[i]) {
            astra_emutls_free_aligned(arr->slots[i]);
        }
    }
    astra_free(arr->slots);
    astra_free(arr);
}

extern bool __astra_is_immediate_exit(void);

static void astra_emutls_thread_dtor(void *raw) {
    /* Suppress user thread_local destructors when Windows runs FLS callbacks during _Exit. */
    if (__astra_is_immediate_exit()) return;
    astra_emutls_free_array((astra_emutls_array *)raw);
}

static _Noreturn void astra_emutls_fatal(void) {
    __builtin_trap();
}

extern void __astra_set_tls_exit_runner(void (*fn)(void));

static void astra_emutls_init_key(void *ctx) {
    (void)ctx;
    if (astra_tls_create(&g_emutls_key, astra_emutls_thread_dtor) == ASTRA_STATUS_OK) {
        g_emutls_key_ready = true;
        __astra_set_emutls_exit_hook(astra_emutls_drain_current_thread);
        __astra_set_tls_exit_runner(astra_emutls_drain_current_thread);
    }
}

static astra_emutls_array *astra_emutls_thread_array(void) {
    (void)astra_once_run(&g_emutls_once, astra_emutls_init_key, NULL);
    if (!g_emutls_key_ready) return NULL;
    astra_emutls_array *arr = (astra_emutls_array *)astra_tls_get(g_emutls_key);
    if (!arr) {
        arr = (astra_emutls_array *)astra_alloc(sizeof(*arr));
        if (!arr) return NULL;
        if (astra_tls_set(g_emutls_key, arr) != ASTRA_STATUS_OK) {
            astra_free(arr);
            return NULL;
        }
    }
    return arr;
}

int __cxa_thread_atexit(void (*dtor)(void *), void *obj, void *dso_symbol) {
    (void)dso_symbol;
    if (!dtor) return 0;
    astra_emutls_array *arr = astra_emutls_thread_array();
    if (!arr) astra_emutls_fatal();
    astra_thread_dtor_node *node = (astra_thread_dtor_node *)astra_alloc(sizeof(*node));
    if (!node) astra_emutls_fatal();
    node->dtor = dtor;
    node->obj = obj;
    node->next = arr->atexit_head;
    arr->atexit_head = node;
    return 0;
}

void *__emutls_get_address(astra_emutls_control *ctrl) {
    if (!ctrl) astra_emutls_fatal();
    astra_emutls_array *arr = astra_emutls_thread_array();
    if (!arr) astra_emutls_fatal();

    uintptr_t idx = __atomic_load_n(&ctrl->object.offset, __ATOMIC_ACQUIRE);
    if (idx == 0u) {
        (void)astra_mutex_lock(&g_emutls_mu);
        idx = __atomic_load_n(&ctrl->object.offset, __ATOMIC_RELAXED);
        if (idx == 0u) {
            idx = ++g_emutls_next_idx;
            __atomic_store_n(&ctrl->object.offset, idx, __ATOMIC_RELEASE);
        }
        (void)astra_mutex_unlock(&g_emutls_mu);
    }

    size_t slot = (size_t)(idx - 1u);
    if (slot >= arr->cap) {
        size_t new_cap = arr->cap ? arr->cap * 2u : 16u;
        while (new_cap <= slot) {
            if (new_cap > (SIZE_MAX / 2u) / sizeof(void *)) astra_emutls_fatal();
            new_cap *= 2u;
        }
        void **new_slots = (void **)astra_alloc(new_cap * sizeof(void *));
        if (!new_slots) astra_emutls_fatal();
        if (arr->slots) {
            memcpy(new_slots, arr->slots, arr->cap * sizeof(void *));
            astra_free(arr->slots);
        }
        arr->slots = new_slots;
        arr->cap = new_cap;
    }
    if (!arr->slots[slot]) {
        void *mem = astra_emutls_alloc_aligned(ctrl->size, ctrl->align);
        if (!mem) astra_emutls_fatal();
        if (ctrl->templ && ctrl->size > 0u) {
            memcpy(mem, ctrl->templ, ctrl->size);
        }
        arr->slots[slot] = mem;
    }
    return arr->slots[slot];
}
