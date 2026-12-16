/* Exits 0, or with the number of the first check that failed. */
#include <astra-os/file.h>
#include <astra-os/text.h>

/* More than one page of locals, so the compiler calls the stack probe. */
__attribute__((noinline)) static int deep(int seed) {
    volatile unsigned char page[300000];
    for (size_t i = 0; i < sizeof page; i += 512) page[i] = (unsigned char)(seed + (int)i);
    return page[512 * 100] == (unsigned char)(seed + 51200);
}

static bool count_entry(void *user, const char *name, bool folder) {
    (void)name, (void)folder;
    ++*(int *)user;
    return true;
}

int astra_main(void) {
    unsigned char bytes[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    if (!deep(3)) return 1;
    memmove(bytes + 2, bytes, 6);
    if (memcmp(bytes, (unsigned char[]){0, 1, 0, 1, 2, 3, 4, 5}, 8)) return 2;
    memmove(bytes, bytes + 2, 6);
    if (memcmp(bytes, (unsigned char[]){0, 1, 2, 3, 4, 5, 4, 5}, 8)) return 3;
    unsigned char *memory = astra_alloc(100000);
    if (!memory || memory[0] || memory[99999]) return 4;
    astra_free(memory);
    astra_free(NULL);
    if (!astra_has_argument(L"--last") || !astra_has_argument(L"--first")) return 5;
    if (astra_has_argument(L"--las") || astra_has_argument(L"--lastly") || astra_has_argument(L"")) return 6;
    if (astra_has_argument(L"inside")) return 7;

    int count;
    char **args = astra_args(&count);
    if (!args || count != 6) return 8;
    if (!astra_equal(args[1], "--first") || !astra_equal(args[2], "not inside quotes") || !astra_equal(args[3], "a\"b")) return 9;
    if (!astra_equal(args[4], "tail\\") || !astra_equal(args[5], "--last") || args[6]) return 10;
    astra_args_free(args);

    wchar_t *wide = astra_wide("a\xC3\xA9\xF0\x9F\x9A\x80\xFF");
    if (!wide || wide[1] != 0xE9 || wide[2] != 0xD83D || wide[3] != 0xDE80 || wide[4] != 0xFFFD || wide[5]) return 11;
    char *back = astra_utf8(wide);
    if (!back || !astra_equal(back, "a\xC3\xA9\xF0\x9F\x9A\x80\xEF\xBF\xBD")) return 12;
    astra_free(wide);
    astra_free(back);
    astra_text text = {0};
    astra_add_number(&text, 7, 3), astra_add(&text, "-"), astra_add_number(&text, 18446744073709551615ull, 0);
    if (!astra_equal(text.data, "007-18446744073709551615")) return 13;
    astra_text_free(&text);

    astra_add(&text, "0123456789");
    for (int i = 0; i < 6; i++) astra_add(&text, text.data); /* from itself, through several growths */
    if (text.failed || text.length != 640 || text.data[639] != '9' || text.data[320] != '0') return 22;
    astra_text_free(&text);
    astra_add_number(&text, 5, -2147483647 - 1);
    if (!astra_equal(text.data, "5")) return 23;
    astra_text_free(&text);

    astra_text folder = {0};
    astra_add(&folder, "im-selftest-"), astra_add_number(&folder, astra_now(), 0);
    astra_text file = {0};
    astra_add(&file, folder.data), astra_add(&file, "\\caf\xC3\xA9.txt");
    char *data;
    size_t length;
    if (astra_read(file.data, 10, &data, &length) != ASTRA_MISSING) return 14;
    if (astra_make_folder(folder.data) != ASTRA_OK || astra_make_folder(folder.data) != ASTRA_OK) return 15;
    if (astra_write(file.data, "one", 3, false, "a") != ASTRA_OK || astra_write(file.data, "two", 3, false, "b") != ASTRA_EXISTS) return 16;
    if (astra_read(file.data, 3, &data, &length) != ASTRA_OK || length != 3 || !astra_equal(data, "one")) return 17;
    astra_free(data);
    if (astra_read(file.data, 2, &data, &length) != ASTRA_TOO_LARGE) return 18;
    if (astra_write(file.data, "", 0, true, "c") != ASTRA_OK || astra_read(file.data, 3, &data, &length) != ASTRA_OK || length) return 19;
    astra_free(data);
    int entries = 0;
    if (astra_list(folder.data, count_entry, &entries) != ASTRA_OK || entries != 1) return 20; /* no temporary file is left */
    if (astra_delete(file.data) != ASTRA_OK || astra_exists(file.data)) return 21;
    return 0;
}
