/* Astra SDK: UTF-8 and UTF-16, program arguments and text building. Tier 0. */
#pragma once
#include <astra-os/base.h>

#ifdef __cplusplus
extern "C" {
#endif

/* From UTF-8 to Windows' UTF-16: new memory, zero ended, for astra_free; NULL
   without memory. A malformed unit becomes U+FFFD. */
wchar_t *astra_wide(const char *text);
char *astra_utf8(const wchar_t *text); /* The other way, by the same rules. */

/* The bytes before the zero. */
size_t astra_length(const char *text);

/* Whether two texts have the same bytes. */
bool astra_equal(const char *a, const char *b);

/* The command line as UTF-8, by Windows' own quoting rules, program name first.
   Free with astra_args_free. NULL without memory. */
char **astra_args(int *count);
void astra_args_free(char **args); /* Gives the memory of astra_args back. */

/* Text that grows. After a failed allocation it stays as it was and failed is set. */
typedef struct astra_text {
    char *data; /* zero ended once anything was added */
    size_t length, capacity;
    bool failed;
} astra_text;

/* Adds text to the end. */
void astra_add(astra_text *text, const char *more);
void astra_add_bytes(astra_text *text, const ASTRA_MEMORY void *more, size_t bytes); /* Adds bytes, zeros too. */
void astra_add_number(astra_text *text, uint64_t value, int least_digits); /* Adds a number, with zeros in front up to 24 digits. */
void astra_text_free(astra_text *text); /* Gives the memory back and starts again as empty. */

#ifdef __cplusplus
}
#endif
