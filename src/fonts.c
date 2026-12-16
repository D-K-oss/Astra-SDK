/* Astra SDK: Windows host font discovery using pure Tier-0 kernel32 APIs. */
#include <astra-os/fonts.h>
#include "fontset.h"
#include <windows.h>

static char wf_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static bool wf_ieq(const char *a, const char *b) {
    if (!a || !b) return false;
    while (*a && *b) {
        if (wf_lower(*a) != wf_lower(*b)) return false;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

static size_t wf_wlen(const wchar_t *s) {
    size_t n = 0;
    while (s && s[n]) n++;
    return n;
}

static bool wf_has_font_ext(const wchar_t *name) {
    size_t n = wf_wlen(name);
    if (n < 5u) return false;
    if (name[n - 4] != L'.') return false;
    wchar_t a = name[n - 3], b = name[n - 2], c = name[n - 1];
    if (a >= L'A' && a <= L'Z') a = (wchar_t)(a + 32);
    if (b >= L'A' && b <= L'Z') b = (wchar_t)(b + 32);
    if (c >= L'A' && c <= L'Z') c = (wchar_t)(c + 32);
    return (a == L't' && b == L't' && (c == L'f' || c == L'c')) ||
           (a == L'o' && b == L't' && c == L'f');
}

static bool wf_join_path(wchar_t *dst, size_t cap, const wchar_t *dir, const wchar_t *leaf) {
    size_t dl = wf_wlen(dir);
    size_t ll = wf_wlen(leaf);
    bool need_sep = (dl > 0 && dir[dl - 1] != L'\\' && dir[dl - 1] != L'/');
    if (dl + (need_sep ? 1u : 0u) + ll + 1u > cap) return false;
    size_t pos = 0;
    for (size_t i = 0; i < dl; i++) dst[pos++] = dir[i];
    if (need_sep) dst[pos++] = L'\\';
    for (size_t i = 0; i < ll; i++) dst[pos++] = leaf[i];
    dst[pos] = L'\0';
    return true;
}

static bool wf_read_file(const wchar_t *path, astra_win_font_buffer *out) {
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(f, &sz) || sz.QuadPart < 12 || sz.QuadPart > (64LL * 1024LL * 1024LL)) {
        CloseHandle(f);
        return false;
    }
    size_t total = (size_t)sz.QuadPart;
    uint8_t *mem = (uint8_t *)astra_alloc(total);
    if (!mem) {
        CloseHandle(f);
        return false;
    }
    size_t got = 0;
    while (got < total) {
        DWORD chunk = (total - got > 0x40000000u) ? 0x40000000u : (DWORD)(total - got);
        DWORD nread = 0;
        if (!ReadFile(f, mem + got, chunk, &nread, NULL) || nread == 0) {
            astra_free(mem);
            CloseHandle(f);
            return false;
        }
        got += (size_t)nread;
    }
    CloseHandle(f);
    out->data = mem;
    out->size = total;
    return true;
}

static bool wf_try_file_match(const wchar_t *full_path, const char *family_utf8, astra_win_font_buffer *out_buf) {
    astra_win_font_buffer cand = { NULL, 0u, 0u };
    if (!wf_read_file(full_path, &cand)) return false;
    uint32_t nfaces = astra_fontset_face_count(cand.data, cand.size);
    for (uint32_t fi = 0u; fi < nfaces; fi++) {
        if (astra_fontset_face_has_family(cand.data, cand.size, fi, family_utf8)) {
            cand.face_index = fi;
            *out_buf = cand;
            return true;
        }
    }
    astra_win_font_buffer_free(&cand);
    return false;
}

void astra_win_font_buffer_free(astra_win_font_buffer *buf) {
    if (!buf) return;
    if (buf->data) astra_free(buf->data);
    buf->data = NULL;
    buf->size = 0u;
    buf->face_index = 0u;
}

bool astra_win_fonts_find_family_in_dir(const wchar_t *dir_path, const char *family_utf8, astra_win_font_buffer *out_buf) {
    if (!dir_path || !dir_path[0] || !family_utf8 || !family_utf8[0] || !out_buf) return false;
    out_buf->data = NULL;
    out_buf->size = 0u;
    out_buf->face_index = 0u;

    /* Fast path for well-known Windows system font filenames before scanning the directory. */
    static const struct { const char *family; const wchar_t *file; } k_fast[] = {
        { "Segoe UI Variable", L"SegUIVar.ttf" },
        { "Segoe UI",          L"segoeui.ttf" },
        { "Cascadia Code",     L"CascadiaCode.ttf" },
        { "Selawik",           L"selawk.ttf" },
    };
    wchar_t full[MAX_PATH * 2];
    for (size_t i = 0; i < sizeof(k_fast) / sizeof(k_fast[0]); i++) {
        if (wf_ieq(family_utf8, k_fast[i].family)) {
            if (wf_join_path(full, sizeof(full) / sizeof(full[0]), dir_path, k_fast[i].file)) {
                if (wf_try_file_match(full, family_utf8, out_buf)) return true;
            }
        }
    }

    wchar_t pattern[MAX_PATH * 2];
    if (!wf_join_path(pattern, sizeof(pattern) / sizeof(pattern[0]), dir_path, L"*")) return false;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool found = false;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (!wf_has_font_ext(fd.cFileName)) continue;
        if (wf_join_path(full, sizeof(full) / sizeof(full[0]), dir_path, fd.cFileName)) {
            if (wf_try_file_match(full, family_utf8, out_buf)) {
                found = true;
                break;
            }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return found;
}

bool astra_win_fonts_find_family(const char *family_utf8, astra_win_font_buffer *out_buf) {
    if (!family_utf8 || !family_utf8[0] || !out_buf) return false;
    out_buf->data = NULL;
    out_buf->size = 0u;
    out_buf->face_index = 0u;

    wchar_t env[MAX_PATH];
    wchar_t dir[MAX_PATH * 2];
    DWORD n = GetEnvironmentVariableW(L"WINDIR", env, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        if (wf_join_path(dir, sizeof(dir) / sizeof(dir[0]), env, L"Fonts")) {
            if (astra_win_fonts_find_family_in_dir(dir, family_utf8, out_buf)) return true;
        }
    }
    n = GetEnvironmentVariableW(L"LOCALAPPDATA", env, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        if (wf_join_path(dir, sizeof(dir) / sizeof(dir[0]), env, L"Microsoft\\Windows\\Fonts")) {
            if (astra_win_fonts_find_family_in_dir(dir, family_utf8, out_buf)) return true;
        }
    }
    return false;
}

bool astra_win_fonts_resolve_or_fallback(const wchar_t *override_dir, const char *family_utf8,
                                      const uint8_t *fallback_data, size_t fallback_size,
                                      astra_win_font_buffer *out_buf, bool *out_used_fallback) {
    if (!out_buf) return false;
    out_buf->data = NULL;
    out_buf->size = 0u;
    out_buf->face_index = 0u;
    if (out_used_fallback) *out_used_fallback = false;

    bool found = override_dir
        ? astra_win_fonts_find_family_in_dir(override_dir, family_utf8, out_buf)
        : astra_win_fonts_find_family(family_utf8, out_buf);
    if (found) return true;

    if (!fallback_data || fallback_size < 12u) return false;
    astra_font_face_info info;
    if (!astra_fontset_inspect_face(fallback_data, fallback_size, 0u, &info)) return false;
    uint8_t *copy = (uint8_t *)astra_alloc(fallback_size);
    if (!copy) return false;
    for (size_t i = 0; i < fallback_size; i++) copy[i] = fallback_data[i];
    out_buf->data = copy;
    out_buf->size = fallback_size;
    if (out_used_fallback) *out_used_fallback = true;
    return true;
}
