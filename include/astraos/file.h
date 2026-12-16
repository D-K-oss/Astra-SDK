/* Astra SDK: files and folders, with UTF-8 paths. Tier 0. */
#pragma once
#include <astra-os/base.h>

#ifdef __cplusplus
extern "C" {
#endif

/* What became of a file operation. */
typedef enum astra_result {
    ASTRA_OK,
    ASTRA_EXISTS,
    ASTRA_MISSING,
    ASTRA_TOO_LARGE,
    ASTRA_FAILED,
    ASTRA_SHARING_VIOLATION,
    ASTRA_ACCESS_DENIED
} astra_result;

/* An open sequential file reader. Closed with astra_file_reader_close. */
typedef struct astra_file_reader astra_file_reader;

/* The whole file in new memory, with a zero after it. Refuses more than most bytes. A file another program holds or
   locks for a moment is waited out, for up to 2 s from the first refusal. */
astra_result astra_read(const char *path, size_t most, char **data, size_t *length);

/* Opens a file for sequential streaming reads with read, write and delete sharing. Zeroes *out when out is not NULL
   and leaves *out NULL on every failure. Refusals such as ASTRA_SHARING_VIOLATION, ASTRA_ACCESS_DENIED and ASTRA_MISSING are
   returned immediately without waiting. */
astra_result astra_file_reader_open(const char *path, astra_file_reader **out);

/* Reads up to capacity bytes into buffer and writes the byte count to *bytes_read (zeroed on entry when not NULL).
   Returns ASTRA_OK with *bytes_read > 0 on data, ASTRA_OK with *bytes_read == 0 at end of file or when capacity is zero,
   and a non-ASTRA_OK status with *bytes_read == 0 immediately on read failure or invalid arguments. */
astra_result astra_file_reader_read(astra_file_reader *reader, ASTRA_MEMORY void *buffer, size_t capacity, size_t *bytes_read);

/* Closes the file handle and frees reader. Safe to call with NULL. */
void astra_file_reader_close(astra_file_reader *reader);

/* Writes a file so that it is there complete or not at all. With replace false
   it makes the file once: whoever is second gets ASTRA_EXISTS, and a taken name found
   is not waited for. The unique part names the temporary file and must differ
   between callers. A name another program
   holds for a moment is waited out, for up to 2 s from the first refusal. */
astra_result astra_write(const char *path, const ASTRA_MEMORY void *data, size_t length, bool replace, const char *unique);

/* Makes one folder; ASTRA_OK too when it is there. */
astra_result astra_make_folder(const char *path);

/* Moves a file or folder within a disk. Never replaces: ASTRA_EXISTS when the new path is taken. */
astra_result astra_move(const char *from, const char *to);

/* Deletes a file, not a folder. */
astra_result astra_delete(const char *path);

/* Whether anything is at the path, file or folder. */
bool astra_exists(const char *path);

/* Calls each for every entry but . and .., until it gives false. */
astra_result astra_list(const char *path, bool (*each)(ASTRA_CONTEXT void *user, const char *name, bool folder), ASTRA_CONTEXT void *user);

/* All of standard input; ASTRA_TOO_LARGE above most bytes, and ASTRA_FAILED when it
   cannot be read or there is no memory. */
astra_result astra_read_input(size_t most, char **data, size_t *length);

/* Microseconds since 1970, UTC. */
uint64_t astra_now(void);

#ifdef __cplusplus
}
#endif
