# Data Types

> **Previous:** [Syntax Basics](syntax-basics.md)  
> **Next:** [Variables & Binding](variables-binding.md)

---

Xell is dynamically typed – variables can hold any type, and type checking is performed at runtime.  
This section covers all built‑in data types and their properties.

---

## Primitive Types

### Integer (`int`)

Integers are 64‑bit signed integers (`int64_t`). Integer literals that overflow `int64_t` raise a `LexerError`.

**Syntax:**

```xell
a = 42
b = -100
c = 0x1F      # hexadecimal (31)
d = 0o77      # octal (63)
e = 0b1010    # binary (10)
f = 1_000_000 # digit separator
```

**Operations:** `+`, `-`, `*`, `/` (returns float if not evenly divisible), `%` (modulo), `**` (exponentiation), bitwise (`|`, `&`, `^`, `<<`, `>>`, `~`).

**Truthiness:** `0` is `false`, everything else `true`.

---

### Float (`float`)

Double‑precision (IEEE 754).

**Syntax:**

```xell
pi = 3.14159
e = 2.71828
sci = 1.2E10   # 1.2 × 10¹⁰
neg = -0.001
```

**Operations:** same arithmetic as integers, but all results are `float`.

**Truthiness:** `0.0` is `false`, everything else `true`.

---

### Complex (`complex`)

Complex numbers with real and imaginary parts.

**Syntax:**

```xell
z = 2 + 3i        # 2 + 3i
w = 3.14i         # pure imaginary (0 + 3.14i)
c = 0xAi          # imaginary from hex literal
```

**Operations:** `+`, `-`, `*`, `/`, `**`, `-` (unary). Comparison operators (`>`, `<`, etc.) are **not** supported for complex numbers.

**Truthiness:** `0 + 0i` is `false`, everything else `true`.

---

### Boolean (`bool`)

Exactly two values: `true` and `false`.

**Syntax:**

```xell
ok = true
fail = false
```

**Operations:** logical (`and`, `or`, `not`), equality (`==`, `!=`).

**Truthiness:** the value itself.

---

### String (`string`)

Immutable sequence of Unicode characters (UTF‑8 encoded).

**Syntax:**

- **Double‑quoted:** `"Hello"`
- **Single‑quoted:** `'World'`
- **Triple‑quoted:** `"""line1\nline2"""` (dedented automatically)
- **Raw:** `r"path\to\file"` (backslashes are literal)
- **F‑string:** `f"Hello, {name}!"` (interpolates expressions)

**Escape sequences:** `\n`, `\t`, `\r`, `\\`, `\"`, `\'`, `\xHH`, `\uXXXX`, `\UXXXXXXXX`.

**Operations:** concatenation (`+`), repetition (`*` with integer), indexing (`str[0]`), slicing (`str[1:3]`), membership (`"sub" in str`), comparison (`>`, `<`, `==`, `!=`).

**Truthiness:** empty string `""` is `false`, non‑empty is `true`.

---

### Bytes (`bytes`)

Immutable sequence of raw bytes (0–255).

**Syntax:**

```xell
data = b"\x48\x65\x6c\x6c\x6f"   # bytes "Hello"
empty = b""
```

**Operations:** `len()`, equality comparison (`==`, `!=`), and `bytes_to_str()` / `str_to_bytes()` conversions.

**Truthiness:** empty `b""` is `false`, non‑empty is `true`.

---

### None (`none`)

Represents the absence of a value.

**Syntax:**

```xell
x = none
```

**Operations:** equality (`==`, `!=`) with `none`.

**Truthiness:** always `false`.

---

## Compound Types

### List (`list`)

Mutable, ordered collection of arbitrary values.

**Syntax:** `[1, 2, "three", 4.0]`

**Operations:** indexing, slicing, append (`push`), pop, insert, remove, concatenation (`+`), repetition (`*`), membership (`in`), iteration.

**Truthiness:** empty list `[]` is `false`, non‑empty is `true`.

---

### Tuple (`tuple`)

Immutable, ordered collection. Often used for fixed‑size records.

**Syntax:** `(1, "two", 3.0)` or `(1,)` for single element.

**Operations:** indexing, slicing, concatenation (`+`), repetition (`*`), membership, iteration.

**Truthiness:** empty tuple `()` is `false`, non‑empty is `true`.

---

### Set (`set`)

Mutable, unordered collection of unique, **hashable** values.

**Syntax:** `{1, 2, 3}`

**Hashable types:** `int`, `float`, `complex`, `bool`, `string`, `bytes`, `tuple` (if all elements hashable), `frozen_set` (if all elements hashable), and frozen instances with `__hash__`.

**Operations:** `add`, `remove`, `has` (membership), `size`, union (`|`), intersection (`&`), difference (`-`), symmetric difference (`^`).

**Truthiness:** empty set `{}` (but see note below) is `false`, non‑empty is `true`.

> **Note:** `{}` in Xell creates an empty **map**, not an empty set. Use `to_set([])` to create an empty set.

---

### Frozen Set (`frozen_set`)

Immutable version of a set. Once created, elements cannot be added or removed.

**Syntax:** `~{1, 2, 3}` (or `~{}` for an empty frozen set; displayed as `<1, 2, 3>`).

**Operations:** membership, iteration, size, and all set operations that return a new set.

**Truthiness:** empty `~{}` is `false`, non‑empty is `true`.

---

### Map (`map`)

Mutable, ordered collection of key‑value pairs. Keys can be any **hashable** value; values can be any type. Iteration preserves insertion order.

**Syntax:** `{ "key": "value", 42: "answer", (1,2): "tuple key" }`

> **String keys must be quoted.** An unquoted key is an expression, as in Python: `{name: 1}` uses the value of the variable `name` as the key, and fails if `name` is undefined. Map destructuring follows the same rule: `{"name": n} = user`.

**Operations:** indexing (`map["key"]`), assignment (`map["key"] = new_value`), `has` (key membership), `remove`, `keys`, `values`, `entries`.

**Truthiness:** empty map `{}` is `false`, non‑empty is `true`.

---

## Type Checking

Use the `type()` built‑in to get the type name of any value:

```xell
print(type(42))        # "int"
print(type(3.14))      # "float"
print(type("hello"))   # "string"
print(type([]))        # "list"
```

For type‑aware logic, use `belong`, either as an operator (`obj belong Animal`) or in `incase`.

---

## Cross-Type Numeric Equality & Hashing

Numeric types (`int`, `float`, `complex`, and `bool` where `true == 1`, `false == 0`) compare equal across types when their mathematical values match (e.g. `1 == 1.0`, `2 == 2 + 0i`), and produce consistent hashes so they can be used interchangeably as map keys or set elements.

## Cyclic Equality (`==`)

Comparing self-referential / cyclic containers with `==` tracks visited object pairs to avoid infinite recursion.

## `toString` Representation

| Type | `toString` / `str()` Output |
|------|-----------------------------|
| `int` | decimal digits (e.g. `"42"`) |
| `float` | decimal representation (e.g. `"3.14"`) |
| `complex` | `(a+bi)` / `(a-bi)` |
| `bool` | `"true"` / `"false"` |
| `none` | `"none"` |
| `string` | the string itself |
| `list` | `"[1, 2, 3]"` |
| `tuple` | `"(1, 2, 3)"` |
| `set` | `"{1, 2, 3}"` |
| `frozen_set` | `"<1, 2, 3>"` |
| `map` | `"{k: v, ...}"` |

---

## Next Steps

Now that you understand Xell’s data types, learn how to work with them using **[Variables & Binding](variables-binding.md)**.

---

**Previous:** [Syntax Basics](syntax-basics.md)  
**Next:** [Variables & Binding](variables-binding.md)