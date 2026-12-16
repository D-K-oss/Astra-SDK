/* file_reader_test <dir>: exercises astra_file_reader_open, astra_file_reader_read, and astra_file_reader_close on Windows. */
#include <astra-os/file.h>
#include <astra-os/text.h>
#include <windows.h>

_Static_assert(ASTRA_OK == 0, "ASTRA_OK must stay 0");
_Static_assert(ASTRA_EXISTS == 1, "ASTRA_EXISTS must stay 1");
_Static_assert(ASTRA_MISSING == 2, "ASTRA_MISSING must stay 2");
_Static_assert(ASTRA_TOO_LARGE == 3, "ASTRA_TOO_LARGE must stay 3");
_Static_assert(ASTRA_FAILED == 4, "ASTRA_FAILED must stay 4");
_Static_assert(ASTRA_SHARING_VIOLATION >= 5, "ASTRA_SHARING_VIOLATION must be appended");
_Static_assert(ASTRA_ACCESS_DENIED >= 5, "ASTRA_ACCESS_DENIED must be appended");
_Static_assert(ASTRA_SHARING_VIOLATION != ASTRA_ACCESS_DENIED, "new statuses must be distinct");

static char *join_path(const char *dir, const char *name) {
    astra_text t = {0};
    astra_add(&t, dir), astra_add(&t, "\\"), astra_add(&t, name);
    if (t.failed) {
        astra_text_free(&t);
        return NULL;
    }
    return t.data;
}

static bool write_bytes(const char *path, const void *data, size_t len) {
    wchar_t *w = astra_wide(path);
    if (!w) return false;
    HANDLE h = CreateFileW(w, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    astra_free(w);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    BOOL ok = len == 0 || (WriteFile(h, data, (DWORD)len, &wrote, NULL) && wrote == (DWORD)len);
    CloseHandle(h);
    return ok;
}

static bool can_open_exclusive(const char *path) {
    wchar_t *w = astra_wide(path);
    if (!w) return false;
    HANDLE h = CreateFileW(w, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    astra_free(w);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}

static int test_chunked_and_eof(const char *dir) {
    char *p = join_path(dir, "chunked.bin");
    if (!p) return 10;
    enum { TOTAL = 10000 };
    uint8_t *src = astra_alloc(TOTAL);
    if (!src) return astra_free(p), 11;
    for (size_t i = 0; i < TOTAL; i++) src[i] = (uint8_t)((i * 31u + 7u) & 0xFFu);
    if (!write_bytes(p, src, TOTAL)) return astra_free(src), astra_free(p), 12;

    astra_file_reader *r = NULL;
    if (astra_file_reader_open(p, &r) != ASTRA_OK || !r) return astra_free(src), astra_free(p), 13;

    uint8_t buf[4096];
    size_t offset = 0, got = 999;
    astra_result st = ASTRA_OK;
    while ((st = astra_file_reader_read(r, buf, sizeof buf, &got)) == ASTRA_OK && got > 0) {
        if (offset + got > TOTAL) return astra_file_reader_close(r), astra_free(src), astra_free(p), 14;
        for (size_t i = 0; i < got; i++) {
            if (buf[i] != src[offset + i]) return astra_file_reader_close(r), astra_free(src), astra_free(p), 15;
        }
        offset += got;
    }
    if (st != ASTRA_OK || got != 0 || offset != TOTAL) return astra_file_reader_close(r), astra_free(src), astra_free(p), 16;

    got = 777;
    if (astra_file_reader_read(r, buf, sizeof buf, &got) != ASTRA_OK || got != 0)
        return astra_file_reader_close(r), astra_free(src), astra_free(p), 17;

    astra_file_reader_close(r);
    if (!can_open_exclusive(p)) return astra_free(src), astra_free(p), 18;
    astra_free(src), astra_free(p);
    return 0;
}

static int test_empty_and_early_close(const char *dir) {
    char *empty = join_path(dir, "empty.bin");
    if (!empty || !write_bytes(empty, "", 0)) return astra_free(empty), 20;
    astra_file_reader *r = NULL;
    if (astra_file_reader_open(empty, &r) != ASTRA_OK || !r) return astra_free(empty), 21;
    uint8_t buf[64];
    size_t got = 123;
    if (astra_file_reader_read(r, buf, sizeof buf, &got) != ASTRA_OK || got != 0)
        return astra_file_reader_close(r), astra_free(empty), 22;
    astra_file_reader_close(r);
    astra_free(empty);

    char *early = join_path(dir, "early.bin");
    if (!early) return 23;
    uint8_t payload[64];
    for (size_t i = 0; i < sizeof payload; i++) payload[i] = (uint8_t)i;
    if (!write_bytes(early, payload, sizeof payload)) return astra_free(early), 24;
    if (astra_file_reader_open(early, &r) != ASTRA_OK || !r) return astra_free(early), 25;
    got = 0;
    if (astra_file_reader_read(r, buf, 16, &got) != ASTRA_OK || got != 16)
        return astra_file_reader_close(r), astra_free(early), 26;
    astra_file_reader_close(r);
    if (!can_open_exclusive(early)) return astra_free(early), 27;
    astra_free(early);
    return 0;
}

static int test_live_log_and_rename(const char *dir) {
    char *p = join_path(dir, "live.log");
    char *p2 = join_path(dir, "live.log.1");
    if (!p || !p2) return astra_free(p), astra_free(p2), 30;
    wchar_t *wp = astra_wide(p), *wp2 = astra_wide(p2);
    if (!wp || !wp2) return astra_free(wp), astra_free(wp2), astra_free(p), astra_free(p2), 31;

    HANDLE writer = CreateFileW(wp, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                                CREATE_ALWAYS, 0, NULL);
    if (writer == INVALID_HANDLE_VALUE) return astra_free(wp), astra_free(wp2), astra_free(p), astra_free(p2), 32;

    DWORD wrote = 0;
    if (!WriteFile(writer, "line1\n", 6, &wrote, NULL) || wrote != 6)
        return CloseHandle(writer), astra_free(wp), astra_free(wp2), astra_free(p), astra_free(p2), 33;
    FlushFileBuffers(writer);

    astra_file_reader *r = NULL;
    if (astra_file_reader_open(p, &r) != ASTRA_OK || !r)
        return CloseHandle(writer), astra_free(wp), astra_free(wp2), astra_free(p), astra_free(p2), 34;

    char buf[64];
    size_t got = 0;
    if (astra_file_reader_read(r, buf, sizeof buf, &got) != ASTRA_OK || got != 6 || memcmp(buf, "line1\n", 6) != 0)
        return astra_file_reader_close(r), CloseHandle(writer), astra_free(wp), astra_free(wp2), astra_free(p), astra_free(p2), 35;

    if (!WriteFile(writer, "line2\n", 6, &wrote, NULL) || wrote != 6)
        return astra_file_reader_close(r), CloseHandle(writer), astra_free(wp), astra_free(wp2), astra_free(p), astra_free(p2), 36;
    FlushFileBuffers(writer);

    if (astra_file_reader_read(r, buf, sizeof buf, &got) != ASTRA_OK || got != 6 || memcmp(buf, "line2\n", 6) != 0)
        return astra_file_reader_close(r), CloseHandle(writer), astra_free(wp), astra_free(wp2), astra_free(p), astra_free(p2), 37;

    if (!MoveFileExW(wp, wp2, 0))
        return astra_file_reader_close(r), CloseHandle(writer), astra_free(wp), astra_free(wp2), astra_free(p), astra_free(p2), 38;

    astra_file_reader_close(r);
    CloseHandle(writer);
    astra_free(wp), astra_free(wp2), astra_free(p), astra_free(p2);
    return 0;
}

static int run_locked_second_chunk(const char *path) {
    astra_file_reader *r = NULL;
    if (astra_file_reader_open(path, &r) != ASTRA_OK || !r) return 46;

    uint8_t buf[4096];
    size_t got = 0;
    if (astra_file_reader_read(r, buf, sizeof buf, &got) != ASTRA_OK || got != 4096)
        return astra_file_reader_close(r), 47;

    got = 555;
    astra_result st = astra_file_reader_read(r, buf, sizeof buf, &got);
    if (st != ASTRA_FAILED || got != 0) return astra_file_reader_close(r), 48;

    astra_file_reader_close(r);
    if (!astra_print("CLOSED\n")) return 49;

    char *in_data = NULL;
    size_t in_len = 0;
    if (astra_read_input(16, &in_data, &in_len) != ASTRA_OK) return 50;
    astra_free(in_data);

    if (!can_open_exclusive(path)) return 51;
    return 0;
}

static int test_refusals_and_invalid_args(const char *dir) {
    char *held_path = join_path(dir, "held.txt");
    char *miss_path = join_path(dir, "missing.txt");
    if (!held_path || !miss_path || !write_bytes(held_path, "hi", 2)) return astra_free(held_path), astra_free(miss_path), 50;

    wchar_t *wh = astra_wide(held_path);
    if (!wh) return astra_free(held_path), astra_free(miss_path), 51;
    HANDLE hold = CreateFileW(wh, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    astra_free(wh);
    if (hold == INVALID_HANDLE_VALUE) return astra_free(held_path), astra_free(miss_path), 52;

    astra_file_reader *r = (astra_file_reader *)0x1;
    if (astra_file_reader_open(held_path, &r) != ASTRA_SHARING_VIOLATION || r != NULL)
        return CloseHandle(hold), astra_free(held_path), astra_free(miss_path), 53;
    CloseHandle(hold);

    r = (astra_file_reader *)0x1;
    if (astra_file_reader_open(dir, &r) != ASTRA_ACCESS_DENIED || r != NULL)
        return astra_free(held_path), astra_free(miss_path), 54;

    r = (astra_file_reader *)0x1;
    if (astra_file_reader_open(miss_path, &r) != ASTRA_MISSING || r != NULL)
        return astra_free(held_path), astra_free(miss_path), 55;

    r = (astra_file_reader *)0x1;
    if (astra_file_reader_open(NULL, &r) != ASTRA_FAILED || r != NULL)
        return astra_free(held_path), astra_free(miss_path), 56;
    if (astra_file_reader_open(held_path, NULL) != ASTRA_FAILED) return astra_free(held_path), astra_free(miss_path), 57;

    if (astra_file_reader_open(held_path, &r) != ASTRA_OK || !r) return astra_free(held_path), astra_free(miss_path), 58;
    uint8_t buf[8];
    size_t got = 99;
    if (astra_file_reader_read(NULL, buf, sizeof buf, &got) != ASTRA_FAILED || got != 0)
        return astra_file_reader_close(r), astra_free(held_path), astra_free(miss_path), 59;
    got = 99;
    if (astra_file_reader_read(r, NULL, sizeof buf, &got) != ASTRA_FAILED || got != 0)
        return astra_file_reader_close(r), astra_free(held_path), astra_free(miss_path), 60;
    if (astra_file_reader_read(r, buf, sizeof buf, NULL) != ASTRA_FAILED)
        return astra_file_reader_close(r), astra_free(held_path), astra_free(miss_path), 61;
    got = 99;
    if (astra_file_reader_read(r, NULL, 0, &got) != ASTRA_OK || got != 0)
        return astra_file_reader_close(r), astra_free(held_path), astra_free(miss_path), 62;

    astra_file_reader_close(r);
    astra_file_reader_close(NULL);
    astra_free(held_path), astra_free(miss_path);
    return 0;
}

int astra_main(void) {
    int count;
    char **args = astra_args(&count);
    if (!args) return 104;
    int rc = 104;
    if (count == 3 && astra_equal(args[1], "locked-second-chunk")) {
        rc = run_locked_second_chunk(args[2]);
    } else if (count == 2) {
        rc = test_chunked_and_eof(args[1]);
        if (!rc) rc = test_empty_and_early_close(args[1]);
        if (!rc) rc = test_live_log_and_rename(args[1]);
        if (!rc) rc = test_refusals_and_invalid_args(args[1]);
    }
    astra_args_free(args);
    return rc;
}
