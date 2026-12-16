<!-- page: group="Guide" order=3 sources=include/astra-os/text.h,include/astra-os/file.h,include/astra-os/clipboard.h,src/file.c,src/text.c,src/clipboard.c reviewed=2026-12-11 -->
# Text and files

How do you read, build and save text? Paths and text are UTF-8 everywhere, `astra_read` reads a whole file into memory, `astra_file_reader` streams a file in bounded chunks, and a file you write is there complete or not at all.

## What does it look like together?

This program reads a file, says how long it is, and keeps a copy.

```c program=copy_file tier=0
#include <astra-os/file.h>
#include <astra-os/text.h>

int astra_main(void) {
    int count;
    char **args = astra_args(&count);
    if (!args || count != 3) {
        astra_print("copy_file <from> <to>\n");
        return 2;
    }
    char *data;
    size_t length;
    if (astra_read(args[1], 64 << 20, &data, &length) != ASTRA_OK) return 1;

    astra_text said = {0};
    astra_add_number(&said, length, 1);
    astra_add(&said, " bytes\n");
    bool told = !said.failed && astra_print(said.data);
    astra_text_free(&said);

    astra_result kept = astra_write(args[2], data, length, true, "copy");
    astra_free(data);
    astra_args_free(args);
    return told && kept == ASTRA_OK ? 0 : 1;
}
```

## Why does astra_read ask for a limit?

So that a huge or endless file cannot take all the memory. It returns `ASTRA_TOO_LARGE` and reads nothing more.

## How is a write safe?

`astra_write` writes a temporary file beside the real one and renames it over. A program that is stopped in the middle leaves the old file whole. The last argument is part of the temporary name, so two writers at once need different ones.

> [!TIP]
> With `replace` false, only one of several writers makes the file; the others get `ASTRA_EXISTS`. That is a simple lock between programs.

## How do I stream a large or live file?

Use `astra_file_reader_open`, `astra_file_reader_read` and `astra_file_reader_close` when a file may be too large for memory or is still open for append by another writer. Consume only `*bytes_read` bytes per call, stop at end of file when `astra_file_reader_read` returns `ASTRA_OK` with `got == 0`, and treat any non-`ASTRA_OK` return as an error rather than end of file:

```c program=stream_file tier=0
#include <astra-os/file.h>
#include <astra-os/text.h>

int astra_main(void) {
    int count;
    char **args = astra_args(&count);
    if (!args || count != 2) {
        if (args) astra_args_free(args);
        return 2;
    }
    astra_file_reader *reader = NULL;
    astra_result opened = astra_file_reader_open(args[1], &reader);
    astra_args_free(args);
    if (opened != ASTRA_OK) return opened == ASTRA_SHARING_VIOLATION ? 3 : 1;
    char chunk[4096];
    size_t got = 0, lines = 0;
    astra_result status = ASTRA_OK;
    while ((status = astra_file_reader_read(reader, chunk, sizeof chunk, &got)) == ASTRA_OK && got > 0) {
        for (size_t i = 0; i < got; i++) {
            if (chunk[i] == '\n') lines++;
        }
    }
    astra_file_reader_close(reader);
    if (status != ASTRA_OK) return 1;
    astra_text out = {0};
    astra_add_number(&out, lines, 0), astra_add(&out, "\n");
    bool printed = !out.failed && astra_print(out.data);
    astra_text_free(&out);
    return printed ? 0 : 1;
}
```

## What if another program has the file open?

An indexer, an antivirus or a rename in progress can hold a file for a moment, or lock part of it. `astra_read` and `astra_write` wait that out, trying again every few milliseconds for up to 2 seconds from the first refusal, then give `ASTRA_FAILED`. A write with `replace` false that finds its name taken is not held: it gives `ASTRA_EXISTS` and does not wait. `astra_file_reader_open` and `astra_file_reader_read` never retry after a refusal: they return `ASTRA_SHARING_VIOLATION`, `ASTRA_ACCESS_DENIED`, `ASTRA_MISSING` or `ASTRA_FAILED` immediately (though `astra_file_reader_read` still performs a synchronous read on the underlying handle).

## What does each result mean?

| Result | Meaning |
| --- | --- |
| `ASTRA_OK` | Done |
| `ASTRA_EXISTS` | There is one already |
| `ASTRA_MISSING` | The file or its folder is not there |
| `ASTRA_TOO_LARGE` | More than the limit you gave |
| `ASTRA_FAILED` | Windows refused, or there was no memory |
| `ASTRA_SHARING_VIOLATION` | Another program holds the file without sharing |
| `ASTRA_ACCESS_DENIED` | Permission was refused |

## How do texts grow?

Start an `astra_text` as `{0}` and add to it. When memory runs out it stays as it was and `failed` is set, so you can add many times and look once at the end. [text.h](site:api-text.html) has the rest.

## How do I read and write the clipboard?

Clipboard support lives in [clipboard.h](site:api-clipboard.html) at Tier 2, separate from Tier 1 `astra_win_host_init` so Tier 1 window programs never pull Tier 2 imports. Use `astra_clipboard_set_text` and `astra_clipboard_get_text` for UTF-8 Unicode text, `astra_clipboard_list_formats` to enumerate every offered format ID and complete name without triggering delayed rendering, `astra_clipboard_get_format_size` to query one format's memory size, `astra_clipboard_set_files` and `astra_clipboard_get_files` for validated `CF_HDROP` file lists, `astra_clipboard_set_private_with_text` and `astra_clipboard_get_private` for a private format paired with a plain-text fallback, and `astra_win_host_add_clipboard` to attach the Tier 2 clipboard callbacks onto an initialized `astra_host` table. Busy clipboards wait a bounded time (under 1 second) before reporting `ASTRA_CLIPBOARD_ERR_BUSY`, and malformed blocks are refused with `ASTRA_CLIPBOARD_ERR_MALFORMED`.
