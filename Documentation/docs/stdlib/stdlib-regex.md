# Regular Expressions (`regex`)

The `regex` module provides regular expression matching, searching, replacement, splitting, and capture group extraction. It is a **Tier 2** module — import it with `bring * of regex` before calling its functions.

## Quick Reference

| Function | Signature | Description |
|----------|-----------|-------------|
| `regex_match` | `regex_match(str, pattern)` | Returns `true` if `pattern` matches anywhere in `str` |
| `regex_match_full` | `regex_match_full(str, pattern)` | Returns `true` only if the entire `str` matches `pattern` |
| `regex_find` | `regex_find(str, pattern)` | Returns the first matching substring, or `""` if none |
| `regex_find_all` | `regex_find_all(str, pattern)` | Returns a list of all matching substrings |
| `regex_replace` | `regex_replace(str, pattern, replacement)` | Replaces the first occurrence of `pattern` |
| `regex_replace_all` | `regex_replace_all(str, pattern, replacement)` | Replaces all occurrences of `pattern` |
| `regex_split` | `regex_split(str, pattern)` | Splits `str` by `pattern` into a list of strings |
| `regex_groups` | `regex_groups(str, pattern)` | Returns a list of capture group strings (`none` for unmatched optional groups) |
| `regex_escape` | `regex_escape(str)` | Escapes regex metacharacters in `str` for literal matching |

## Examples

```xell
bring * of regex

print(regex_match("hello 123", "[0-9]+"))          # true
print(regex_match_full("123", "[0-9]+"))           # true
print(regex_find("a1 b22 c333", "[0-9]+"))         # "1"
print(regex_find_all("a1 b22 c333", "[0-9]+"))     # ["1", "22", "333"]
print(regex_replace("foo 1 bar 2", "[0-9]+", "X")) # "foo X bar 2"
print(regex_replace_all("foo 1 bar 2", "[0-9]+", "X")) # "foo X bar X"
print(regex_split("a, b; c", "[,;]\\s*"))          # ["a", "b", "c"]
print(regex_groups("2026-12-01", "(\\d+)-(\\d+)-(\\d+)")) # ["2026", "12", "01"]
```

---

## Edge Cases & Notes

- **Import syntax:** `bring * of regex` (Tier 2).
- **Grammar:** Wraps `std::regex` (ECMAScript grammar). Invalid patterns throw `RuntimeError` at runtime.
- **`regex_match` vs `regex_match_full`:** `regex_match(str, pattern)` uses `std::regex_search` (matches **anywhere** in `str`). Use `regex_match_full(str, pattern)` for a whole-string match.
- **`regex_find`:** Returns `""` on no match (not `none`), so it cannot distinguish "no match" from an empty match at position 0.
- **`regex_find_all`:** Yields non-overlapping matches.
- **Replacement syntax:** `regex_replace` and `regex_replace_all` use ECMAScript `$1`, `$2`, `$&` syntax in the replacement string (not `\1`).
- **`regex_groups`:** Returns only capture groups (`m[1..]`), not the full match (`m[0]`). Returns `[]` both when there is no match and when the pattern matches with no capture groups.

---

## What NOT to Do

- **Don't use `regex_match` expecting a full-string match** — it searches anywhere in the string; use `regex_match_full` instead.
- **Don't use `\1` in `regex_replace` / `regex_replace_all` replacements** — it produces literal `\1`; use `$1`, `$2`, `$&`.
- **Don't rely on `regex_groups(...) == []` alone to mean "no match"** — it also returns `[]` if the pattern has no capture groups.
