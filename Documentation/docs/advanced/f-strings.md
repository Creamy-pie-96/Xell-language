# F‑Strings – String Interpolation

> **Previous:** [IDE – Integrated Development Environment](../tooling/ide.md)  
> **Next:** [Hash System](hash-system.md)

---

F‑strings (formatted string literals) are Xell's built‑in string interpolation mechanism. They allow you to embed expressions directly inside string literals using `{...}` syntax. F‑strings are evaluated at runtime, making them both powerful and convenient for constructing dynamic strings.

Think of f‑strings as **strings with holes** – you write the template, and Xell fills in the holes with the values of your expressions.

---

## Quick Reference

| Syntax | What it does | Example |
|--------|--------------|---------|
| `f"..."` | An f‑string literal | `f"Hello, {name}!"` |
| `{expr}` | Interpolates `expr` into the string | `f"Answer: {42}"` → `"Answer: 42"` |
| `{expr:format}` | Applies a format specifier | `f"Pi = {PI:.2f}"` → `"Pi = 3.14"` |
| `{{` | Escaped opening brace (literal `{`) | `f"{{brace}}"` → `"{brace}"` |
| `}}` | Escaped closing brace (literal `}`) | `f"{{brace}}"` → `"{brace}"` |
| `{expr!r}` | Uses `repr()` / `__repr__` (future) | – |
| `{expr!s}` | Uses `str()` / `__str__` (default) | – |

---

## Basic Syntax

An f‑string is a string literal prefixed with `f`:

```xell
name = "Xell"
version = 0.1
message = f"Welcome to {name} v{version}"
print(message)
```

**Output:**
```
Welcome to Xell v0.1
```

Inside the `{...}`, you can put **any expression** – not just variable names:

```xell
x = 10
y = 20
print(f"{x} + {y} = {x + y}")   # 10 + 20 = 30
print(f"sqrt(2) = {sqrt(2):.4f}")   # sqrt(2) = 1.4142
```

**Output:**
```
10 + 20 = 30
sqrt(2) = 1.4142
```

---

## Format Specifiers

Format specifiers control how values are displayed. They follow a colon (`:`) after the expression:

```xell
{value:format_spec}
```

### Alignment and Padding

| Specifier | Description | Example |
|-----------|-------------|---------|
| `{:<n}` | Left‑aligned in field width `n` | `{'abc':<5}` → `"abc  "` |
| `{:>n}` | Right‑aligned in field width `n` | `{'abc':>5}` → `"  abc"` |
| `{:^n}` | Centred in field width `n` | `{'abc':^5}` → `" abc "` |
| `{:c<n}` / `{:c>n}` | Custom fill character `c` | `{'abc':_<5}` → `"abc__"` |

```xell
print(f"|{'left':<10}|")   # |left      |
print(f"|{'right':>10}|")  # |     right|
print(f"|{'center':^10}|") # |  center  |
```

**Output:**
```
|left      |
|     right|
|  center  |
```

### Number Formatting

| Specifier | Description | Example |
|-----------|-------------|---------|
| `{:.nf}` | Float with `n` decimal places | `{PI:.2f}` → `"3.14"` |
| `{:w.nf}` | Float in width `w` with `n` decimal places | `{3.14159:8.2f}` → `"    3.14"` |
| `{:d}` | Integer (decimal) | `{42:d}` → `"42"` |
| `{:0nd}` | Zero‑padded integer of width `n` | `{42:05d}` → `"00042"` |
| `{:s}` | String representation | `{3.14159:s}` → `"3.14159"` |

```xell
pi = 3.141592653589793
n = 42

print(f"Pi: {pi:.2f}")           # Pi: 3.14
print(f"Pi: {pi:.5f}")           # Pi: 3.14159
print(f"Padded: {n:05d}")        # Padded: 00042
print(f"Width: {pi:8.2f}")       # Width:     3.14
```

**Output:**
```
Pi: 3.14
Pi: 3.14159
Padded: 00042
Width:     3.14
```

### Complex Numbers

Complex numbers show real and imaginary parts:

```xell
z = 2 + 3i
print(f"{z}")           # (2+3i)
print(f"{z:.2f}")       # (2.00+3.00i)
```

**Output:**
```
(2+3i)
(2.00+3.00i)
```

---

## Nesting F‑Strings

You can nest f‑strings inside expressions using single quotes inside double quotes (or vice versa):

```xell
name = "Xell"
greeting = f"Hello, {f'{name}'}!"   # nested
print(greeting)   # Hello, Xell!
```

**Output:**
```
Hello, Xell!
```

---

## Escaping Braces

To include literal `{` or `}` characters in an f‑string, double them:

```xell
name = "Xell"
print(f"{{name}} is a variable")   # {name} is a variable
print(f"{{{name}}}")               # {Xell}
```

**Output:**
```
{name} is a variable
{Xell}
```

---

## Magic Methods in F‑Strings

When interpolating an object, Xell checks for magic methods to determine its string representation:

1. **`__str__(self)`** – called for user‑friendly representation.
2. **`__print__(self)`** – called by `print()` (fallback if `__str__` is not defined).

```xell
class Person :
    name = ""
    age = 0

    fn __str__(self):
        give "Person(" + self->name + ", " + str(self->age) + ")"
    ;
;

p = Person("Alice", 30)
print(f"User: {p}")   # User: Person(Alice, 30)
```

**Output:**
```
User: Person(Alice, 30)
```

If no `__str__` is defined, the default `toString()` representation is used (usually `<struct ClassName>` or `ClassName(field1=val1, ...)`).

---

## Complete Example: Report Generator

```xell
bring * of datetime

name = "Project Xell"
version = "1.2.0"
author = "The Xell Team"
lines_of_code = 12438
test_coverage = 87.5
is_public = true
status = if is_public : "Open source" else : "Private"

report = f"""
=== Project Report ===
Name:        {name}
Version:     {version}
Author:      {author}
Lines of code: {lines_of_code}
Test coverage: {test_coverage:.1f}%
Public:      {is_public}
Status:      {status}
Last updated: {now()->format_date("%Y-%m-%d")}
"""

print(report)
```

**Expected output (varies by date):**
```
=== Project Report ===
Name:        Project Xell
Version:     1.2.0
Author:      The Xell Team
Lines of code: 12438
Test coverage: 87.5%
Public:      true
Status:      Open source
Last updated: 2026-07-23
```

---

## F‑String vs String Concatenation

| Aspect | F‑String | Concatenation (`+`) |
|--------|----------|---------------------|
| Readability | ✅ Clear and concise | ❌ Hard to read with many variables |
| Performance | ✅ Faster (single pass) | ❌ Creates intermediate strings |
| Expressions | ✅ Any expression | ❌ Only strings (need manual conversion) |
| Formatting | ✅ Built‑in | ❌ Manual (e.g., `round()`, `str()`) |
| Multi‑line | ✅ Preserves formatting | ❌ Awkward with line continuations |

**Prefer f‑strings** for any non‑trivial string construction.

---

## What NOT to Do

### 1. Forgetting the `f` Prefix

```xell
name = "Xell"
print("{name}")   # ❌ prints "{name}", not "Xell"
```

**Fix:** Add the `f` prefix: `f"{name}"`.

### 2. Using Backslashes Inside `{}`

```xell
print(f"{1\n2}")   # ❌ syntax error – newline inside expression
```

**Fix:** Use parentheses or avoid newlines inside `{}`.

### 3. Nested Braces Without Doubling

```xell
print(f"{{{name}}"}   # ❌ unbalanced braces
```

**Fix:** Use `{{` and `}}` for literal braces.

### 4. Using `%` Formatting (Python‑style) in F‑Strings

Xell f‑strings use `{expr:format}`, not `%s` or `%d`. The `%` operator is not supported for string formatting.

### 5. Assuming F‑Strings Support All Python Format Specifiers

Xell's format specifiers support the most common ones (alignment, padding, precision, number bases). Some advanced specifiers may not be implemented.

### 6. Using F‑Strings in the REPL Without Assigning Variables

```xell
> f"{x}"   # ❌ error – x is not defined
```

**Fix:** Define `x` first.

### 7. Expecting F‑Strings to Work in Raw Strings

```xell
s = fr"hello {name}"   # ❌ f and r can't be combined
```

**Why it fails:** `f` and `r` prefixes are mutually exclusive. Use `f"..."` for interpolation and `r"..."` for raw strings.

### 8. Using `__str__` for Debugging

`__str__` is for user‑friendly output. For debugging, use the default representation or implement a separate method.

### 9. Interpolating Very Large Expressions

```xell
print(f"{complex_computation_that_takes_seconds()}")   # ❌ slow
```

**Why it fails:** The expression is evaluated when the f‑string is evaluated. Keep expressions simple or compute them beforehand.

---

## See Also

- [Strings](../core/data-types.md) – string type reference
- [Built‑ins Reference](../core/builtins.md) – `str()`, `print()`
- [Magic Methods](../oop/oop-magic-methods.md) – `__str__`, `__print__`

---

**Previous:** [IDE – Integrated Development Environment](../tooling/ide.md)  
**Next:** [Hash System](hash-system.md)