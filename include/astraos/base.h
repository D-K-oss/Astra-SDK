/* Astra SDK: start-up, memory and console. Tier 0. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Marks an untyped pointer to bytes the program owns or asked for; expands to nothing in C and C++. */
#ifndef ASTRA_MEMORY
#define ASTRA_MEMORY
#endif

/* Marks an untyped context pointer the caller or SDK passes back to itself; expands to nothing in C and C++. */
#ifndef ASTRA_CONTEXT
#define ASTRA_CONTEXT
#endif

/* Every program defines this. Its result is the exit code. */
int astra_main(void);

/* Zeroed memory, or NULL when there is none. */
ASTRA_MEMORY void *astra_alloc(size_t bytes);

/* Gives memory of astra_alloc back. astra_free(NULL) does nothing. */
void astra_free(ASTRA_MEMORY void *memory);

/* True when the command line has this exact argument, unquoted. */
bool astra_has_argument(const wchar_t *argument);

/* Writes UTF-8 text to standard output; false when it could not all be written. */
bool astra_print(const char *text);

/* The four memory routines are as C defines them, and the compiler calls them too. This one copies between places that do not overlap. */
#ifdef __cplusplus
ASTRA_MEMORY void *memcpy(ASTRA_MEMORY void *to, const ASTRA_MEMORY void *from, size_t bytes);
#else
ASTRA_MEMORY void *memcpy(ASTRA_MEMORY void *restrict to, const ASTRA_MEMORY void *restrict from, size_t bytes);
#endif
ASTRA_MEMORY void *memmove(ASTRA_MEMORY void *to, const ASTRA_MEMORY void *from, size_t bytes); /* Copies between places that may overlap. */
ASTRA_MEMORY void *memset(ASTRA_MEMORY void *to, int value, size_t bytes); /* Fills with one byte. */
int memcmp(const ASTRA_MEMORY void *a, const ASTRA_MEMORY void *b, size_t bytes); /* Compares byte by byte: below, at or above 0. */

#ifdef __cplusplus
}
#endif
