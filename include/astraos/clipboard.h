/* Astra SDK: Windows clipboard text, file lists, format enumeration, and private formats. Tier 2. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <astra-os/window.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Forward declaration of the portable host table defined in ui/host.h. */
struct astra_host;

/* Named error codes reported by clipboard operations. */
typedef enum astra_clipboard_error {
    ASTRA_CLIPBOARD_OK = 0,
    ASTRA_CLIPBOARD_ERR_INVALID = 1,
    ASTRA_CLIPBOARD_ERR_BUSY = 2,
    ASTRA_CLIPBOARD_ERR_NO_DATA = 3,
    ASTRA_CLIPBOARD_ERR_MALFORMED = 4,
    ASTRA_CLIPBOARD_ERR_TOO_LARGE = 5,
    ASTRA_CLIPBOARD_ERR_OUT_OF_MEMORY = 6,
    ASTRA_CLIPBOARD_ERR_PARTIAL = 7,
    ASTRA_CLIPBOARD_ERR_SYSTEM = 8,
} astra_clipboard_error;

/* One format currently offered on the system clipboard.
   astra_clipboard_list_formats populates id and name without calling GetClipboardData so delayed-render
   owners are never materialized during enumeration (size_available is false, size_bytes is 0).
   Use astra_clipboard_get_format_size to query a specific format's memory allocation size. */
typedef struct astra_clipboard_format_info {
    uint32_t id;
    char name[768];
    size_t size_bytes;
    bool size_available;
} astra_clipboard_format_info;

/* Owned list of UTF-8 file paths read from CF_HDROP. Release with astra_clipboard_files_free. */
typedef struct astra_clipboard_files {
    char **paths;
    size_t count;
} astra_clipboard_files;

/* Return a stable ASCII name for a clipboard error code. */
const char *astra_clipboard_error_name(astra_clipboard_error err);

/* Return the error code from the most recent clipboard call on the current thread. */
astra_clipboard_error astra_clipboard_last_error(void);

/* Free a buffer returned by astra_clipboard_get_text, astra_clipboard_get_private, or astra_clipboard_list_formats. */
void astra_clipboard_free(ASTRA_MEMORY void *ptr);

/* Free every path and the array inside files, resetting files to empty. */
void astra_clipboard_files_free(astra_clipboard_files *files);

/* Write UTF-8 text (0 to 10 million+ characters, no embedded NUL) to the clipboard as CF_UNICODETEXT.
   owner may be NULL (uses a lazy hidden message-only owner window). Retries a busy clipboard for under 1 second. */
bool astra_clipboard_set_text(astra_window *owner, const char *utf8, size_t len);

/* Read CF_UNICODETEXT from the clipboard into a newly allocated NUL-terminated UTF-8 buffer.
   Empty clipboard text returns true with *out_len == 0; absent text returns false with ASTRA_CLIPBOARD_ERR_NO_DATA.
   Free *out_utf8 with astra_clipboard_free. */
bool astra_clipboard_get_text(astra_window *owner, char **out_utf8, size_t *out_len);

/* Enumerate every format currently offered on the clipboard, preserving each Windows format ID
   and its complete standard or registered name (or "Format #<id>" when unnamed) without triggering
   delayed rendering. Free *out_formats with astra_clipboard_free. */
bool astra_clipboard_list_formats(astra_window *owner, astra_clipboard_format_info **out_formats, size_t *out_count);

/* Query the Win32 GlobalSize allocation size of one offered clipboard format.
   Sets *out_available to false and *out_size to 0 for non-memory formats (such as CF_BITMAP or
   CF_OWNERDISPLAY) or when no handle is available. May trigger delayed rendering for the queried format. */
bool astra_clipboard_get_format_size(astra_window *owner, uint32_t format_id, size_t *out_size, bool *out_available);

/* Write a list of UTF-8 file paths to the clipboard as a Unicode CF_HDROP (DROPFILES) block. */
bool astra_clipboard_set_files(astra_window *owner, const char *const *utf8_paths, size_t count);

/* Read and strictly validate a CF_HDROP (DROPFILES, fWide=1 or fWide=0) block from the clipboard.
   Refuses truncated headers, out-of-range offsets, and missing terminators with ASTRA_CLIPBOARD_ERR_MALFORMED. */
bool astra_clipboard_get_files(astra_window *owner, astra_clipboard_files *out_files);

/* Publish a registered private format alongside a plain-text CF_UNICODETEXT fallback.
   Both blocks are validated, allocated, and filled before EmptyClipboard so preparation failure leaves
   the prior clipboard intact. If the private format publishes and the text fallback fails, returns false
   with ASTRA_CLIPBOARD_ERR_PARTIAL (Windows keeps ownership of the published private format). */
bool astra_clipboard_set_private_with_text(astra_window *owner, const char *format_name,
                                        const uint8_t *data, size_t data_len,
                                        const char *fallback_utf8, size_t fallback_len);

/* Read a registered private format's raw bytes from the clipboard into a newly allocated buffer.
   All published allocations are zero-initialized; *out_len reports the Win32 GlobalSize allocation
   size (which Windows may round up with trailing zero bytes). Free *out_data with astra_clipboard_free. */
bool astra_clipboard_get_private(astra_window *owner, const char *format_name,
                              uint8_t **out_data, size_t *out_len);

/* Attach Windows Tier 2 clipboard_get_utf8 and clipboard_set_utf8 callbacks to an initialized astra_host table.
   Derives the clipboard owner window from host->ctx (falling back to a lazy hidden message-only window when
   unbound or closed), preserves all other callbacks, and requires host->version >= 2 and host->size >= ASTRA_HOST_V2_SIZE. */
bool astra_win_host_add_clipboard(struct astra_host *host);

#ifdef __cplusplus
}
#endif
