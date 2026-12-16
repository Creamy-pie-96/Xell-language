# Syntax Basics

> **Previous:** [Overview](overview.md)  
> **Next:** [Data Types](data-types.md)

---

## Lexical Structure

Xell’s syntax is designed to be clean and consistent. It borrows the best from Python’s readability, C‑style operators, and Ruby’s block‑like feel.

### Comments

Xell supports two comment styles:

#### Single‑line comments

Start with `#` and go to the end of the line:

```xell
# This is a comment
x = 10  # also a comment after code
```

#### Multi‑line comments

Use `-->` to start and `<--` to end. They can span multiple lines (comments do **not** nest; the first `<--` closes the comment):

```xell
--> This is a
    multi‑line comment
<--
```

Multi‑line comments can be placed anywhere whitespace is allowed.

---

### Block Termination and Newlines

Unlike Python, **newlines are not significant** for block structure — Xell uses explicit `:` and `;` delimiters to start and end blocks.  
A newline ends a statement (including inside blocks, REPL, and stdin). Semicolons (`;`) terminate blocks (`:` … `;`), not individual statements.

```xell
x = 10
print(x)
if x > 0 : print("positive") ;  # semicolon closes the if block
```

A semicolon is required to close every block body (`:` … `;`).

#### Several statements on one line

Two statements on the same line must be separated by a dot (`.`), unless a block closer already separates them:

```xell
x = 10
y = x . print(y)        # two statements
```

- `x = 1 y = 2` is a `ParseError`.
- After a number, leave a space before the dot (`x = 1 . y = 2`): `1.` reads as an unfinished decimal and is a `LexerError`.
- The dot is optional at the end of a line.

#### Newlines inside expressions

At statement level a newline ends the expression. Inside `( )`, `[ ]` and `{ }` an expression may continue across lines. A call's `(` must be on the same line as the callee, so a `(` at the start of a line begins a new statement:

```xell
total = (1
    + 2)          # one expression

greet = print
greet
("hi")            # two statements, not a call
```

#### Block syntax

A block starts with `:` and ends with `;`. It can contain multiple statements, separated by newlines.

```xell
if x > 0 :
    print("positive")
    y = x * 2
    print(y)
;   # end of if block
```

Indentation is not required but is strongly encouraged for readability.

---

### Identifiers

Identifiers name variables, functions, modules, etc.

- Must start with a letter (`a‑z`, `A‑Z`) or underscore (`_`).
- Subsequent characters can be letters, digits (`0‑9`), or underscores.
- Case‑sensitive: `foo` and `Foo` are different.

```xell
myVar = 10
_private = 20
camelCase = 30
snake_case = 40
```

Keywords (see [Keywords Reference](../reference/keywords.md)) cannot be used as identifiers.

---

### Literals

Xell has several literal forms:

#### Numbers

- **Integers**: `42`, `-100`, `0`, `0x1F` (hex), `0o77` (octal), `0b1010` (binary).  
  Underscores can be used as digit separators: `1_000_000`.

- **Floats**: `3.14`, `-0.001`, `1e5`, `1.2E10`, `3.14e-2` (scientific notation with `e` or `E`).

- **Imaginaries** (for complex numbers): `2i`, `3.14i`, `0xAi`.

#### Strings

- **Double‑quoted**: `"Hello"` – supports escape sequences (`\n`, `\t`, `\xHH`, `\uXXXX`, `\UXXXXXXXX`).
- **Single‑quoted**: `'Hello'` – same escapes.
- **Triple‑quoted**: `"""..."""` (multi‑line, automatically dedented) and `'''...'''` (multi‑line, preserves indentation verbatim).
- **Raw strings**: `r"..."` – backslashes are literal.
- **Byte strings**: `b"..."` – raw bytes, supports `\xHH` escapes.
- **F‑strings**: `f"..."` – interpolation with `{expr}` (see [F‑Strings](../advanced/f-strings.md)).

#### Booleans

- `true` and `false`

#### None

- `none` – null value.

#### Lists, Tuples, Sets, Maps

- **List**: `[1, 2, 3]`
- **Tuple**: `(1, 2, 3)` or `(1,)` for single element.
- **Set**: `{1, 2, 3}` (mutable)
- **Frozen set**: `~{1, 2, 3}` (immutable; `~{}` for empty)
- **Map**: `{ "key": "value", "answer": 42 }`

---

### Whitespace and Operator Parsing

Whitespace is generally ignored except as token separators. The parser follows the longest‑match rule for operators (e.g., `>>` is parsed as a single token, not two `>`).

Operators can be adjacent to identifiers and literals without spaces: `x+1` is parsed as `x + 1`.

---

### Calls Need Parentheses

Every function call uses parentheses: `print("hello")`. There is no paren-less form, so `print "hello"` is a `ParseError`.

---

### Shell Embedding Lexer Rules

Inside `shell { ... }` (or `shell->capture { ... }`, `shell(...) { ... }`), the lexer switches to shell mode:
- `@{expr}` interpolates a Xell expression; `\@{` escapes it as literal `@{`.
- Interpolation inside command substitution (`$(...)` or backticks) is not supported and raises a `LexerError`.
- Unclosed `@{`, empty `@{}`, or unclosed shell blocks raise a `LexerError`.

---

### Common Lexer Errors

The lexer raises `LexerError` on invalid lexical constructs, including:
- Unterminated multi-line comments (`-->` without `<--`)
- Unterminated string, f-string, or triple-quoted string literals
- Invalid numeric literals (e.g. `0x`, `0o`, `0b` without digits, trailing decimal point without digits, exponent without digits, invalid number suffix)
- Incomplete or invalid escape sequences (`\x`, `\u`, `\U` with missing/non-hex digits or out-of-range `\U`)
- Unclosed `{` in f-string interpolation or shell `@{expr}` errors

---

## Next Steps

Now that you know the basic building blocks, proceed to **[Data Types](data-types.md)** for a detailed look at each type.

---

**Previous:** [Overview](overview.md)  
**Next:** [Data Types](data-types.md)