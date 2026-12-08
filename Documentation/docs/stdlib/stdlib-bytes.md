# Standard Library – Bytes Functions

> **Previous:** [String Functions](stdlib-string.md)  
> **Next:** [Text Processing Functions](stdlib-textproc.md)

---

`bytes` is Xell's raw binary value type (`XType::BYTES`, backed by `std::vector<uint8_t>`). Unlike `string`, it carries no text semantics. The bytes builtins are always available (**Tier 1** — no `bring` required).

---

## Quick Reference

| Function | Signature | Description |
|----------|-----------|-------------|
| `bytes` | `bytes(value?)` | Creates empty bytes, or converts `string`, `list` of ints (`0–255`), or `bytes` |
| `to_bytes` | `to_bytes(value?)` | Alias for `bytes` |
| `encode` | `encode(str[, encoding])` | Converts `string` to UTF-8 `bytes` (`encoding` must be `"utf-8"`/`"utf8"` if given) |
| `decode` | `decode(bytes[, encoding])` | Converts UTF-8 `bytes` to `string` (`encoding` must be `"utf-8"`/`"utf8"` if given) |
| `byte_at` | `byte_at(bytes, index)` | Returns the byte at `index` as an `int` (`0–255`); supports negative indices |
| `byte_len` | `byte_len(bytes)` | Returns the number of bytes (same as `len(bytes)` / `size(bytes)`) |
| `bytes_concat` | `bytes_concat(a, b)` | Concatenates two `bytes` values |
| `bytes_slice` | `bytes_slice(bytes, start[, end])` | Returns a slice of `bytes` from `start` to `end` (clamped, supports negative indices) |
| `bytes_to_hex` | `bytes_to_hex(bytes)` | Converts `bytes` to a lowercase hexadecimal string |
| `hex_to_bytes` | `hex_to_bytes(hex_str)` | Parses an even-length hexadecimal string into `bytes` |
| `bytes_to_list` | `bytes_to_list(bytes)` | Converts `bytes` into a `list` of `int` values (`0–255`) |
| `bytes_find` | `bytes_find(haystack, needle[, start])` | Returns first index of `needle` in `haystack`, or `-1` |
| `bytes_contains` | `bytes_contains(haystack, needle)` | Returns `true` if `needle` appears in `haystack` |

---

## Creation & Conversion

### `bytes(value?)` / `to_bytes(value?)`

Creates a `bytes` value.

```xell
bytes()                         # b"" (empty bytes)
bytes("hi")                     # UTF-8 byte copy: b"\x68\x69"
bytes([72, 101, 108, 108, 111]) # b"Hello"
bytes(existing_bytes)           # returns existing_bytes unchanged
to_bytes("hi")                  # alias for bytes("hi")
```

- **No arguments:** returns empty `bytes` (`b""`).
- **List argument:** every element must be an `int` in `[0, 255]`. Any non-`int` (including `float`) or out-of-range `int` throws `TypeError`.
- **Other types:** throws `TypeError`.

---

## Encoding & Decoding

### `encode(str[, encoding])` / `decode(bytes[, encoding])`

```xell
b = encode("hi")       # b"\x68\x69"
s = decode(b)          # "hi"
```

> **Note:** `encode` and `decode` support UTF-8 (`"utf-8"` / `"utf8"`). Passing any other encoding string throws `ValueError`.

- If `bytes` contains invalid UTF-8 sequences, `decode()` still returns a `string` with those raw bytes; downstream text operations (such as regex) may behave unexpectedly on invalid UTF-8.

---

## Length, Indexing, Slicing & Concatenation

### `byte_len(bytes)`

Returns the number of bytes as an `int`.

```xell
byte_len(encode("hello"))   # 5
```

### `byte_at(bytes, index)`

Returns the byte at `index` as an `int` in `0–255`.

```xell
b = encode("hello")
byte_at(b, 0)    # 104 ('h')
byte_at(b, -1)   # 111 ('o')
```

- Negative indices are adjusted by adding `byte_len(b)`.
- Out-of-range indices (after negative adjustment) throw `IndexError`.
- `index` must be an `int` (floats throw `TypeError`).

### `bytes_slice(bytes, start[, end])`

Returns a new `bytes` value containing bytes from `start` (inclusive) to `end` (exclusive).

```xell
b = encode("abcdef")
bytes_slice(b, 1, 4)     # b"bcd"
bytes_slice(b, -3)       # b"def" (omitting end slices to the end)
bytes_slice(b, 0, 100)   # b"abcdef" (clamped to length)
bytes_slice(b, 3, 1)     # b"" (start >= end returns empty bytes)
```

- Both `start` and `end` support negative indices and are clamped to `[0, byte_len(b)]` — slicing never throws `IndexError`.
- `start` and `end` must be `int` (floats throw `TypeError`).

### `bytes_concat(a, b)`

Concatenates two `bytes` values and returns a new `bytes` value. Both arguments must be `bytes`.

```xell
bytes_concat(encode("foo"), encode("bar"))   # b"foobar"
```

---

## What NOT to Do

- **Don't pass floats in a list to `bytes([...])`** — elements must be `int` in `0–255`; floats throw `TypeError`.
- **Don't rely on `encode`/`decode` for non-UTF-8 encodings** — any encoding other than `"utf-8"`/`"utf8"` throws `ValueError`.
- **Don't expect `IndexError` from `bytes_slice`** — out-of-range bounds are clamped; use `byte_at` if you need bounds checking.
