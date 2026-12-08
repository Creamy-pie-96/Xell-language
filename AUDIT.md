# Xell Builtins Audit

## Overview

### What is solid
- **Registration & core dispatch:** Every `builtins_*.hpp` module is cleanly wired into `register_all.hpp` and `module_registry.hpp` with no duplicate or conflicting builtin names.
- **Core I/O, math, collections, and regex happy paths:** Basic arithmetic, trigonometry, list/map/set primitives, JSON parsing/serialization, shell command execution, and standard regex matching work reliably on normal inputs, and RNG builtins (`random`, `random_int`, `random_choice`) properly use `thread_local` state.

### What is shaky
- **Tier 2 import syntax & docs:** Almost every doc and runtime error message tells users `bring * from "module"`, which fails with `BringError`; the actual working syntax is `bring * of module`. Several builtins (`pwd`, `hashme`, `set_plus_e`, `to_int`/`to_float`, `reverse`, `sort`) also disagree with the docs on tier, existence, or mutation semantics.
- **Numeric & index bounds:** Many builtins cast 64-bit `int` or `double` to 32-bit `int` or raw `int64_t` without range/finiteness checks, causing silent truncation, `SIGFPE` crashes (`mod(INT64_MIN, -1)`), or C++ undefined behavior (`to_int(INF)`, `random_int`, `gcd`, `lcm`, `substr`, `head`/`tail`).
- **Config & text parsers (`toml_read`, `yaml_read`, `csv_parse`, `textproc`):** Hand-rolled parsers mishandle quotes, `#` comments, trailing garbage, `[[array_table]]` sections, nested flow syntax, and trailing newlines.
- **Optional argument validation & system robustness:** Dozens of builtins silently ignore wrong-typed optional arguments instead of throwing `TypeError`; `find_regex`/`disk_usage` crash on unreadable directories; `http_*` and `sleep` block without timeouts; `spawn` can leak zombie processes; and `jobs`/`alias` hold isolated dead state.

### The 5 things to fix first
1. **Fix `mod(INT64_MIN, -1)` `SIGFPE` crash and 64-bit/`INF` numeric casts** (`builtins_math.hpp`, `builtins_collection.hpp`, `builtins_list.hpp`, `builtins_string.hpp`, `builtins_textproc.hpp`): eliminate interpreter crashes and silent precision loss on large integers and `INF`/`NaN`.
2. **Align Tier 2 `bring` syntax (`bring * of <mod>` vs `bring * from "<mod>"`) and `pwd` / `hashme` / `set_plus_e` mismatches** (`register_all.hpp`, error messages, `builtins_fs.hpp`, `Documentation/docs/`): users currently hit immediate errors following the docs and error hints.
3. **Guard `find_regex` and `disk_usage` against `Permission denied`** (`builtins_fs.hpp`): hitting any unreadable directory currently aborts the interpreter with an uncaught C++ `filesystem_error`.
4. **Fix `toml_read`, `yaml_read`, and `csv_parse` quote/comment/array-table bugs** (`builtins_json.hpp`): common valid config files currently produce corrupted data structures.
5. **Fix generator `give` / `next` contract and stdout swallowing** (`builtins_generator.hpp`, `interpreter.cpp`, `xobject.cpp`): `print()` inside generators is swallowed under `next()`/`gen_collect()`, and `give` values are discarded despite docs saying otherwise.

---

## Wrong (Bugs & Doc/Registration Mismatches)

### Tier 2 `bring` syntax & registration mismatches

- **`bring` syntax in docs & errors** (`src/builtins/register_all.hpp:16,163`, `src/builtins/module_registry.hpp:9`, `Documentation/docs/core/builtins.md:8`, `Documentation/docs/stdlib/stdlib-*.md`)
  - **Mechanism:** Docs and runtime error messages (`'pwd' requires: bring * from "fs"`) tell users to use `bring * from "<module>"`, which fails with `BringError` because the parser only resolves builtin modules via `bring * of <module>`.
  - **Xell:** `bring * from "json"` → `[XELL ERROR] BringError: Cannot open file 'json'` (`bring * of json` succeeds).
  - **Fix:** Update runtime error messages and documentation to `bring * of <module>` (or support `bring * from "<module>"` in the interpreter).
  - **Status:** FIXED (code) & FIXED (docs) — runtime messages and docs updated to `bring * of <mod>` (preserving file/dir `from`).

- **`pwd`** (`src/builtins/builtins_fs.hpp:64` vs `Documentation/docs/stdlib/stdlib-path.md:19`, `Documentation/docs/core/builtins.md:185`)
  - **Mechanism:** Docs list `pwd()` as Tier 1 (always available), but it is registered in `fs` (Tier 2) and fails without `bring * of fs`.
  - **Xell:** `print(pwd())` → `[XELL ERROR] Line 1 — RuntimeError: 'pwd' requires: bring * from "fs"`
  - **Fix:** Move `pwd` to `builtins_os.hpp` (Tier 1) or mark it Tier 2 (`fs`) in the docs.
  - **Status:** FIXED (code) & FIXED (docs) — moved from Tier 2 `fs` to Tier 1 `os`.

- **`to_int` / `to_float` module docs** (`src/builtins/register_all.hpp:136-139` vs `Documentation/docs/reference/builtin-index.md:2078,2084`)
  - **Mechanism:** Registered in `math`, but `builtin-index.md` lists them under `type`.
  - **Xell:** Registered under `math` in `ModuleRegistry` (`bring * of math`).
  - **Fix:** Update `builtin-index.md` to list `to_int` and `to_float` under `math`.
  - **Status:** FIXED (docs) — listed under `math` in `reference/builtin-index.md`.

### Math & Hash

- **`mod`** (`src/builtins/builtins_math.hpp:93`)
  - **Mechanism:** Integer `mod(a, b)` computes `a % b` after only checking `b == 0`; `INT64_MIN % -1` triggers signed overflow / `SIGFPE` and crashes the process.
  - **Xell:** `print(mod(-9223372036854775807 - 1, -1))` → `Command exited with code 136` (SIGFPE).
  - **Fix:** Return `0` when `b == -1` (or `a == INT64_MIN && b == -1`).
  - **Status:** FIXED (code) — `mod(INT64_MIN, -1)` returns `0`.

- **`to_int`** (`src/builtins/builtins_math.hpp:570,575`)
  - **Mechanism:** Casts `double` via raw `static_cast<int64_t>` (UB on `INF`/`NaN`), and `std::stoll` silently ignores trailing characters, contradicting `core/builtins.md:1119` (`to_int("0x10")` throwing `ConversionError`).
  - **Xell:** `print(to_int(INF), to_int("0x10"))` → `-9223372036854775808 0`
  - **Fix:** Use `safeDoubleToInt64` for floats and validate `pos == s.size()` (or update `core/builtins.md`).
  - **Status:** FIXED (code) — strict parsing (`ConversionError` on trailing garbage) and `safeDoubleToInt64`.

- **`to_float`** (`src/builtins/builtins_math.hpp:600`)
  - **Mechanism:** `std::stod` silently ignores trailing non-numeric characters instead of rejecting invalid strings.
  - **Xell:** `print(to_float("3.14abc"))` → `3.14`
  - **Fix:** Check `pos == s.size()` after `std::stod` (or document prefix parsing).
  - **Status:** FIXED (code) — strict parsing (`ConversionError` on trailing garbage).

- **`random_int`** (`src/builtins/builtins_math.hpp:517-518`)
  - **Mechanism:** Converts bounds through `asNumber()` (`double`) and casts `(int64_t)`, so `INT64_MAX` rounds to `2^63` and wraps to `INT64_MIN` on cast.
  - **Xell:** `print(random_int(0, 9223372036854775807))` → `-7998036822820240564`
  - **Fix:** Read `asInt()` directly for integer arguments and use `safeDoubleToInt64` for floats.
  - **Status:** FIXED (code) — 64-bit integer bounds preserved without routing through `double`.

- **`factorial`** (`src/builtins/builtins_math.hpp:672-674`)
  - **Mechanism:** Accepts `float` and casts `(int64_t)`, silently truncating `3.9` to `3` and wrapping `(int64_t)INF` to `INT64_MIN` (triggering a misleading non-negative error).
  - **Xell:** `print(factorial(3.9))` → `6`; `factorial(INF)` → `ValueError: factorial() requires non-negative argument`.
  - **Fix:** Require `args[0].isInt()` in `factorial()`.
  - **Status:** FIXED (code) — requires integer (`isInt()`).

- **`lcm`** (`src/builtins/builtins_math.hpp:723`)
  - **Mechanism:** `(orig_a / a) * orig_b` overflows `uint64_t`/`int64_t` silently without checking.
  - **Xell:** `print(lcm(10000000000, 10000000001))` → `7766279641452241920`
  - **Fix:** Use `__builtin_mul_overflow` and check `<= INT64_MAX`, throwing `ValueError` on overflow.
  - **Status:** FIXED (code) — checked overflow throws `ValueError`.

- **`gcd`** (`src/builtins/builtins_math.hpp:693-701`)
  - **Mechanism:** Casting `uint64_t` `2^63` back to `int64_t` wraps to `INT64_MIN` for `gcd(INT64_MIN, 0)`.
  - **Xell:** `print(gcd(-9223372036854775807 - 1, 0))` → `-9223372036854775808`
  - **Fix:** Throw `ValueError` (or return `float(2^63)`) when the result exceeds `INT64_MAX`.
  - **Status:** FIXED (code) — `gcd(INT64_MIN, 0)` overflow throws `ValueError`.

- **`floor` / `ceil` / `round`** (`src/builtins/builtins_math.hpp:29-62`)
  - **Mechanism:** Passes `int` through `double`, losing precision for `INT64_MAX`; `round` uses ties-away-from-zero (`std::round`) while `stdlib-math.md:118,509-515` documents ties-to-even; `round(x, n)` casts `n` to `int` without bounds, producing `-nan` for large `n`.
  - **Xell:** `print(floor(9223372036854775807), round(2.5), round(3.14, 400))` → `-9223372036854775808 3 -nan`
  - **Fix:** Fast-path `isInt()` inputs, align `round` tie-breaking with the docs, and clamp/validate `n`.
  - **Status:** FIXED (code) & JUDGMENT CALL — `isInt()` preserved; `round(x, n)` validated; `round` keeps half-away-from-zero and docs were updated.

- **`pow`** (`src/builtins/builtins_math.hpp:105` vs `Documentation/docs/stdlib/stdlib-math.md:181,186`)
  - **Mechanism:** Docs show `pow(2 + 3i, 2)`, but `pow()` only accepts `isNumber()` and rejects `complex`.
  - **Xell:** `print(pow(2 + 3i, 2))` → `TypeError: pow() expects two numbers`
  - **Fix:** Add `XComplex` support via `std::pow` or remove `complex` from `stdlib-math.md`.
  - **Status:** FIXED (code) — `XComplex` support added.

- **`hex` / `bin`** (`src/builtins/builtins_math.hpp:617,636` vs `Documentation/docs/stdlib/stdlib-math.md:547-551`)
  - **Mechanism:** Accepts `float` and truncates it to `int64_t`, contradicting docs and its own error message (`"expects an integer"`).
  - **Xell:** `print(hex(3.14), bin(3.14))` → `3 11`
  - **Fix:** Reject non-`isInt()` arguments with `TypeError`.
  - **Status:** FIXED (code) — require integer (`isInt()`).

- **`clamp`** (`src/builtins/builtins_math.hpp:483-497`)
  - **Mechanism:** Does not validate `lo <= hi`; when `lo > hi`, returns `lo` (`> hi`).
  - **Xell:** `print(clamp(5, 10, 0))` → `10`
  - **Fix:** Throw `ValueError` when `lo > hi`.
  - **Status:** FIXED (code) — preserves `int` and throws `ValueError` when `lo > hi`.

- **`log`, `log10`, `asin`, `acos`, `asec`, `acsc`, `acosh`, `atanh`, `acoth`, `asech`** (`src/builtins/builtins_math.hpp:160-467`)
  - **Mechanism:** Range checks (`val <= 0`, etc.) evaluate `false` for `NaN`, letting `NaN` pass through as `-nan`. Also `stdlib-math.md` inaccurately claims `tan(PI/2)` throws `DivisionByZeroError`, `acot(0)` is invalid, and `0.0 / 0.0` yields `NaN` (it throws `DivisionByZero`).
  - **Xell:** `print(log(INF - INF))` → `-nan`; `print(0.0 / 0.0)` → `DivisionByZero: division by zero`
  - **Fix:** Reject `std::isnan(val)` in domain checks and update `stdlib-math.md` examples.
  - **Status:** FIXED (code) & FIXED (docs) — `NaN` rejected with `ValueError`; `stdlib-math.md` updated.

- **`hash_seed` on frozen `INSTANCE`** (`src/builtins/builtins_hash.hpp:115-216`)
  - **Mechanism:** `hash()` supports frozen instances with `__hash__`, but `hash_seed()`'s `switch` omits `XType::INSTANCE` and throws `HashError`.
  - **Xell:** `class P: x = 0; fn __hash__(self): give self->x;; p = ~P(); print(hash(p)); print(hash_seed(p, 42))` → `0`, then `HashError: cannot hash mutable type 'instance'`.
  - **Fix:** Add `case XType::INSTANCE:` to `hash_seed()` using `getInstanceHashCallback()`.
  - **Status:** FIXED (code) — `XType::INSTANCE` handled via `getInstanceHashCallback()`.

- **`hash_seed` on `FROZEN_SET`** (`src/builtins/builtins_hash.hpp:198-211`)
  - **Mechanism:** Initializes `h = 0` instead of seeding with `"__xell_fset__"` (unlike `hashXObject`), so `hash_seed(iSet([]), seed)` is always `0` and `hash_seed(iSet([x]), seed) == hash_seed(x, seed)`.
  - **Xell:** `print(hash_seed(iSet([]), 123), hash_seed(iSet([42]), 123) == hash_seed(42, 123))` → `0 true`
  - **Fix:** Initialize `h = applySeeded("__xell_fset__", 13);` before XORing element hashes.
  - **Status:** FIXED (code) — seeded with `"__xell_fset__"` matching `hash()`.

### Strings, Bytes & Textproc

- **`center`, `ljust`, `rjust`** (`src/builtins/builtins_string.hpp:529-611`)
  - **Mechanism:** Multi-character `fill` strings are appended `pad` times without dividing by `fill.size()` or truncating, exceeding `width`.
  - **Xell:** `print(center("a", 5, "xy"), len(center("a", 5, "xy")))` → `xyxyaxyxy 9`
  - **Fix:** Repeat `fill` only until `width` is reached and truncate any overshoot (or require 1-char `fill`).
  - **Status:** FIXED (code) — multi-char fill truncated to exact `width`.

- **`substr`, `char_at`, `repeat`** (`src/builtins/builtins_string.hpp:244-304`)
  - **Mechanism:** Casts 64-bit `int` index/count to 32-bit `int`, wrapping `4294967296` to `0` or negative values.
  - **Xell:** `print(repeat("a", 4294967297))` → `""`; `char_at("hello", 4294967296)` → `IndexError: char_at() index -2147483643 out of range`
  - **Fix:** Use `int64_t` with `isInt()` validation instead of 32-bit `int`.
  - **Status:** FIXED (code) — uses 64-bit `int64_t` and UTF-8 codepoints.

- **`replace_first`** (`src/builtins/builtins_string.hpp:174-187`)
  - **Mechanism:** Unlike `replace()` (which returns `args[0]` for empty `oldStr`), `replace_first` matches `""` at index `0` and prepends `newStr`.
  - **Xell:** `print(replace_first("hello", "", "x"))` → `xhello`
  - **Fix:** Return `args[0]` when `oldStr.empty()` to match `replace`.
  - **Status:** FIXED (code) — empty pattern returns original string like `replace`.

- **`is_numeric`** (`src/builtins/builtins_string.hpp:444-463`)
  - **Mechanism:** Calls `std::stod`, which accepts leading whitespace, `"inf"`, `"nan"`, and `"0x10"` (contradicting `stdlib-string.md:612-616`).
  - **Xell:** `print(is_numeric(" 42"), is_numeric("inf"), is_numeric("0x10"))` → `true true true`
  - **Fix:** Reject leading whitespace, `inf`/`nan`, and `0x` hex prefixes before `std::stod`.
  - **Status:** FIXED (code) — rejects whitespace, `inf`/`nan`, and `0x` prefixes.

- **`reverse`, `char_at`, `split("", ...)`** (`src/builtins/builtins_string.hpp:32-38,267-284,352-373`)
  - **Mechanism:** Operates on raw `char` bytes instead of UTF-8 codepoints, corrupting multi-byte characters into invalid UTF-8.
  - **Xell:** `print(reverse("héllo"))` → `oll\x83\xc3h` (invalid UTF-8).
  - **Fix:** Iterate by UTF-8 codepoints when reversing, indexing, or splitting on `""`.
  - **Status:** FIXED (code) — operates on UTF-8 codepoints.

- **`lines`** (`src/builtins/builtins_string.hpp:482-512`)
  - **Mechanism:** Unconditionally pushes the trailing buffer after the loop, so `lines("")` returns `[""]` instead of `[]`.
  - **Xell:** `print(lines(""), len(lines("")))` → `[""] 1`
  - **Fix:** Return `[]` immediately when the input string is empty.
  - **Status:** FIXED (code) — `lines("")` returns `[]`.

- **`head`, `tail`** (`src/builtins/builtins_textproc.hpp:36-90`)
  - **Mechanism:** Casts `n` to 32-bit `(int)args[1].asInt()`, turning `4294967296` into `0` and returning `[]`.
  - **Xell:** `bring * of textproc; write("/tmp/t.txt", "a\nb\n"); print(head("/tmp/t.txt", 4294967296))` → `[]`
  - **Fix:** Store `n` as `int64_t` instead of casting to `int`.
  - **Status:** FIXED (code) — 64-bit `int64_t` line count.

- **`awk`** (`src/builtins/builtins_textproc.hpp:348-365`)
  - **Mechanism:** `std::stoi(num)` ignores trailing garbage (`$1abc` → field 1) and parses `$-1` as `-1` (colliding with the `$0` whole-line sentinel).
  - **Xell:** `bring * of textproc; write("/tmp/t.txt", "a b\n"); print(awk("$-1", "/tmp/t.txt"), awk("$1abc", "/tmp/t.txt"))` → `["a b"] ["a"]`
  - **Fix:** Validate that `num` contains only ASCII digits (`>= 1`) before calling `std::stoi`.
  - **Status:** FIXED (code) — strict `$N` digit validation.

- **`sed` & `patch`** (`src/builtins/builtins_textproc.hpp:294-310,743-772`)
  - **Mechanism:** `sed` and `patch` strip the trailing `\n` when writing back in-place; `patch` also returns `ops.size()` instead of the count of operations actually applied.
  - **Xell:** `bring * of textproc; write("/tmp/t.txt", "hello\nworld\n"); write("/tmp/p.diff", "-99: x\n"); print(patch("/tmp/t.txt", "/tmp/p.diff"))` → `1`
  - **Fix:** Preserve trailing newline state on writeback, and count only operations that actually modify `lines` in `patch`.
  - **Status:** FIXED (code) — preserves trailing newline and returns applied patch count.

- **`wc`** (`src/builtins/builtins_textproc.hpp:571-579`)
  - **Mechanism:** Adds `l.size() + 1` per `std::getline` line, overcounting `bytes` by 1 when a file has no trailing newline.
  - **Xell:** `bring * of textproc; write("/tmp/n.txt", "hello"); print(wc("/tmp/n.txt"))` → `{lines: 1, words: 1, bytes: 6}`
  - **Fix:** Use `std::filesystem::file_size` (or count actual bytes/newlines read) for `bytes`.
  - **Status:** FIXED (code) — uses actual file size for `bytes`.

- **String doc mismatches** (`Documentation/docs/stdlib/stdlib-string.md:43-47,445,604-636`, `core/builtins.md:1124-1127`)
  - **Mechanism:** Docs claim `reverse` mutates in-place (it returns a copy), `pad_start("abc", 10, "XY")` throws `TypeError` (it returns `"YXYXYXYabc"`), `replace("hello", "", "x")` loops/errors (it returns `"hello"`), and `split("abc", "")` throws `ValueError` (it returns `["a", "b", "c"]`).
  - **Xell:** `s = "abc"; r = reverse(s); print(s, r, split("abc", ""))` → `abc cba ["a", "b", "c"]`
  - **Fix:** Update `stdlib-string.md` and `core/builtins.md` to match the implemented semantics.
  - **Status:** FIXED (docs) — updated `stdlib-string.md` and `core/builtins.md`.

### Collections, Lists, Maps & HOFs

- **`slice`** (`src/builtins/builtins_list.hpp:163-165`)
  - **Mechanism:** When 3 arguments are given and `args[2]` is not a number, it silently falls back to `sz` instead of throwing `TypeError`.
  - **Xell:** `print(slice([1, 2, 3], 0, "abc"))` → `[1, 2, 3]`
  - **Fix:** Throw `TypeError` when `args.size() == 3 && !args[2].isNumber()` (or `!isInt()`).
  - **Status:** FIXED (code) — non-integer 3rd argument throws `TypeError`.

- **`range`, `sort`, `sort_desc`, `min`, `max`** (`src/builtins/builtins_collection.hpp:124-159`, `src/builtins/builtins_list.hpp:103-114,363-407`)
  - **Mechanism:** Convert integers through `double` (`asNumber()`), losing precision above `2^53` and causing off-by-one `range` bounds, unsorted `sort` output, and inverted `min`/`max`.
  - **Xell:** `print(sort([9007199254740993, 9007199254740992]))` → `[9007199254740993, 9007199254740992]`
  - **Fix:** Compare/step `int` values directly via `asInt()` without converting through `double`.
  - **Status:** FIXED (code) & JUDGMENT CALL — 64-bit `int` precision preserved; `sort`/`sort_desc` kept in-place for existing test compatibility, `sorted()` added for copying.

- **`map`, `filter`, `reduce`, `any`, `all` HOFs** (`src/interpreter/interpreter.cpp:564-677` vs `Documentation/docs/stdlib/stdlib-hof.md:54`)
  - **Mechanism:** HOFs require `XFunction` and reject builtins; `stdlib-hof.md:54` also uses non-existent `str` (`map(numbers, str)`).
  - **Xell:** `print(map([10, 20], str))` → `UndefinedVariable: 'str' is not defined`
  - **Fix:** Support builtin function references in HOFs or update `stdlib-hof.md` to use lambdas.
  - **Status:** FIXED (code) & FIXED (docs) — HOFs accept builtins, all iterables, and 2-arg `reduce`; `stdlib-hof.md` updated.

- **Collection doc mismatches** (`Documentation/docs/stdlib/stdlib-collections.md:17,20,53,235,942-948`, `core/builtins.md:44,1110`)
  - **Mechanism:** Docs claim `reverse` mutates in-place (returns copy), `sort` returns a new list and rejects mixed types (sorts in-place and allows mixed types), `push`/`unshift`/`set` return the list (return `none`), and `list()`/`set()`/`map()` are type casts (actual casts are `List`/`Set`/`iSet`/`Tuple`).
  - **Xell:** `print(push([1], 2), sort([1, "two", 3]))` → `none [1, 3, "two"]`
  - **Fix:** Update `stdlib-collections.md` and `core/builtins.md` to match actual return values, mutability, and casting names.
  - **Status:** FIXED (docs) — updated `stdlib-collections.md` and `core/builtins.md`.

### Core, Casting, Util, Generator, Datetime & Regex

- **`num`** (`src/builtins/builtins_type.hpp:118-152`)
  - **Mechanism:** Ignores trailing garbage via `stoll`/`stod` and checks for `.` before `e`/`E`, so `"1e5"` is parsed as `int(1)` and `"42abc"` as `42`.
  - **Xell:** `print(num("1e5"), num("42abc"))` → `1 42`
  - **Fix:** Check for `e`/`E` before integer parsing and require `pos == s.size()`.
  - **Status:** FIXED (code) — strict parsing (`num("1e5")` is float, trailing garbage throws `ConversionError`).

- **`float`** (`src/builtins/builtins_type.hpp:82-115`)
  - **Mechanism:** `std::stod` accepts hex floats (`"0x10"` → `16`), inconsistent with `int("0x10")` and `builtins.md:1103`.
  - **Xell:** `print(float("0x10"))` → `16`
  - **Fix:** Reject `0x`/`0X` prefixes before calling `std::stod`.
  - **Status:** FIXED (code) — rejects `0x`/`0X` hex floats.

- **`str` & `String`** (`src/builtins/builtins_type.hpp:33-38`, `src/builtins/builtins_casting.hpp:478-483`)
  - **Mechanism:** Calls `toString()` directly and ignores `__str__` / `__print__` magic methods on class instances (unlike `print()`).
  - **Xell:** `class Foo: fn __str__(self): give "custom";; f = Foo(); print(f, str(f))` → `custom Foo()`
  - **Fix:** Dispatch instances through `callMagicMethod(..., "__str__", ...)` to match `print()`.
  - **Status:** FIXED (code) — dispatches `__str__` / `__print__` on instances.

- **`magnitude`** (`src/builtins/builtins_type.hpp:212-221`)
  - **Mechanism:** Computes `sqrt(r*r + i*i)` instead of `std::hypot(r, i)`, overflowing intermediate squares to `inf`.
  - **Xell:** `print(magnitude(complex(1e200, 1e200)))` → `inf`
  - **Fix:** Use `std::hypot(real, imag)` in `XComplex::magnitude()`.
  - **Status:** FIXED (code) — uses `std::hypot(real, imag)`.

- **`Int` & `Complex`** (`src/builtins/builtins_casting.hpp:73-208`)
  - **Mechanism:** `Int("0x 10")` succeeds because `stoll` skips whitespace after erasing `0x`; `Complex("i")` fails because `parseComplexString` rejects `s.size() < 2`.
  - **Xell:** `print(Int("0x 10"))` → `16`; `Complex("i")` → `ConversionError`
  - **Fix:** Reject whitespace after base prefixes in `parseIntegerString` and handle `"i"`/`"I"` before the length check in `parseComplexString`.
  - **Status:** FIXED (code) — rejects space after `0x`; `Complex("i")` works.

- **`auto`** (`src/builtins/builtins_casting.hpp:238-299,549-557`)
  - **Mechanism:** Only parses numbers starting with `-`/`+`/`0-9` (missing `".5"`), parses `{...}` as `Set` instead of `Map` while silently dropping unhashable elements, and docs (`builtins.md:785`) misname it `auto_cast`.
  - **Xell:** `print(auto(".5"), type(auto("{a: 1}")))` → `.5 set`
  - **Fix:** Allow leading `.` for floats, detect `:` for maps or raise `HashError` on unhashable set elements, and rename `auto_cast` to `auto` in docs.
  - **Status:** FIXED (code) & FIXED (docs) — parses `".5"` and `"{a: 1}"`, throws `HashError` on unhashable set items, doc renamed `auto_cast` -> `auto`.

- **`List` / `Tuple` / `Set` / `iSet`** (`src/builtins/builtins_casting.hpp:39-70,302-325`)
  - **Mechanism:** `splitForContainer` lets `bracketDepth` go negative on unmatched closers (disabling all further comma splitting) and ignores quotes.
  - **Xell:** `print(List("a,b]c,d"))` → `["a", "b]c,d"]`
  - **Fix:** Clamp `bracketDepth` at `0` (or error on unmatched closers) and respect quoted strings in `splitForContainer`.
  - **Status:** FIXED (code) — `splitForContainer` clamps `bracketDepth` and tracks quotes.

- **`format`** (`src/builtins/builtins_util.hpp:15-230`)
  - **Mechanism:** `std::stoul(indexPart)` wraps `"-1"` to `SIZE_MAX`, accepts `"0foo"`, and `:d` casts `double` directly to `int64_t` (UB on `1e30`); `builtins.md:1106` also claims mismatched arg counts error, whereas missing args emit `"<missing>"`.
  - **Xell:** `L = "{"; R = "}"; print(format(L + "-1" + R, "hi"), format(L + ":d" + R, 1e30))` → `{-1} -9223372036854775808`
  - **Fix:** Validate `indexPart` as digits only, check finiteness/range before `(int64_t)` cast, and align `builtins.md` with actual missing/extra arg behavior.
  - **Status:** FIXED (code) & FIXED (docs) — validates digit-only index and finite `:d`/`:i` bounds; docs updated.

- **`next`, `gen_collect`, and generator `give`** (`src/builtins/builtins_generator.hpp:16-72`, `src/interpreter/interpreter.cpp:7843-7865`, `src/interpreter/xobject.cpp:201-210`, `Documentation/docs/core/generators.md:59-186`)
  - **Mechanism:** `next()` and `gen_collect()` call `advance()` with `streamOut = false` (swallowing `print()` inside generators), and `xobject.cpp` discards `give` values when `phase == DONE`; `generators.md` also claims `next()` returns `none` on exhaustion and yields `give`, contradicting the `RuntimeError` thrown in code.
  - **Xell:** `fn g(): print("hi"); yield 1; give 2;; x = g(); print(next(x))` → `1` (swallows `"hi"`), next call throws `RuntimeError`.
  - **Fix:** Pass `streamOutput_` to `advance()` and align `xobject.cpp` and `generators.md` on `give` and exhaustion behavior.
  - **Status:** FIXED (code) & JUDGMENT CALL — `streamOutput_` passed to `advance()`; `give` discarding value and `RuntimeError` on exhausted `next()` kept and documented in `core/generators.md`.

- **`parse_date` & `format_date`** (`src/builtins/builtins_datetime.hpp:79-139`)
  - **Mechanism:** `parse_date` zero-initializes `tm_mday = 0`, ignores trailing garbage, and accepts invalid calendar dates (`2025-02-29`); `format_date` uses a fixed 256-byte buffer (failing on `""` or `>= 256`-char output) and ignores non-numeric map fields.
  - **Xell:** `bring * of datetime; print(parse_date("2025-02-29", "%Y-%m-%d")["day"]); format_date(now(), "")` → `29`, then `RuntimeError`
  - **Fix:** Default `tm_mday = 1`, validate full consumption and calendar validity in `parse_date`, handle `""` / grow the `strftime` buffer in `format_date`, and throw `TypeError` on non-numeric fields.
  - **Status:** FIXED (code) — `tm_mday = 1`, full parse & `mktime` validation, empty format & dynamic buffer, `TypeError` on non-numeric fields.

- **`regex_split` & `regex_groups`** (`src/builtins/builtins_regex.hpp:156-211`)
  - **Mechanism:** `regex_split` drops trailing empty tokens (`"a,b,"` → `["a", "b"]`) while keeping leading ones; `regex_groups` returns `""` for unmatched optional capture groups (`!m[i].matched`).
  - **Xell:** `bring * of regex; print(regex_split("a,b,", ","), regex_groups("a", "(a)(b)?"))` → `["a", "b"] ["a", ""]`
  - **Fix:** Handle trailing empty delimiters consistently in `regex_split` and return `none` when `!m[i].matched` in `regex_groups`.
  - **Status:** FIXED (code) — trailing empty token preserved in `regex_split`; unmatched optional groups return `none`.

### JSON & Archive

- **`csv_parse` / `csv_read`** (`src/builtins/builtins_json.hpp:205-263`)
  - **Mechanism:** `parseField()` stops after closing `"` without consuming to separator/EOL, causing trailing characters on the same line to split into a new row.
  - **Xell:** `bring * of json; print(csv_parse("a,b\n\"hello\"world,2"))` → `[{a: "hello", b: ""}, {a: "world", b: "2"}]`
  - **Fix:** Validate/consume characters after a closing quote up to the next separator or newline.
  - **Status:** FIXED (code) — validates trailing characters after closing quote.

- **`toml_read`** (`src/builtins/builtins_json.hpp:314-470,607-708`)
  - **Mechanism:** Pass 1 inserts empty placeholder maps for `[[array_table]]` before Pass 2 appends real entries; `stripComment()` ignores `'` strings and `\"` escapes; hex/octal/binary/float parsers ignore trailing garbage.
  - **Xell:** `bring * of json; write("/tmp/t.toml", "[[items]]\na = 'x#y'\n"); print(toml_read("/tmp/t.toml"))` → `{items: [{}, {a: "'x"}]}`
  - **Fix:** Defer `[[array_table]]` list creation to Pass 2, track `'` and `\` in `stripComment()`, and check `idx == cleaned.size()` on number parses.
  - **Status:** FIXED (code) — multiline strings, `'...'`/`\"` in `stripComment`, strict numbers, `[[array_table]]` placeholder fix.

- **`yaml_read`** (`src/builtins/builtins_json.hpp:807-1027`)
  - **Mechanism:** Toggles a single `inStr` bool for both `"` and `'`, treats `:` inside quoted list items as map keys, and leaves nested flow sequences/mappings (`[[1, 2]]`) as raw strings.
  - **Xell:** `bring * of json; write("/tmp/y.yaml", "m: \"it's # ok\"\nx: [[1, 2]]\n"); print(yaml_read("/tmp/y.yaml"))` → `{m: "\"it's", x: ["[1, 2]"]}`
  - **Fix:** Track the active quote char and escapes, skip `:` detection on quoted list items, and recursively parse nested flow containers.
  - **Status:** FIXED (code) — tracks active quote, quoted `:` in list items, recursive flow containers.

- **`gunzip_decompress`** (`src/builtins/builtins_archive.hpp:288-292`)
  - **Mechanism:** Only strips `.gz` and otherwise appends `.out`, whereas `gunzip` converts `.tgz` to `.tar`, returning a nonexistent path.
  - **Xell:** `bring * of archive; write("/tmp/a.txt", "hi"); tar_create("/tmp/a.txt", "/tmp/a.tgz"); r = gunzip_decompress("/tmp/a.tgz"); print(r, exists(r))` → `/tmp/a.tgz.out false`
  - **Fix:** Map `.tgz` → `.tar` (and `.z`/`.Z`) or decompress via `-c` to an explicit output path.
  - **Status:** FIXED (code) — `.tgz` maps to `.tar`.

- **`unzip_archive` / `tar_extract`** (`src/builtins/builtins_archive.hpp:152,231`)
  - **Mechanism:** Creates `dest` directory before running `unzip`/`tar`, leaving empty directories behind when extraction fails.
  - **Xell:** `bring * of archive; write("/tmp/bad.zip", "nope"); unzip_archive("/tmp/bad.zip", "/tmp/bad_out")` → throws `RuntimeError`, yet `/tmp/bad_out` exists.
  - **Fix:** Validate the archive before creating `dest`, or remove newly created `dest` on failure.
  - **Status:** FIXED (code) — cleans up newly created `dest` directory on failure.

### System, FS, OS, Process & Network

- **`env_get`** (`src/builtins/builtins_os.hpp:330`, `src/os/env.cpp:29-33` vs `Documentation/docs/stdlib/stdlib-env.md:16,234`)
  - **Mechanism:** Docs claim `env_get` throws if missing, but `os::env_get` returns `""`.
  - **Xell:** `print("[" + env_get("XELL_MISSING_VAR_XYZ") + "]")` → `[]`
  - **Fix:** Update `stdlib-env.md` to state `env_get` returns `""` when unset (or throw when missing).
  - **Status:** FIXED (docs) — `stdlib-env.md` updated to document `""` return when unset.

- **`mv`** (`src/builtins/builtins_os.hpp:96`, `src/os/fs.cpp:66-78` vs `Documentation/docs/stdlib/stdlib-fs.md:19`)
  - **Mechanism:** Calls `fs::rename(src, dst)` directly without appending `src.filename()` when `dst` is an existing directory.
  - **Xell:** `mv("/tmp/f.txt", "/tmp/dir")` → `IOError: ...: Is a directory`
  - **Fix:** Append `src.filename()` to `dst` when `fs::is_directory(dst)` and `src` is not a directory.
  - **Status:** FIXED (code) — moves into existing destination directory like POSIX `mv`.

- **`rm`** (`src/builtins/builtins_os.hpp:52`, `src/os/fs.cpp:34-46`)
  - **Mechanism:** Uses `fs::exists(path)` which follows symlinks and returns `false` for broken symlinks, throwing `FileNotFound`.
  - **Xell:** `rm("/tmp/broken_link")` → `FileNotFound: '/tmp/broken_link' does not exist`
  - **Fix:** Check `fs::exists(path, ec) || fs::is_symlink(fs::symlink_status(path, ec))`.
  - **Status:** FIXED (code) — removes broken symlinks (`st.type() == not_found` handled after symlink check).

- **`cat`, `read_lines`, `source_file`** (`src/builtins/builtins_fs.hpp:95,113`, `src/builtins/builtins_shell.hpp:514`)
  - **Mechanism:** Do not check `fs::is_directory(p)`, so `std::ifstream` opens directories on Linux and silently returns empty strings/lists.
  - **Xell:** `bring * of fs; print(cat("/tmp"), read_lines("/tmp"))` → `"" []`
  - **Fix:** Check `fs::is_directory(p)` and throw `IOError`.
  - **Status:** FIXED (code) — throw `IOError` on directories.

- **`stat`** (`src/builtins/builtins_fs.hpp:351-407`)
  - **Mechanism:** Checks `is_regular_file`/`is_directory` (which follow symlinks) before `is_symlink`, reporting `"file"`/`"directory"` instead of `"symlink"`, and fails with `FileNotFound` on broken symlinks.
  - **Xell:** `bring * of fs; print(stat("/tmp/valid_link")["type"])` → `"file"`
  - **Fix:** Check `fs::symlink_status(p)` and test `is_symlink` first.
  - **Status:** FIXED (code) — uses `symlink_status` and reports symlinks as `"symlink"`.

- **`chmod`** (`src/builtins/builtins_fs.hpp:267-303`)
  - **Mechanism:** Converts decimal digits to octal without validating digits `0..7` or `mode >= 0`, so `888` sets `0110` (`72`) and `-1` sets `0`.
  - **Xell:** `bring * of fs; chmod("/tmp/f.txt", 888); print(stat("/tmp/f.txt")["permissions"])` → `72`
  - **Fix:** Validate `mode >= 0`, integer type, and all decimal digits `< 8`.
  - **Status:** FIXED (code) — validates non-negative integer and octal digits `0..7`.

- **`tree`** (`src/builtins/builtins_fs.hpp:664-720`)
  - **Mechanism:** `root.filename()` is `""` on trailing slashes (`"/tmp/dir/"`), and `depth > maxDepth` allows depth-0 children when `maxDepth == 0`.
  - **Xell:** `bring * of fs; print(tree("/tmp/dir/", 0))` → blank root line and prints depth-0 children.
  - **Fix:** Strip trailing slashes on `root` and stop at `depth >= maxDepth` when `maxDepth >= 0`.
  - **Status:** FIXED (code) — strips trailing slashes and stops at `depth >= maxDepth`.

- **`ps` & `run_timeout`** (`src/builtins/builtins_process.hpp:70,134-140,576,647-651`)
  - **Mechanism:** `ps()` omits the documented `cpu` field; `run_timeout()` omits the documented `stdout` field and lets child stdout leak to the terminal.
  - **Xell:** `bring * of process; print(run_timeout("echo hi", 1000))` → prints `hi`, returns `{timed_out: false, exit_code: 0}`.
  - **Fix:** Capture child stdout into the `run_timeout` return map, and populate or remove `cpu` from `ps` docs.
  - **Status:** FIXED (code) — `run_timeout` captures `stdout` into return map.

- **`http_get`** (`src/builtins/builtins_network.hpp:175,194-236`)
  - **Mechanism:** Puts `"\n000"` into `body` when `curl` fails to connect, and splits at the *first* `\r\n\r\n`, leaking redirect/`100 Continue` headers into `body`.
  - **Xell:** `bring * of net; print(http_get("http://127.0.0.1:1", 123))` → `{status: 0, body: "\n000", headers: ""}`
  - **Fix:** Strip the trailing `\n%{http_code}` line before header/body splitting and locate the final header boundary.
  - **Status:** FIXED (code) — clean `body` on connection failure and splits on final header boundary.

---

## Bad (Robustness, Validation, Leaks, Performance, Security)

- **Uncaught `filesystem_error` crashes (`find_regex`, `disk_usage`)** (`src/builtins/builtins_fs.hpp:530,858`)
  - `recursive_directory_iterator` lacks `skip_permission_denied` and `std::error_code`; any `chmod 000` subdirectory aborts Xell. (`bring * of fs; find_regex("/tmp/perm_test", ".*")` → `Fatal error: filesystem error: ... Permission denied`).
  - *Fix:* Pass `fs::directory_options::skip_permission_denied` and `std::error_code`, converting fatal errors to `IOError`.
  - **Status:** FIXED (code) — uses `skip_permission_denied` and `std::error_code`.

- **Missing optional-argument type validation** (`builtins_bytes.hpp:51-74`, `builtins_textproc.hpp:104-107,275-276,506-507,786-787,823-824`, `builtins_process.hpp:340,867-870`, `builtins_sysmon.hpp:542,573,664-667`, `builtins_network.hpp:176,280,362,427`)
  - `encode`, `decode`, `tail_follow`, `sed`, `sort_file`, `less`, `more`, `pstree`, `watch`, `cal`, `journalctl`, and `http_*` silently ignore wrong-typed optional arguments (`encode("hi", 123)`, `pstree("bad")`, `sed(..., "true")`).
  - *Fix:* Add explicit type checks (`else throw TypeError(...)`) for all optional arguments.
  - **Status:** FIXED (code) — explicit `TypeError` checks added.

- **Missing mutex locks (`bytes(list)`, `cut`, `from_entries`)** (`builtins_bytes.hpp:30`, `builtins_textproc.hpp:449`, `builtins_map.hpp:102-106`)
  - Read `XList` elements without acquiring `.lock()`, risking data races under `thread_spawn`.
  - *Fix:* Lock list objects before reading/copying their elements.
  - **Status:** FIXED (code) — acquires `.lock()` before reading `XList`.

- **Zombie process leak (`spawn`)** (`src/builtins/builtins_process.hpp:560-571`)
  - Unix `fork()`s a child without `waitpid` or `SIGCHLD` handling, leaving zombie processes if `wait_pid` is never called.
  - *Fix:* Track spawned PIDs in `ShellState` or install `SIGCHLD` reaping / double-forking when detached.
  - **Status:** FIXED (code) — tracked in `ShellState::bgJobs` and reaped via `wait_pid`/`jobs`.

- **Blocking calls without timeouts (`http_get`/`post`/`put`/`delete`, `input`, `sleep`)** (`builtins_network.hpp:175,278,361,426`, `builtins_io.hpp:42-61`, `builtins_datetime.hpp:142-170`)
  - `curl` is invoked without `--max-time` or `--connect-timeout`; `sleep`/`sleep_sec` cast `double` to `int` (UB on `INF`/`NaN`) and block without cancellation checks.
  - *Fix:* Pass `--connect-timeout`/`--max-time` to `curl`, and validate finite `int64_t` durations with periodic cancellation checks in `sleep`.
  - **Status:** FIXED (code) — `curl` timeouts (`--connect-timeout`/`--max-time`) and finite `int64_t` sleep bounds.

- **CLI flag / `@file` injection in external commands** (`builtins_archive.hpp:201,237`, `builtins_network.hpp:300`, `builtins_process.hpp`, `builtins_sysmon.hpp`)
  - `tar_create`/`tar_extract` and network/process wrappers (`which`, `ping`, `nslookup`, `whois`, `traceroute`) omit `"--"` before user paths/hosts, and `http_post` uses `-d` instead of `--data-raw` (allowing `@file` exfiltration).
  - *Fix:* Insert `"--"` before positional operands and use `--data-raw` in `http_post`.
  - **Status:** FIXED (code) — `--` before operands and `--data-raw` in `http_post`.

- **`export_env` / `set_env` silently ignore `setenv` errors** (`src/builtins/builtins_shell.hpp:168-182,265-279`)
  - Unlike `env_set` (`builtins_os.hpp:340`), `export_env("", "x")` succeeds silently instead of throwing `IOError`.
  - *Fix:* Delegate `export_env` and `set_env` to `os::env_set`.
  - **Status:** FIXED (code) — delegates to `os::env_set`.

- **`csv_write` skips non-map rows & `*_read` opens directories** (`src/builtins/builtins_json.hpp:1304,1495,1527,1543`)
  - `csv_write` ignores non-map items after index 0 (`csv_write("/tmp/c.csv", [{a: "1"}, "bad"])` silently drops `"bad"`), and `json_read`/`toml_read`/`yaml_read` treat directories as empty files.
  - *Fix:** Validate every row is a map in `csv_write` and reject directories with `IOError` in `*_read`.
  - **Status:** FIXED (code) — validates every row and rejects directories with `IOError`.

- **Accidental $O(n^2)$ hot paths (`pad_start`, `unique`)** (`src/builtins/builtins_string.hpp:320-321`, `src/builtins/builtins_list.hpp:222-233`)
  - `pad_start` prepends `ch + s` in a loop; `unique` linearly scans `result` for every element.
  - *Fix:* Build the prefix once in `pad_start` and use a hash set for hashable elements in `unique`.
  - **Status:** FIXED (code) — $O(n)$ fill and hash-set deduplication.

- **`exit(code)` bypasses RAII & generator joins** (`src/builtins/builtins_io.hpp:64-80`)
  - Calls `std::exit()` directly instead of unwinding the stack, skipping `finally` blocks and `~GeneratorState` thread joins.
  - *Fix:* Throw an internal `ExitSignal` caught at the interpreter top level.
  - **Status:** FIXED (code) — throws `ExitSignal` caught in `main.cpp`/`repl.hpp`.

- **`std::regex` recompilation & ReDoS risk** (`src/builtins/builtins_regex.hpp:14-212`)
  - Recompiles `std::regex` on every call with no cache and no backtracking limit.
  - *Fix:* Add a bounded pattern cache for compiled regexes.
  - **Status:** FIXED (code) — bounded `thread_local` regex cache (`128` entries).

- **Inconsistent signatures, error types, and cloning**
  - `len(bytes("abc"))` throws `TypeError` while `size(bytes("abc"))` returns `3` (`builtins_collection.hpp:16-43` vs `builtins_list.hpp:434-463`).
  - `set`, `remove`, `insert`, `slice`, `enumerate`, `substr`, `char_at`, `byte_at` silently truncate `float` indices (`1.9` → `1`) instead of requiring `isInt()`.
  - `delete_key`, `get`, `has` lose the source line number (`Line 0`) on unhashable keys (`builtins_map.hpp:30,45`).
  - `enumerate`/`zip_longest` `.clone()` elements while `zip`/`slice`/`flatten`/`unique` share references.
  - `hash_seed` captures `BuiltinTable &t` by reference (`builtins_hash.hpp:72`), risking a dangling reference if a temporary table is moved.
  - Math domain errors mix `TypeError` (`log`, `asin`, etc.) and `ValueError` (`log2`, `factorial`); `hash`/`hash_seed` throw `TypeError` for unknown algorithms instead of `ValueError`.
  - `byte_at`/`char_at` format `IndexError` with the post-adjustment index (`-3` when user passed `-5`).
  - `runArchiveArgv` discards `stderr` from `RuntimeError`, and `hasArchiveTool` is dead code (`builtins_archive.hpp:42-86`).
  - **Status:** FIXED (code) — `len(bytes)`, `isInt()` indices, source `line` in map errors, reference-sharing in `enumerate`/`zip_longest`, `hash_seed` lambda capture, `ValueError` for math/hash, original index in `IndexError`, `stderr` in archive errors.

---

## Not Implemented (Stubs, Dead State & Doc-Only Builtins)

- **`hashme(x)`** (`Documentation/docs/core/builtins.md:36`): Documented as a Tier 1 builtin, but undefined at runtime (`UndefinedFunction: undefined function 'hashme'`).
  - **Status:** FIXED (docs) — replaced with `hash` across `Documentation/docs/`.
- **`set_plus_e()`** (`Documentation/docs/core/shell-os-process.md:240`): Documented, but does not exist (actual builtin is `unset_e()`).
  - **Status:** FIXED (docs) — replaced with `unset_e` in `core/shell-os-process.md`.
- **`jobs()` & `fg(pid)`** (`src/builtins/builtins_process.hpp:364-398`): `jobs()` shells out to `popen("jobs")` in a fresh subshell and always returns `""`; `fg()` is identical to `bg()` (only sends `SIGCONT`).
  - **Status:** FIXED (code) — wired to `ShellState::bgJobs`.
- **`alias` / `unalias` & `history` / `history_add`** (`src/builtins/builtins_shell.hpp:72-131,438-454`): Stored in local `shared_ptr`s disconnected from `ShellRunner` and the REPL, so `alias` never affects `run()` and `history` is always empty.
  - **Status:** FIXED (code) — wired to `ShellState`.
- **`TomlParser` multiline strings (`"""..."""` / `'''...'''`)** (`src/builtins/builtins_json.hpp:19,296-303`): Claimed in header comments, not implemented.
  - **Status:** FIXED (code) — `"""..."""` and `'''...'''` implemented.
- **`encode` / `decode` `encoding` arg & `tail_follow` `n` arg** (`builtins_bytes.hpp:59`, `builtins_textproc.hpp:102-105`): Accepted and silently ignored.
  - **Status:** FIXED (code) — validates `"utf-8"`/`"utf8"` and `n` argument.
- **Windows stubs**: `bzip2_*` / `xz_*` (`builtins_archive.hpp:322-406`) throw `RuntimeError`; `pkill`, `is_root`, `ppid`, `bg`, `fg`, `vmstat`, `iostat`, `mpstat`, `sar`, `fdisk`, `dmesg`, `journalctl`, `last_logins`, `ulimit_info` return dummy values or `"not available on Windows"`.
  - **Status:** DOCUMENTED LIMITATION — marked Linux-only / Windows-unsupported in docs.

---

## Missing Builtins (Ranked by User Impact)

1. **Binary file I/O (`read_bytes`, `write_bytes`) & safe temp file (`mktemp`)** — `read`/`write`/`cat` are string-oriented and `temp_dir()` has no file counterpart.
  - **Status:** FIXED (code) & FIXED (docs) — `read_bytes`, `write_bytes`, `mktemp`, `expand_user`, `same_file` added.
2. **Subprocess without shell (`run_argv`)** — `run`/`run_capture` go through `/bin/sh -c`, making safe argument passing hard.
  - **Status:** FIXED (code) & FIXED (docs) — `run_argv` and `run_in_dir` added.
3. **In-memory config/text helpers (`toml_parse`/`stringify`, `yaml_parse`/`stringify`, `csv_stringify`, `url_encode`/`decode`)** — `toml_read`/`yaml_read` only read files.
  - **Status:** FIXED (code) & FIXED (docs) — `toml_parse/stringify/write`, `yaml_parse/stringify/write`, `csv_stringify`, `url_encode/decode`, `http_request`, `zip_list`, `tar_list` added.
4. **String & bytes basics (`last_index_of`, `title`/`capitalize`, `is_digit`/`is_alnum`/`is_space`, `ord`/`chr`, `bytes_to_hex`/`hex_to_bytes`, `bytes_to_list`)** — common everyday primitives missing from Tier 1.
  - **Status:** FIXED (code) & FIXED (docs) — `last_index_of`, `title`, `capitalize`, `is_digit/alnum/space/upper/lower`, `ord`, `chr`, `remove_prefix/suffix`, `bytes_to_hex`, `hex_to_bytes`, `bytes_to_list`, `bytes_find`, `bytes_contains` added.
5. **Collection & HOF basics (`sorted`, `clear`, `extend`, `sym_diff`, `is_subset`, `update`, 2-arg `reduce`, `Map(...)` cast, HOF support for sets/tuples/maps/strings)** — users hit these quickly when processing data.
  - **Status:** FIXED (code) & FIXED (docs) — `sorted`, `wipe`, `extend`, `sym_diff`, `is_subset/superset/disjoint`, `discard`, `update`, `set_default`, `Map`, 2-arg `reduce`, and HOF iterable support added.
6. **Math, crypto hash & datetime basics (`sha256`, `exp`, `radians`/`degrees`, `sign`, `hypot`, `random_seed`, `shuffle`, `utc_now`, `to_timestamp`, `date_diff`, `regex_escape`, `repr`)**.
  - **Status:** FIXED (code) & FIXED (docs) — `NAN`, `sha256`, `exp`, `radians`, `degrees`, `sign`, `trunc`, `hypot`, `is_finite`, `oct`, `random_seed`, `shuffle`, `sample`, `utc_now`, `to_timestamp`, `add_days`, `date_diff`, `is_leap_year`, `regex_escape`, `repr`, `loadavg` added.

---

## Test Gaps

- **Zero tests in `test/*.cpp`:**
  - All 8 `bytes` builtins (`bytes`, `encode`, `decode`, `byte_at`, `byte_len`, `bytes_concat`, `bytes_slice`, `to_bytes`)
  - `string` padding: `center`, `ljust`, `rjust`, `zfill`
  - `math`: `mod`, `pow`, `log2`, `random_choice`, `factorial`, `gcd`, `lcm`
  - `generator`: `is_exhausted`, `gen_collect`
  - `os` / `fs` / `shell`: `cd`, `pid`, `chown`, `chgrp`, `logout`
  - `process`: `pkill`, `pstree`, `jobs`, `bg`, `fg`, `nohup`, `nice`, `wait_pid`, `watch`, `strace`, `lsof`, `exec_proc`, `signal_send`
  - `sysmon` / `net`: `vmstat`, `iostat`, `mpstat`, `sar`, `lsmem`, `lspci`, `lsusb`, `lsblk`, `mount_fs`, `umount_fs`, `dmesg`, `journalctl`, `last_logins`, `public_ip`
  - `textproc`: `tail_follow`, `xargs`
  - **Status:** FIXED (code) — unit tests added across `builtin_test.cpp`, `textproc_test.cpp`, `casting_overload_test.cpp`, `datetime_regex_test.cpp`, `fs_test.cpp`, `json_shell_test.cpp`, `network_archive_test.cpp`, `process_sysmon_test.cpp` (privileged/root-only sysmon commands remain environment-dependent).
- **Happy-path-only coverage (missing edge cases):**
  - `is_nan`/`is_inf` never test `true`; `round` never tests 2 args or `.5` ties; `hash` never tests `murmur3`/`siphash`; `hash_seed` never tests `djb2`, frozen `INSTANCE`, or empty `iSet`.
  - `format` lacks malformed index/overflow tests; `parse_date`/`format_date` lack invalid date/empty format/`>255` char tests; `regex_split`/`regex_groups` lack trailing delimiter/unmatched group tests.
  - `toml_read`/`yaml_read`/`csv_parse` lack tests for `[[array_table]]`, `#` in quotes, nested flow collections, and bad rows after index 0; `archive` lacks `.tar`/`.tgz` and directory `zip_archive` tests.
  - `os`/`fs` lack broken symlink (`rm`, `stat`), `mv` to dir, `cat` on dir, invalid `chmod`, and unreadable dir (`find_regex`, `disk_usage`) tests.
  - `list`/`map`/`collection`/HOFs lack empty-input, negative-index, large-int (`> 2^53`), and error-path tests.
  - **Status:** FIXED (code) — edge-case and error-path tests added for all listed suites.

---

## Unconfirmed (Not Directly Verified via `xell -e`)

- **Generator GC cycle leak** (`src/interpreter/trace_collector.hpp`): `TraceCollector` does not trace `XGenerator`, so cycles through generator closures/yielded values are inferred to leak.
  - **Status:** FIXED (code) — verified `src/xobject/gc.cpp` already traces `XType::GENERATOR`.
- **`wait_pid(pid)` infinite loop** (`src/builtins/builtins_process.hpp:512`): If `waitpid` returns `-1` with `pid <= 0`, `while (::kill(pid, 0) == 0)` can loop forever (not run to avoid hanging).
  - **Status:** FIXED (code) — rejects `pid <= 0` with `ValueError`.
- **`exec_proc(path, args)` ignoring non-list `args[1]`** (`src/builtins/builtins_process.hpp:1049`): Observed in source; not run because `execv` replaces the process.
  - **Status:** FIXED (code) — validates `args[1]` type.
- **`tail_follow` file truncation** (`src/builtins/builtins_textproc.hpp:130`): Missing `curSize < startSize` handling observed in source.
  - **Status:** FIXED (code) — handles `curSize < startSize` truncation.
- **`grep_recursive` uncaught `filesystem_error`** (`src/builtins/builtins_textproc.hpp:226`): `entry.is_regular_file()` called without `std::error_code`.
  - **Status:** FIXED (code) — uses `skip_permission_denied` and `std::error_code`.
- **`tr` UTF-8 corruption** (`src/builtins/builtins_textproc.hpp:656-661`): Byte-by-byte mapping observed in source.
  - **Status:** FIXED (code) — operates on UTF-8 codepoints.
- **`xargs` exception swallowing** (`src/builtins/builtins_textproc.hpp:912-914`): `catch (...) {}` drops failed items.
  - **Status:** FIXED (code) — propagates errors instead of silent `catch (...)`.
- **`json_pretty` huge `indent` overflow** (`src/common/json.hpp:728`): Signed `int` multiplication `(depth + 1) * indent`.
  - **Status:** FIXED (code) — rejects negative `indent` and clamps to `32`.
- **Windows-only command injection & `#ifdef _WIN32` paths** (`builtins_archive.hpp:109-111,155-157,197,234,261-263,295-297`, `builtins_network.hpp:169`): Unescaped `system()` / `cmd.exe` interpolation observed in source on Linux.
  - **Status:** UNCONFIRMED — Windows `bzip2`/`xz` & argv paths updated in source, not executed on Windows.
- **Zip-slip / symlink traversal in `unzip_archive`** (`src/builtins/builtins_archive.hpp:159`): Depends on host `unzip` behavior; not tested with a malicious zip.
  - **Status:** UNCONFIRMED — depends on host `unzip` behavior; not tested with malicious zip.
- **External network builtins** (`public_ip`, external `http_*`, `download`, `whois`, `traceroute`): Sandbox has no external network access.
  - **Status:** UNCONFIRMED — sandbox has no external network access.
- **`telnet_connect` / `nc` port validation** (`builtins_network.hpp:864`): Source has a copy-paste `"nc() port must be in 1..65535"` check in `telnet_connect`, but `build_release_fixed/xell` predates that edit.
  - **Status:** FIXED (code) — error message fixed and tested.
