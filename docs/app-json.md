# The `app.json` Format

Every program built on Astra SDK carries an `app.json` file at the root of its repository. It states the program's identity, version, Windows API tier, file associations, and operating-system needs in one checked format.

`tools/app_json.py` validates a single file (`python3 tools/app_json.py <path/to/app.json>`) or every immediate program folder under a directory (`python3 tools/app_json.py --all <folder>`). `tools/app_build.py` validates `app.json` during a build and measures each declared executable's imports against its declared tier.

## Forms

An `app.json` file is a UTF-8 JSON object with no duplicate keys and no unknown keys. It takes one of two forms.

### Single-program form

Used when a repository ships one executable (default `<name>.exe`).

| Field | Required | Type | Rule |
| --- | --- | --- | --- |
| `name` | yes | string | Package identifier: `^[A-Z][A-Za-z0-9]{1,39}$` (matches `tools/new_app.py`). |
| `label` | yes | string | Display name: 1 to 80 trimmed printable characters, no control characters. |
| `version` | yes | string | Strict `major.minor.patch` semver without leading zeros (for example `0.0.0`, `1.2.3`). |
| `tier` | yes | integer | Known tier number in `abi/tiers.json` (JSON boolean is rejected). |
| `opens` | yes | array | File types owned by this executable (may be empty `[]`). |
| `needs` | yes | array | Operating-system needs (may be empty `[]`). |
| `entry` | no | string | Explicit Windows executable filename ending in `.exe` (defaults to `<name>.exe`). |
| `icon` | no | string | Safe relative path to a `.ico`, `.png`, or `.bmp` icon file. |
| `publisher` | no | string | Publisher name: 1 to 120 trimmed printable characters, no control characters. |

`programs` is forbidden in the single-program form.

### Multi-program form

Used when one package ships more than one executable (for example `Recto.exe` and `recto-cli.exe`).

| Field | Required | Type | Rule |
| --- | --- | --- | --- |
| `name` | yes | string | Package identifier: `^[A-Z][A-Za-z0-9]{1,39}$`. |
| `label` | yes | string | Package display name: 1 to 80 trimmed printable characters. |
| `version` | yes | string | Strict `major.minor.patch` semver without leading zeros. |
| `programs` | yes | array | Non-empty list of program objects (unique `name`, unique case-insensitive `entry`). |
| `opens` | no | array | Must be omitted or empty `[]` (file associations belong on each program entry). |
| `needs` | yes | array | Operating-system needs shared by the package (may be empty `[]`). |
| `icon` | no | string | Optional package icon path (`.ico`, `.png`, or `.bmp`). |
| `publisher` | no | string | Optional publisher name (1 to 120 trimmed printable characters). |

Top-level `tier` and `entry` are forbidden when `programs` is present so every executable's tier is unambiguous.

Each object in `programs` has:

| Field | Required | Type | Rule |
| --- | --- | --- | --- |
| `name` | yes | string | Program identifier: `^[A-Za-z][A-Za-z0-9-]{1,39}$`, no `--` and no trailing `-`. |
| `entry` | yes | string | Safe Windows executable filename ending in `.exe`. |
| `tier` | yes | integer | Known tier number in `abi/tiers.json` (JSON boolean is rejected). |
| `label` | no | string | Optional display name for this executable (1 to 80 trimmed printable characters). |
| `opens` | no | array | Optional list of file types owned by this executable (defaults to `[]`). |
| `icon` | no | string | Optional icon path for this executable (`.ico`, `.png`, or `.bmp`). |

## Field Rules

### `opens` (file associations)

Every file association has a single owning executable: the single program's `entry` in single-program form, or the declaring program's `entry` in multi-program form. Each item in `opens` is either:

- A lowercase extension string matching `^\.[a-z0-9](?:[a-z0-9._-]{0,30}[a-z0-9])?$` (no `..`, no trailing `.`, no path or registry-key separators `/`, `\`, `:`, `*`, `?`, `"`, `<`, `>`, `|`).
- An object with required `ext` (same grammar), optional `label` (1 to 80 trimmed printable characters), and optional `icon` (safe relative icon path). Unknown keys are rejected.

Duplicate extensions (compared case-insensitively across both string and object forms) are rejected within a program and across all entries in `programs`.

### `needs` (operating-system needs)

Each item in `needs` is an object matching `tools/new_app.py` and Astra-OS's `scripts/imports.py` consumer:

- `id` (required): lowercase ASCII letters, digits, and single dashes, 4 to 120 characters, containing at least one dash (`^[a-z0-9]+(?:-[a-z0-9]+)+$`), starting with `<package-name-lowercase>-` (matching `tools/new_app.py`'s `<program>-<thing>` convention so IDs never collide across packages in Astra-OS's global ledger), and unique within the file.
- `what` (required): 4 to 120 trimmed printable UTF-8 characters containing no Unicode control/format/surrogate characters, pipe (`|`), or backtick (`` ` ``).
- `fallback` (optional): 4 to 200 trimmed printable UTF-8 characters containing no Unicode control/format/surrogate characters, pipe (`|`), or backtick (`` ` ``).

Unknown keys in a `needs` item are rejected.

### Windows path rules (`entry` and `icon`)

All path fields obey Windows naming rules even when validated in WSL:

- `entry` is a single ASCII filename matching `^[A-Za-z0-9][A-Za-z0-9._-]{0,63}\.exe$` (no spaces, no `/` or `\`, no `:`, no `< > " | ? *`, no control or non-printable characters, no trailing dot or space), ending in lowercase `.exe`, and its stem is not a Windows reserved device name (`CON`, `PRN`, `AUX`, `NUL`, `COM1` to `COM9`, `LPT1` to `LPT9`, and their Windows superscript aliases, checked via `ntpath.isreserved()`). The same policy applies to the default `<name>.exe`. Lookup against built executables matches filenames case-insensitively (Windows semantics).
- `icon` is a forward-slash relative path (`/` separators only; no `\`, no leading `/`, no empty segment, no `.` or `..`, no `:`, no `< > " | ? *`, no control or non-printable characters), with no trailing dot or space and no reserved Windows device name (including superscript aliases) on any path component, ending in lowercase `.ico`, `.png`, or `.bmp`.

## Tier Measurement in `tools/app_build.py`

When `<program>/app.json` is present, `tools/app_build.py` validates it under the selected SDK pin and inspects every declared executable produced by the current CMake build:

- The declared `entry` must match (case-insensitively) a single executable artifact configured by CMake AND brought up to date by the default `all` build (stale executables from removed or `EXCLUDE_FROM_ALL` targets and symlinks resolving outside the output directory are refused).
- The executable must pass `tools/check_imports.py` structural checks (no ordinal imports, bound imports, delay-loaded DLLs, TLS directory, or `.imtest` test-only marker) and import only statically importable functions from `abi/tiers.json`.
- Its effective tier (measured via `tools/tiers.py` `effective_tier(imports, parts)` as the highest of its static PE import tier and the tiers declared by its linked parts in `parts.json`) must equal its declared `tier` exactly. Programs above or below their declared tier fail with the program name, executable name, declared tier, measured tier, and (when above) the offending imports and linked parts relative to the declared tier.

`tools/new_app.py` writes `TIER <n>` to `CMakeLists.txt` as the build ceiling and `"tier": 0` to `app.json` so a freshly generated starter passes `tools/app_build.py` immediately; raise `app.json`'s `tier` when the program begins importing higher-tier functions or linking higher-tier parts.

## Batch Reporting (`--all`)

`python3 tools/app_json.py --all <folder>` scans `<folder>/app.json` (if present) and immediate child folders `<folder>/*/app.json` in sorted order without recursing into nested trees. Subdirectories without `app.json` are skipped. Every fault is printed as `<file>: <field>: <message>` (using `$` as the field marker for file read, directory inspection, UTF-8, JSON syntax, or duplicate-key errors). The tool continues across all readable siblings and exits 0 only when zero faults are found.
