# Standard Library – Text Processing (`textproc`)

> **Previous:** [Bytes Functions](stdlib-bytes.md)  
> **Next:** [Regular Expressions](stdlib-regex.md)

---

The `textproc` module provides Unix-inspired text processing utilities (`head`, `tail`, `grep`, `sed`, `awk`, `cut`, `sort_file`, `uniq`, `wc`, `tee`, `tr`, `patch`, `less`, `more`, `xargs`). It is a **Tier 2** module — import it with `bring * of textproc` before calling its functions.

> **Note:** Every `textproc` function takes a **file path** rather than an in-memory string — except `tr`, which operates directly on its string argument.

---

## Quick Reference

| Function | Signature | Description |
|----------|-----------|-------------|
| `head` | `head(path, n=10)` | Returns first `n` lines of a file as a `list` |
| `tail` | `tail(path, n=10)` | Returns last `n` lines of a file as a `list` |
| `tail_follow` | `tail_follow(path, n=10, durationMs=5000)` | Polls for new lines appended during `durationMs` |
| `grep` | `grep(pattern, path)` | Returns lines containing literal substring `pattern` |
| `grep_regex` | `grep_regex(pattern, path)` | Returns lines matching regex `pattern` |
| `grep_recursive` | `grep_recursive(pattern, dir)` | Recursively searches files in `dir`; returns list of `{file, line_number, text}` maps |
| `sed` | `sed(pattern, replacement, path, inPlace=false)` | Regex search-and-replace on file; returns modified content |
| `awk` | `awk(program, path, delim?)` | Extracts space-separated field references (`$0`, `$1`, …, `$NF`) |
| `cut` | `cut(path, delim, fields)` | Extracts 1-based column indices from each line |
| `sort_file` | `sort_file(path, reverse=false)` | Returns byte-lexicographically sorted lines |
| `uniq` | `uniq(path)` | Removes **consecutive** duplicate lines |
| `wc` | `wc(path)` | Returns `{lines, words, bytes}` map |
| `tee` | `tee(content, path)` | Overwrites `path` with `content` and returns `content` |
| `tr` | `tr(from, to, str)` | Translates characters in `str` (supports `a-z` ranges) |
| `patch` | `patch(path, diffPath)` | Applies a custom line-based diff in-place; returns count of operations |
| `less` | `less(path, pageSize=20)` | Returns paginated `list` of `list` of lines |
| `more` | `more(path, pageSize=20)` | Identical to `less` |
| `xargs` | `xargs(template, items)` | Runs `sh -c` for each item substituted into `{}`; returns list of `{command, exit_code, stdout}` |

---

## Reading & Following Files

### `head(path, n=10)` / `tail(path, n=10)`

```xell
head("file.txt", 5)    # first 5 lines → list of strings
head("file.txt")       # first 10 lines (default)
tail("file.txt", 5)    # last 5 lines
```

- Throws `FileNotFoundError` if `path` cannot be opened.
- `n` must be an `int` (a `float` throws `TypeError`).

### `tail_follow(path, n=10, durationMs=5000)`

Polls `path` every 100 ms for `durationMs` milliseconds and returns **only new lines added during the monitoring window** (it does **not** include the initial tail). Returns `[]` if nothing is appended. Blocks the interpreter thread for `durationMs`.

---

## Searching

### `grep(pattern, path)` / `grep_regex(pattern, path)` / `grep_recursive(pattern, dir)`

```xell
grep("error", "log.txt")           # literal substring match
grep_regex("err(or)?", "log.txt")  # regex match
grep_recursive("TODO", "src/")     # [{file, line_number, text}, ...]
```

- `grep` uses literal substring matching (`std::string::find`), **not** regex.
- None of the `grep*` functions print to stdout; they return lists.
- `grep_recursive` skips permission-denied entries and skips binary files (detected by a NUL byte in the first 512 bytes). `line_number` is 1-based.

---

## Transforming & Extracting

### `sed(pattern, replacement, path, inPlace=false)`

```xell
modified = sed("old", "new", "file.txt")       # returns modified content; file unchanged
sed("old", "new", "file.txt", true)            # also writes back to file
```

- `pattern` is a regex; `replacement` supports `$1`/`$2` capture references.
- Replaces all occurrences. Without `inPlace = true`, the file on disk is **not** modified.

### `awk(program, path, delim?)`

```xell
awk("$1", "data.txt")          # first field of each line
awk("$1 $3", "data.txt")       # fields 1 and 3, space-joined
awk("$NF", "data.txt")         # last field
awk("$1 $2", "data.csv", ",")  # custom delimiter
```

- `program` must contain **only** space-separated field references (`$0`, `$1`, …, `$N`, `$NF`) and must not be empty. Any other awk syntax (`if`, `print`, arithmetic) throws `RuntimeError`.
- Output fields are always joined with a single space. Out-of-range field indices produce `""`.

### `cut(path, delim, fields)`

```xell
cut("data.csv", ",", [1, 3])   # 1st and 3rd columns, joined by ","
```

- `fields` is a `list` of 1-based `int` indices.
- `delim` is a literal string, not a regex. Output columns are joined by `delim`.

### `tr(from, to, str)`

```xell
tr("a-z", "A-Z", "hello")   # "HELLO"
tr("z-a", "0-9", "zyx")     # "012" (reverse ranges supported)
```

- Operates on an in-memory `string` (not a file path).
- Only the first `min(len(from), len(to))` characters are mapped; extra characters in `from` are left unchanged.

---

## Sorting, Counting & Writing

- **`sort_file(path, reverse=false)`**: Sorts lines using byte-lexicographic order (`"10"` sorts before `"2"`).
- **`uniq(path)`**: Removes **consecutive** duplicate lines only (like Unix `uniq`).
- **`wc(path)`**: Returns `{lines, words, bytes}`. Note that `bytes` adds `+1` per line for newlines, so a file without a trailing newline is overcounted by 1 byte; use `file_size` for exact byte counts.
- **`tee(content, path)`**: **Overwrites** (truncates) `path` with `content` and returns `content`. Does not append.

---

## Patching, Pagination & `xargs`

- **`patch(path, diffPath)`**: Applies a custom diff format (`+N: content`, `-N: ...`, `~N: -old +new`) **in-place** in reverse line order and returns the count of applied operations. Malformed lines are silently skipped.
- **`less(path, pageSize=20)` / `more(path, pageSize=20)`**: Both have identical behavior; return a `list` of pages (each page is a `list` of up to `pageSize` lines; `pageSize < 1` is clamped to `1`). They do not display anything to the terminal.
- **`xargs(template, items)`**: Runs `sh -c` (POSIX only) for each item, replacing `{}` with the single-quote-escaped item (or appending it if `{}` is absent). Returns a `list` of `{command, exit_code, stdout}` maps.

---

## What NOT to Do

- **Don't pass a string to `head`, `tail`, `grep`, `sed`, `awk`, `cut`, `sort_file`, `uniq`, or `wc`** — they all expect a **file path** (only `tr` takes an in-memory string).
- **Don't expect `grep` to interpret regex** — `grep` is literal substring search; use `grep_regex` for regexes.
- **Don't expect `tee` to append** — `tee` overwrites the target file.
- **Don't pass arbitrary awk scripts to `awk()`** — only `$0`, `$N`, and `$NF` field references are supported.
- **Don't expect `tail_follow` to return existing lines** — it only returns lines appended *after* it starts polling.
