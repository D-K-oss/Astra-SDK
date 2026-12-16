#include <astra-os/base.h>
#include <windows.h>

typedef void (*astra_init_fn)(void);
extern astra_init_fn __CTOR_LIST__[];
__attribute__((used, section(".CRT$XCA"))) static astra_init_fn __astra_crt_xca[1] = {0};
__attribute__((used, section(".CRT$XCZ"))) static astra_init_fn __astra_crt_xcz[1] = {0};

static astra_init_fn g_astra_tls_exit_runner = NULL;
static astra_init_fn g_astra_atexit_runner = NULL;
static int g_astra_immediate_exit = 0;

void __astra_set_tls_exit_runner(astra_init_fn fn) {
    __atomic_store_n(&g_astra_tls_exit_runner, fn, __ATOMIC_RELEASE);
}

void __astra_set_atexit_runner(astra_init_fn fn) {
    __atomic_store_n(&g_astra_atexit_runner, fn, __ATOMIC_RELEASE);
}

void __astra_mark_immediate_exit(void) {
    __atomic_store_n(&g_astra_immediate_exit, 1, __ATOMIC_RELEASE);
}

bool __astra_is_immediate_exit(void) {
    return __atomic_load_n(&g_astra_immediate_exit, __ATOMIC_ACQUIRE) != 0;
}

static void astra_run_constructors(void) {
    /* MinGW PE64 .ctors ABI: x86_64-w64-mingw32-clang emits priorities 101..65534 in
       .ctors.<65535-P> (before all defaults) and priority 65535 in .ctors after its own
       TU's defaults, with intra-TU entries reversed so walking __CTOR_LIST__ backwards
       (count down to 1) runs ascending priorities and intra-TU declaration order. */
    uintptr_t first = (uintptr_t)__CTOR_LIST__[0];
    size_t count = 0u;
    if (first == (uintptr_t)-1) {
        while (__CTOR_LIST__[count + 1u] != NULL) count++;
    } else {
        count = (size_t)first;
    }
    for (size_t i = count; i >= 1u; i--) {
        if (__CTOR_LIST__[i] != NULL) __CTOR_LIST__[i]();
    }
    /* Run MSVC-style .CRT$XCU initializers in forward order. */
    uintptr_t cur = (uintptr_t)&__astra_crt_xca[1];
    uintptr_t end = (uintptr_t)&__astra_crt_xcz[0];
    while (cur + sizeof(astra_init_fn) <= end) {
        astra_init_fn fn = *(const astra_init_fn *)cur;
        if (fn) fn();
        cur += sizeof(astra_init_fn);
    }
}

void __astra_run_normal_exit(void) {
    astra_init_fn tls_fn = __atomic_load_n(&g_astra_tls_exit_runner, __ATOMIC_ACQUIRE);
    if (tls_fn) tls_fn();
    astra_init_fn atexit_fn = __atomic_load_n(&g_astra_atexit_runner, __ATOMIC_ACQUIRE);
    if (atexit_fn) atexit_fn();
    /* Normal cleanup has finished; suppress post-ExitProcess FLS user TLS callbacks. */
    __astra_mark_immediate_exit();
}

__attribute__((noreturn)) void __astra_exit_process(int code) {
    ExitProcess((UINT)code);
}

/* The linker's entry point: there is no C runtime. */
__attribute__((noreturn)) void astra_start(void) {
    astra_run_constructors();
    int code = astra_main();
    __astra_run_normal_exit();
    ExitProcess((UINT)code);
}

void *astra_alloc(size_t bytes) {
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, bytes);
}

void astra_free(void *memory) {
    if (memory) HeapFree(GetProcessHeap(), 0, memory);
}

/* Steps over one argument. A backslash before a quote makes it an ordinary
   character, except in the program name, where Windows has no escapes. */
static const wchar_t *skip(const wchar_t *at, bool escapes) {
    size_t slashes = 0;
    for (bool quoted = false; *at && (quoted || (*at != L' ' && *at != L'\t')); at++) {
        if (*at == L'"' && !(escapes && slashes % 2)) quoted = !quoted;
        slashes = *at == L'\\' ? slashes + 1 : 0;
    }
    return at;
}

bool astra_has_argument(const wchar_t *argument) {
    const wchar_t *at = skip(GetCommandLineW(), false);
    while (*at) {
        while (*at == L' ' || *at == L'\t') at++;
        const wchar_t *end = at, *want = argument;
        while (*want && *end == *want) end++, want++;
        if (end != at && !*want && (!*end || *end == L' ' || *end == L'\t')) return true;
        at = skip(at, true);
    }
    return false;
}
