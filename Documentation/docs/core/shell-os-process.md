# Shell Integration & OS Process

> **Previous:** [Modules, Imports & Linking](../modules/modules-import.md)  
> **Next:** [Functions](functions.md)

---

Xell treats the operating system as a first-class target. You can drop into the shell, run commands, read and write files, inspect environment variables, and control subprocesses. Three distinct **user-facing** entry points exist — `$cmd` (a bare shell command), `shell { ... }` (a structured block with interpolation), and the builtin helper functions (`which`, `env_list`, `alias`, `read_file`, …). Underneath, `$cmd` uses `popen()` / `_popen()` directly, `shell { ... }` uses `ShellRunner::run` (a full `fork` + `execve` engine with timeouts, output limits, UTF‑8 lossy decoding, and process‑group kill) via `ShellAdapter`, and the C++ `os::run` / `os::run_capture` helpers provide a thin `/bin/sh -c` wrapper.

---

## Quick Reference

| Form                                                                                  | Where defined                    | What it does                                         | Result                                                  |
| ------------------------------------------------------------------------------------- | -------------------------------- | ---------------------------------------------------- | ------------------------------------------------------- |
| `$cmd …`                                                                              | Lexer                            | One-line shell command, rest of line is raw text     | Assigned → `list` of output lines; standalone → printed |
| `shell { … }`                                                                         | Parser + AST                     | Structured block, `@{expr}` interpolation            | Depends on `ShellBlock` evaluation (see below)          |
| `shell(args) { … }`                                                                   | Parser                           | Shell block with named options (e.g., `timeout=`)    | Same as `shell { … }`                                   |
| `shell -> capture(args) { … }`                                                        | Parser                           | Sets `ShellBlockMode::CAPTURE`                       | Same, capture mode                                      |
| `@{expr}`                                                                             | Lexer, only inside `shell { … }` | Xell expression → shell variable                     | Interpolated at command run time                        |
| `\@{`                                                                                 | Lexer                            | Literal `@{` (no interpolation)                      | Text                                                    |
| `os::run(cmd)`                                                                        | C++ only (process.cpp)           | `/bin/sh -c cmd` (Unix) / `cmd.exe /c cmd` (Windows) | `int` exit code (negative = signal)                     |
| `os::run_capture(cmd)`                                                                | C++ only (process.cpp)           | Same, capturing stdout+stderr                        | `ProcessResult{exitCode, stdoutOutput, stderrOutput}`   |
| `os::get_pid()`                                                                       | C++ only                         | Current process ID                                   | `int`                                                   |
| `read_file(path)`                                                                     | Filesystem builtin (fs.cpp)      | Read entire file as string                           | `string`                                                |
| `write_file(path, content)`                                                           | Filesystem builtin               | Write (overwrite) file                               | `none`                                                  |
| `append_file(path, content)`                                                          | Filesystem builtin               | Append to file                                       | `none`                                                  |
| `list_dir(path)`                                                                      | Filesystem builtin               | Names of immediate children                          | `list` of `string`                                      |
| `list_dir_full(path)`                                                                 | Filesystem builtin               | Full paths of children                               | `list` of `string`                                      |
| `path_exists(p)`, `is_file(p)`, `is_dir(p)`                                           | Filesystem builtin               | Existence/type checks                                | `bool`                                                  |
| `cwd()`, `change_dir(p)`, `absolute_path(p)`                                          | Filesystem builtin               | Directory operations                                 | `string` or `none`                                      |
| `file_name(p)`, `parent_path(p)`, `extension(p)`                                      | Filesystem builtin               | Path decomposition                                   | `string`                                                |
| `file_size(p)`, `make_dir(p)`, `remove_path(p)`, `copy_path(s, d)`, `move_path(s, d)` | Filesystem builtin               | File management                                      | `int` / `none`                                          |
| `env_get(name)`, `env_set(name, v)`, `env_unset(name)`, `env_has(name)`               | Env builtin (env.cpp)            | Environment variables                                | `string` / `none` / `bool`                              |
| `env_list()`, `printenv(name?)`                                                       | Shell builtin                    | Environment as `map`                                 | `map`                                                   |
| `export_env(name, v)`, `set_env(name, v)`                                             | Shell builtin                    | Set env, exported to children                        | `none`                                                  |
| `which(cmd)`, `whereis(cmd)`                                                          | Shell builtin                    | Locate executable                                    | `string` or `none`                                      |
| `type_cmd(cmd)`, `man(topic)`                                                         | Shell builtin                    | Describe / show man page                             | `string`                                                |
| `alias(name, cmd)`, `unalias(name)`                                                   | Shell builtin                    | Session-local aliases                                | `none` or `map` (no args)                               |
| `history()`, `history_add(cmd)`                                                       | Shell builtin                    | Command history buffer                               | `list` of `map`                                         |
| `error(msg…)`, `clear()`, `reset()`, `logout()`                                       | Shell builtin                    | Terminal / stderr helpers                            | `int` / `none`                                          |
| `yes_cmd(text?, count?)`, `true_val()`, `false_val()`                                 | Shell builtin                    | Output helpers                                       | `string` / `bool`                                       |
| `source_file(path)`                                                                   | Shell builtin                    | Read file as text (no execute)                       | `string`                                                |

---

## Overview — Where the Shell Enters

There are **three layers** to understand:

1. **Source surface.** Xell's lexer and parser recognize `$cmd` (a one-line shell command) and `shell { … }` (a structured block). Both are **first-class syntax**, not function calls — you cannot write `$cmd` inside a string and have it execute.

2. **C++ execution engines.** Two coexist:
   - `os::run` / `os::run_capture` — a minimal `/bin/sh -c` wrapper. **No timeout, no output limit, no UTF‑8 lossy decoding.** Returns exit codes directly (negative for signals).
   - `ShellRunner::run(argv, opts)` — a full pipeline using `fork` + `execve` **without** invoking a shell, with a rich `ProcessOptions` (timeout, output cap, cwd, env overrides, stdin mode). Handles kill‑on‑timeout via `SIGTERM`→grace→`SIGKILL` against the process group. Returns `ProcessExecutionResult` with `exitCode = 128 + signalNum` on signals, and flags `timedOut` / `outputLimitExceeded`.

3. **Builtin helper functions.** `builtins_shell.hpp` adds a set of shell‑convenience builtins (`which`, `env_list`, `alias`, `history`, …), most of which delegate to `ShellRunner::run` or to plain `std::getenv` / `std::filesystem` calls. The filesystem helpers in `fs.cpp` wrap `std::filesystem` directly, bypassing any shell.

In `src/interpreter/interpreter.cpp`, `$cmd` (`evalShellCmd`) executes via `popen()` / `_popen()`, while `shell { … }` (`evalShellBlock`) executes via `ShellRunner::run` and `ShellAdapter`.

---

## `$cmd` — Shell Command to End of Line

The **lexer** turns everything after `$` up to a newline into a single `SHELL_CMD` token with **raw text** as its value:

```xell
$ls -la /tmp
$git log --oneline -5
$echo "hello world"
```

- The command text is **captured verbatim** — quotes, spaces, redirections are all part of the string; the lexer does not tokenize the shell fragment.
- Trailing whitespace (space, `\r`, `\t`) is trimmed.
- **Execution depends on context**:

| Context                                | Result                                                                                |
| -------------------------------------- | ------------------------------------------------------------------------------------- |
| As a statement (`$ls` alone)           | Each line of output is printed (via `execExprStmt`'s special-case for `ShellCmdExpr`) |
| As an expression (e.g., `lines = $ls`) | Returns a **`list` of output lines** — each line is a `string`                        |

```xell
$date +%Y-%m-%d
# … output printed directly

stamp = $date +%Y-%m-%d
print(stamp)              # list of strings — one entry for the single output line
```

- `$cmd` **always invokes a shell** via `popen()` / `_popen()` — it does not split into argv. So shell features like `|`, `>`, `$VAR`, `*` expansions, and pipes all work as in the shell.
- `evalShellCmd` ignores the command's exit code (`(void)exitCode`) and does **not** consult `ShellState::exitOnError` or update `ShellState::lastExitCode`.
- A `SHELL_CMD` token cannot span multiple lines. Use `shell { … }` for that.

---

## `shell { … }` — Structured Block with Interpolation

`shell { … }` opens a **structured block** whose text is not simply captured — it can contain `@{expr}` interpolations that pull Xell values into the command:

```xell
name = "xell"
shell {
    echo "hello, @{name}"
    ls -la | grep xell
}
```

- The block body is read by the lexer as a **sequence of `ShellSegment`s** — each either raw text or an interpolated expression (`ShellSegment::isExpr`).
- The interpolated expressions are parsed by the **active grammar** (`subExprParser`) so any valid Xell expression works: `@{list->len()}`, `@{if ok : "yes" else : "no" ;}`, `@{a + b * c}`.
- Balances braces automatically — `{` / `}` inside strings or nested interpolations are handled, and unbalanced braces raise `LexerError: Unclosed shell block`.

### Three syntactic forms

The grammar (from `default_grammar.hpp`) allows:

```
ShellBlock <- KW_SHELL ('->' < Identifier > ('(' _ SlotArgs? _ ')')?)? _ < '{' ... '}' >
```

| Form                           | Meaning                                                                                                |
| ------------------------------ | ------------------------------------------------------------------------------------------------------ |
| `shell { … }`                  | Plain block, no options (`ShellBlockMode::PLAIN`)                                                      |
| `shell(args) { … }`            | Options passed as named args (`timeout`, `max_output`, `stdin`, `check`, `cwd`, `env`)                 |
| `shell -> capture(args) { … }` | Sets `ShellBlock::mode = ShellBlockMode::CAPTURE`                                                      |

`evalShellBlock` (in `src/interpreter/interpreter.cpp`) executes the block via `ShellRunner::run` using `ShellAdapter::findShellExecutable()` (`src/shell/shell_adapter.hpp`) with `-c` and `ShellAdapter::getFailFastPrefix(shellPath) + script`.

#### Supported `shell(...)` options

| Option       | Type            | Default                                  | Behaviour                                                                  |
| ------------ | --------------- | ---------------------------------------- | -------------------------------------------------------------------------- |
| `timeout`    | `int` / `float` | `0.0`                                    | Timeout in seconds (`>= 0`); raises `ShellTimeoutError` on expiry          |
| `max_output` | `int`           | `16 * 1024 * 1024` (when limit enabled)  | Output cap in bytes (`>= 0`); raises `ShellOutputLimitError` if exceeded   |
| `stdin`      | `string`        | `"inherit"` (PLAIN) / `"closed"` (CAPTURE) | `"closed"` or `"inherit"`                                                |
| `check`      | `bool`          | `true` (PLAIN) / `false` (CAPTURE)       | If `true`, non-zero exit / signal raises `ShellProcessError`               |
| `cwd`        | `string`        | `""` (current dir)                       | Working directory; verified with `access(F_OK)` before running             |
| `env`        | `map`           | `{}`                                     | Extra env vars; keys starting with `"XELL_"` are forbidden (`ValueError`)  |

#### Interpolation mechanics, return values, and errors

- **Env var passing:** Each `@{expr}` is evaluated and passed via environment variables `XELL_0`, `XELL_1`, … (and `XELL_0_0`, `XELL_0_1`, … for `list` values).
- **Restrictions:** `map` interpolation throws `TypeError`; nested containers inside a `list` throw `TypeError`; using `@{...}` with a non-POSIX shell (per `ShellAdapter::isPosixShell`) throws `RuntimeError`.
- **Return values:**
  - `ShellBlockMode::PLAIN` (`shell { … }`) streams output and returns `int` (`result.exitCode`).
  - `ShellBlockMode::CAPTURE` (`shell -> capture { … }`) captures stdout/stderr and returns a `map` with keys `stdout`, `stderr`, `code`, `exit_code`, `signal`, and `success`.
- **Exceptions:** Throws `ShellTimeoutError` on timeout, `ShellOutputLimitError` on output limit exceeded, and `ShellProcessError` (with `shellLine` parsed from stderr when available) when `check` is `true` and `!result.success`.

### Escape and quoting rules inside `shell { … }`

The lexer enforces specific rules (from `readShellBlock` in `lexer.cpp` and `readInterpolatedExpr`):

| Context                              | `@{…}` interpolated? | Notes                                                                        |
| ------------------------------------ | -------------------- | ---------------------------------------------------------------------------- |
| Unquoted text                        | ✅                   | The result is quoted for you (`formatVarRef` → `"$var"`)                     |
| Inside `"…"` (double quotes)         | ✅                   | Result inserted as `$var` (already inside quotes)                            |
| Inside `'…'` (single quotes)         | ❌                   | Treated literally — the shell sees `@{…}`                                    |
| Inside `$(…)` (command substitution) | ❌                   | **`LexerError: Interpolation inside command substitution is not supported`** |
| Inside backticks `` ` … ` ``         | ❌                   | Same error                                                                   |
| `\@{`                                | ❌                   | Escaped: emits literal `@{`                                                  |

```xell
shell {
    echo "hi, @{name}"           # interpolated
    echo 'hi, @{name}'           # literal @{name}
    echo hi, \@{name}            # literal @{name} (escaped)
    # echo $(echo @{name})       # LexerError — @{…} inside $() not supported
}
```

- **`$VAR` shell variables** continue to work inside the block: `echo $HOME`, `echo "$PATH"` — the shell expands these, not Xell.
- **Comments** (`#`) inside the block are **part of the shell text** — they are passed through to the shell, not stripped by Xell.

### Nested expressions with strings and comments

`@{…}` expressions can contain arbitrary Xell code, including nested strings, `#` comments, and `-->` multi-line comments:

```xell
shell {
    echo @{ if a > b : "greater" else : "less" ; }
    echo @{ list->len() + 1 }
}
```

The lexer's `readInterpolatedExpr` handles brace depth, string escaping, and both comment styles.

---

## The Execution Engine (`ShellRunner`)

When a command is run through `ShellRunner::run(argv, opts, line)`, the following happens:

### Options (`ProcessOptions`)

| Field               | Default            | Meaning                                                           |
| ------------------- | ------------------ | ----------------------------------------------------------------- |
| `stdinMode`         | `"closed"`         | `"closed"` = `/dev/null`; `"inherit"` = pass through              |
| `captureStdout`     | `true`             | Pipe stdout into `stdoutStr`                                      |
| `captureStderr`     | `true`             | Pipe stderr into `stderrStr`                                      |
| `timeoutSeconds`    | `0.0`              | No timeout by default                                             |
| `hasMaxOutputLimit` | `true`             | Cap total output                                                  |
| `maxOutputBytes`    | `16 * 1024 * 1024` | 16 MiB                                                            |
| `cwd`               | `""`               | Working directory; checked with `access(F_OK)` **before** forking |
| `env`               | `{}`               | Extra vars merged over the process env                            |

### Execution steps

1. **Path resolution.** If `argv[0]` has no `/`, the runner searches `PATH` (from `opts.env` if provided, else process env) and picks the first executable file.
2. **Environment merged.** Process env + `opts.env` (opts win).
3. **`fork()`**, child calls `setsid()` (new process group) and `execve(executablePath, argv, envp)`.
4. **Exec failure is caught.** If `execve` fails (e.g., file not executable), the child writes `errno` to an `errPipe`; the parent reads it and throws `ProcessError: Failed to execute '…': <strerror>`.
5. **Concurrent read.** stdout and stderr are read via `poll()` in the parent — avoids the classic deadlock when one pipe fills while the other is being read.
6. **Timeout.** When `timeoutSeconds` expires, the runner sends `SIGTERM` to the **process group** (`kill(-pid, SIGTERM)`), waits up to **2 seconds**, then `SIGKILL`s. Returns `timedOut = true`.
7. **Output limit.** When total captured bytes exceed `maxOutputBytes`, the runner takes the same kill path. Returns `outputLimitExceeded = true`.
8. **UTF-8 lossy decode.** Both stdout and stderr are run through `decodeUtf8Lossy`, which replaces any invalid byte sequence (overlong encodings, surrogates, truncated sequences) with `U+FFFD` (`EF BF BD`). No exception is thrown.
9. **Result.** `ProcessExecutionResult{stdoutStr, stderrStr, exitCode, signalNum, timedOut, outputLimitExceeded, success}`.

### Exit codes

| Case                         | `exitCode`                                              |
| ---------------------------- | ------------------------------------------------------- |
| Normal exit N                | `N`                                                     |
| Killed by signal S           | `128 + S`                                               |
| Timeout or output-limit kill | from `waitpid` status (usually signal number → `128+S`) |
| `execve` failed              | throws `ProcessError` — no result                       |

Note the **difference** from `os::run`: `os::run` returns `-S` (negative) for signals, while `ShellRunner` returns `128 + S`. The choice depends on which engine your `$cmd` / `shell { … }` reaches.

### What `ShellRunner` does **not** do

- **No shell.** Arguments go straight to `execve` — a pipe `|`, redirect `>`, `$VAR`, and glob `*` are **not** interpreted. If you need shell features, run `sh -c '…'` explicitly as the command.
- **No `$SHELL` substitution.** The executable is whatever is in `argv[0]`.
- **No Windows implementation in this file** — `shell_runner.hpp` uses POSIX headers unconditionally. Windows code paths use `os::run` / `os::run_capture`, which are implemented separately in `process.cpp`.

### `ShellState` — `set_e` mode and last exit code

`ShellState` (in `shell_state.hpp`) carries two fields shared across the interpreter:

| Field          | Meaning                                                                                                                               |
| -------------- | ------------------------------------------------------------------------------------------------------------------------------------- |
| `exitOnError`  | `set_e()` / `set_plus_e()` flag stored in `ShellState`                                                                                |
| `lastExitCode` | Last exit code field in `ShellState` (updated by `builtins_os.hpp` helpers, not by `evalShellCmd`)                                    |

---

## OS-Level APIs

### Filesystem (`os::` namespace, `fs.cpp`)

All functions take paths as `string` and throw `IOError` / `FileNotFoundError` on failure. They wrap `std::filesystem` — no shell, no subprocess.

| Function                                                    | Purpose                                        |
| ----------------------------------------------------------- | ---------------------------------------------- |
| `make_dir(path)`                                            | Create directory (recursive)                   |
| `remove_path(path)`                                         | Delete file or directory (recursive)           |
| `copy_path(src, dst)`                                       | Copy file or directory (recursive, overwrites) |
| `move_path(src, dst)`                                       | Rename / move                                  |
| `path_exists(path)`                                         | Existence check                                |
| `is_file(path)` / `is_dir(path)`                            | Type checks                                    |
| `list_dir(path)`                                            | Names only of immediate children               |
| `list_dir_full(path)`                                       | Full paths of immediate children               |
| `read_file(path)`                                           | Entire file as string (binary-safe)            |
| `write_file(path, content)`                                 | Overwrite; creates parent dirs                 |
| `append_file(path, content)`                                | Append (creates if missing)                    |
| `file_size(path)`                                           | Bytes                                          |
| `cwd()` / `change_dir(path)`                                | Current directory / change                     |
| `absolute_path(path)`                                       | Resolve to absolute                            |
| `file_name(path)` / `parent_path(path)` / `extension(path)` | Path decomposition                             |

Notes:

- `read_file` reads in **binary mode** — the string preserves any bytes.
- `write_file` creates missing parent directories automatically.
- `list_dir` returns just the file/directory names; `list_dir_full` returns full paths.

### Environment (`os::` namespace, `env.cpp`)

| Function               | Behaviour                                            |
| ---------------------- | ---------------------------------------------------- |
| `env_get(name)`        | Returns the value, or `""` if not set (no exception) |
| `env_set(name, value)` | Sets in-process; throws `IOError` on failure         |
| `env_unset(name)`      | Removes; throws on failure                           |
| `env_has(name)`        | `true` if the variable exists (even if empty)        |

- "Set" means the **current process's** environment, **not** the parent shell's. It is visible to child processes spawned later.
- The shell builtins `export_env` / `set_env` / `printenv` / `env_list` do the same operations but are exposed as Xell functions (with arity checks). Prefer those from Xell code; `os::` is the C++ API.

### Process (`os::` namespace, `process.cpp`)

| Function                   | Behaviour                                                                                                                                     |
| -------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------- |
| `os::run(command)`         | `/bin/sh -c command` (Unix) / `cmd.exe /c command` (Windows). Returns `int` exit code — **negative** on signal (`-S`), plain N on normal exit |
| `os::run_capture(command)` | Same, capturing output. Returns `ProcessResult{exitCode, stdoutOutput, stderrOutput}`                                                         |
| `os::get_pid()`            | Current process ID                                                                                                                            |

- **No timeout.** `os::run` blocks until the child exits. If the command hangs, your program hangs.
- **No output limit.** `run_capture` buffers everything into memory.
- **No UTF‑8 lossy decode.** The strings are raw bytes.
- **No `cwd` or `env` options** — you must set `change_dir` / `env_set` beforehand.

`os::run` is the simpler, lower-fidelity path; `ShellRunner::run` is the higher-fidelity path. Both exist; which one your `$cmd` reaches depends on the evaluation code.

---

## Shell Helper Builtins

`builtins_shell.hpp` registers a set of convenience functions in the `shell` builtin module (Tier 1 — always in scope after `bring`). Categories:

### Terminal / diagnostics

| Builtin        | Effect                                                        |
| -------------- | ------------------------------------------------------------- |
| `error(msg …)` | Print to **stderr** (does not appear in `output_`)            |
| `clear()`      | ANSI `\e[2J\e[H` (or `cls` on Windows)                        |
| `reset()`      | ANSI `\ec` (or `cls`)                                         |
| `logout()`     | `std::exit(0)` — **terminates the whole interpreter process** |

### Aliases

| Builtin            | Effect                                                              |
| ------------------ | ------------------------------------------------------------------- |
| `alias(name, cmd)` | Store `name → cmd` in a session-local table (not exported to shell) |
| `alias()`          | Return the alias table as a `map`                                   |
| `unalias(name)`    | Remove a stored alias; raises `RuntimeError` if not found           |

Aliases are **only** consulted by whatever code checks the alias table before running — they are not consumed by `os::run` or `ShellRunner` unless that code explicitly looks them up. Treat them as an in-session dictionary, not automatic command substitution.

### Environment

| Builtin                   | Effect                                                |
| ------------------------- | ----------------------------------------------------- |
| `export_env(name, value)` | `setenv(..., 1)` — visible to children                |
| `set_env(name, value)`    | Alias for `export_env`                                |
| `env_list()`              | Map of **all** environment variables                  |
| `printenv(name?)`         | One var's value (or `none`) / all as `map` if no args |

### Command lookup

| Builtin         | Effect                                                                              |
| --------------- | ----------------------------------------------------------------------------------- |
| `which(cmd)`    | Path of executable, or `none`                                                       |
| `whereis(cmd)`  | Same as `which` on most systems (relies on `whereis`)                               |
| `type_cmd(cmd)` | Runs `sh -c 'type -- "$1"'` — distinguishes alias, builtin, function, keyword, path |
| `man(topic)`    | Runs `man -- topic`, strips backspace overstrikes → `string`                        |

### History

| Builtin            | Effect                                                   |
| ------------------ | -------------------------------------------------------- |
| `history()`        | `list` of `{index, command}` maps (session-local buffer) |
| `history_add(cmd)` | Append a string to the history buffer                    |

History is not automatically populated by the interpreter — you must call `history_add` yourself. The buffer is shared by all calls (a `shared_ptr<vector<string>>` captured by the builtin lambdas).

### Misc

| Builtin                  | Effect                                                                                |
| ------------------------ | ------------------------------------------------------------------------------------- |
| `yes_cmd(text?, count?)` | Returns `text` repeated `count` times, joined by `\n` — **default 100**, not infinite |
| `true_val()`             | `true`                                                                                |
| `false_val()`            | `false`                                                                               |
| `source_file(path)`      | Read file contents as `string` (does **not** execute)                                 |

`yes_cmd` and `source_file` are the exceptions to the "shell-lite" theme — they are pure in-process helpers with no subprocess. The `yes_cmd` default of 100 lines is a deliberate bound to avoid accidental infinite strings.

---

## Bare-Name Fallback (`path_lookup`)

`path_lookup.hpp` provides a bridge from a **bare function call name** to an **external command**:

- `isExecutableOnPath(cmd)` — cached PATH lookup; on Windows tries `.exe`, `.cmd`, `.bat`, `.com`; on Unix walks `$PATH` checking `X_OK`. Cache invalidates when `$PATH` changes.
- `buildCommandString(cmd, args)` — constructs a shell command line from a `cmd` name plus Xell arguments. Strings are **shell-quoted** with single quotes on Unix (escaping embedded `'` as `'\''`), double quotes on Windows. Integers/floats/bools are stringified; `none` args are **skipped**; other objects use `toString()`.

The header's own comment describes this as a fallback for bare function calls after Xell-native resolution fails. However, `path_lookup.hpp` is **not currently included or wired into the interpreter** (`src/interpreter/interpreter.cpp`), so bare external command calls like `git("status")` are not automatically dispatched through it.

- **Keyword guard.** A fixed set of Xell keywords (`if`, `for`, `fn`, `class`, `let`, `bring`, `true`, `false`, `none`, `and`, `or`, `not`, common builtins like `print`, `len`, `range`, `map`, `filter`, `reduce`, …) is excluded — those names will never be treated as external commands even if a binary with that name exists on PATH.
- **Caching.** `isExecutableOnPath` caches per-`$PATH` results in a process-wide map — repeated calls are cheap. Changing `PATH` invalidates the cache.
- **Argument quoting is shell-aware.** If you pass a string with spaces, `|`, `;`, `$`, `(`, `)`, etc., the whole string is quoted so it reaches the command as a single argument — not silently split.

---

## Complete Example

```xell
# ── $cmd — one line, raw shell ──────────────────────────────────────────
$mkdir -p ./build/logs

date_lines = $date +%Y-%m-%d_%H-%M-%S
stamp = date_lines[0]

# ── shell { … } — structured with interpolation ─────────────────────────
logfile = "build/logs/run.txt"
shell {
    echo "run started at @{stamp}" > @{logfile}
    ls -la >> @{logfile}
}

# ── Shell option block (raises ShellTimeoutError after 5s) ──────────────
shell(timeout = 5) {
    sleep 10
}

# ── Filesystem via builtins (no shell) ──────────────────────────────────
if not is_dir("build/logs") :
    make_dir("build/logs")
;
entries = list_dir("build/logs")
for name in entries :
    print(name, file_size("build/logs/" + name))
;

# ── Environment ─────────────────────────────────────────────────────────
old_path = env_get("PATH")
export_env("XELL_MODE", "test")
print(printenv("XELL_MODE"))       # "test"

# ── Command lookup and diagnostics ──────────────────────────────────────
if which("git") :
    $git status --short
;

alias("ll", "ls -la")
print(alias())                     # {ll: "ls -la"}

# ── History (session-local, not auto-populated) ─────────────────────────
history_add("build run 1")
history_add("build run 2")
print(history())                   # [{index: 1, command: "build run 1"}, …]

# ── Reading a file as text (no shell) ───────────────────────────────────
if is_file(logfile) :
    contents = source_file(logfile)
    print("log has", len(contents), "bytes")
;
```

---

## What NOT to Do

### 1. Expecting a `$cmd` to print when assigned

```xell
out = $echo hello        # returns ["hello"], nothing printed
$echo hello              # prints "hello"
```

**Why it differs:** `execExprStmt` special-cases `ShellCmdExpr` statements — it prints each returned line directly. When `$cmd` appears on the right of `=`, it produces its value (a `list` of strings) without printing. If you want both, print it yourself:

```xell
out = $echo hello
for line in out : print(line) ; ;
```

### 2. Assuming `$cmd` produces a clean argv — it does not

```xell
$echo "a b" c            # shell sees: echo "a b" c
                         #  → prints "a b c"
```

**Why it matters:** `$cmd` is captured as **raw text** and passed to a shell. `"a b"` is one shell argument; without quotes it would be two. `ShellRunner::run` (which takes a `vector<string> argv` and uses `execve` directly) preserves argument boundaries — but `$cmd` reaches the shell as text, so it inherits shell quoting rules. If you need argument‑boundary safety, use `shell -> capture` with explicit argv, or construct the command string carefully.

```xell
# Safer: quote when passing a string
input = "my file.txt"
shell {
    cat "@{input}"        # the @{…} value is inserted inside quotes; formatVarRef quotes the value if needed
}
```

### 3. Using `@{…}` inside single quotes or `$(…)` in a shell block

```xell
shell {
    echo '@{name}'          # LITERAL @{name} — single quotes prevent interpolation
    # echo $(echo @{name})  # LexerError: Interpolation inside command substitution is not supported
}
```

**Why it fails:** the lexer scans the block respecting quote context. `@{…}` is only interpolated in unquoted or double‑quoted regions. `$(...)` and backticks set a "command substitution" flag — the lexer raises `LexerError: Interpolation inside command substitution is not supported` rather than emitting an expression that could break out of the shell's substitution. Escape `\@{` if you need a literal `@{`.

```xell
shell {
    echo "hi @{name}"      # double quotes — interpolated
    echo hi @{name}        # unquoted — interpolated
    echo \@{name}          # escaped — literal
}
```

### 4. Mixing `os::run` and `ShellRunner` exit-code conventions

```xell
# ShellRunner (used by some $cmd / shell-block paths):
#   killed by SIGKILL → exitCode = 128 + 9 = 137
# os::run:
#   killed by SIGKILL → returns -9
```

**Why it matters:** `os::run` in `process.cpp` returns `WEXITSTATUS(status)` on normal exit and `-WTERMSIG(status)` (negative) on signal. `ShellRunner::run` returns `128 + signalNum` (positive) on signal, plus a `signalNum` field. If you branch on the exit code, be aware that "137" and "-9" mean the same thing from different layers. Always check `ProcessExecutionResult::success` or `signalNum` when using `ShellRunner`, or convert negative codes explicitly with `os::run`.

### 5. Expecting `os::run` / `os::run_capture` to have a timeout

```xell
# C++ API level:
auto res = os::run_capture("sleep 999");    // hangs forever — no timeout
```

**Why it hangs:** `os::run` and `os::run_capture` are the minimal `/bin/sh -c` wrappers — they have **no timeout, no output limit, no signal handling**. The rich behaviour (timeout, output cap, process‑group kill) exists in `ShellRunner::run` via `ProcessOptions`. If you need those guarantees, use `ShellRunner::run` with `timeoutSeconds > 0`. If you cannot reach `ShellRunner` from your context, wrap the command yourself: `timeout 5 sleep 999`.

### 6. Trusting `which(cmd)` output as an `XObject` handle

```xell
p = which("git")
print(p->name)               # AttributeError — p is a string, not an object
```

**Why it fails:** `which` returns an `XObject::makeString(path)` or `makeNone()`. You cannot access members on it (there are none). Use the string directly:

```xell
p = which("git")
if p : print("found at", p) ; ;   # p is a string
```

### 7. Using `logout()` casually

```xell
fn shutdown_handler() :
    logout()                 # exits the whole interpreter with code 0
;
```

**Why it is dangerous:** `logout()` calls `std::exit(0)` — it terminates the **entire interpreter process** immediately. Any open files, `finally` blocks, `let … be …` RAII teardowns, and pending GC are bypassed. Only use it in an `if` that reaches a clean program exit point. For structured shutdown, prefer raising an error and catching it at top level:

```xell
fn shutdown_handler() :
    throw "shutdown requested"
;
```

### 8. `yes_cmd` is not `yes`

```xell
out = yes_cmd()              # 100 lines of "y", not an infinite stream
print(len(out->split("\n"))) # 100
```

**Why it differs:** `yes_cmd` returns a bounded `string` (default 100 repetitions), because building an infinite string in a memory-managed runtime would OOM immediately. If you need an unbounded stream, loop:

```xell
for i in 1..1000000 :
    print("y")
;
```

### 9. Setting an env var with `env_set` and expecting the parent shell to see it

```xell
env_set("XELL_MODE", "prod")
$sh -c 'echo $XELL_MODE'     # prints "prod" — children DO see it
# But the shell you launched Xell from does NOT see it.
```

**Why it is limited:** `setenv` / `_putenv_s` modify the **current process's** environment. Child processes (including ones you `fork`/`exec`) inherit the change; the **parent** of your Xell process is unaffected. This is normal Unix semantics — but the shell builtin `export_env` follows the same rule. To persist an env var for future shells, write it to a config file (e.g., `~/.bashrc`) as text.

### 10. Running a shell block whose output goes to `output_` but expected elsewhere

```xell
result = shell {
    echo "hello"
}
```

**Why the semantics are subtle:** `shell { … }` is an `Expr` in the AST. In `ShellBlockMode::PLAIN`, output streams to stdout/stderr and `evalShellBlock` returns an `int` (the exit code). In `ShellBlockMode::CAPTURE` (`shell -> capture { … }`), output is captured and `evalShellBlock` returns a `map` with `stdout`, `stderr`, `code`, `exit_code`, `signal`, and `success`. `$cmd` returns a `list` of output lines when assigned and prints them when used as a statement.

```xell
# Safer: use $cmd for value capture, shell { } for streaming
lines = $echo hello
shell { echo hello }
```

---

## See Also

- [Core Language Syntax](syntax-basics.md) — the `$cmd` and `shell { … }` surface syntax.
- [Lexical Structure](syntax-basics.md) — how the lexer tokenizes `$cmd` and how it reads `shell { … }` blocks.
- [Error Handling & Error Types](error-handling.md) — `ShellProcessError`, `ShellTimeoutError`, `ShellOutputLimitError`, `ProcessError`, `IOError`, `FileNotFoundError`.
- [Modules, Imports & Linking](../modules/modules-import.md) — `bring` shares the resolver's canonicalization with `which` / filesystem lookups.
- Threading & Concurrency — `thread_spawn` / `thread_join` and how `ShellRunner` interacts with the GC across worker threads.
- [Memory Management, GC & Ordered Containers](../advanced/garbage-collection.md) — the `String` return values from shell commands participate in the same GC rules as any other value.

---

**Previous:** [Modules, Imports & Linking](../modules/modules-import.md)  
**Next:** [Functions](functions.md)
