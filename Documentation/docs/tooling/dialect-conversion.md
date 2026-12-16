# Custom Dialects (`.xesy`)

> **Previous:** [Modules and Imports](../modules/modules-definition.md)  
> **Next:** [Shell Integration](../core/shell.md)

---

A **dialect** in Xell is a `.xesy` file that tells the compiler how to parse Xell source code. It can rename keywords, replace grammar rules, and change the block‑delimiter layout — all without touching the compiler itself. Unlike plain source files, a dialect is itself a small configuration format with three sections: `[Meta]` (identity and layout), `[KeyWords]` (keyword renames), and `[PEG]` (grammar overrides). The compiler validates every dialect before using it, so mistakes in a dialect are caught before they can produce confusing parse errors in your real code.

---

## Quick Reference

| Section / Syntax     | What it does                           | Minimal example                                  |
| -------------------- | -------------------------------------- | ------------------------------------------------ |
| `[Meta]`             | Dialect identity and layout            | `layout = "xell"`                                |
| `inherits`           | Include (or skip) the default grammar  | `inherits = "none"`                              |
| `layout`             | Block delimiter style                  | `layout = "brace"`                               |
| `block_start` / `block_end` | Custom block words (xell layout) | `block_start = "begin"`                         |
| `[KeyWords]`         | Rename a canonical keyword             | `fn = "def"`                                     |
| `[Operators]`        | Respell an operator                    | `"==" = "equals"`                                |
| `[PEG]`              | Add or override a PEG rule             | `IfStmt <- ...`                                  |
| `{ ast_name: Node }` | Tag a PEG rule as a canonical AST node | `{ ast_name: IfStmt }`                           |
| `slot_*` rule        | Named semantic slot the lowerer reads  | `SlotCond <- Expression { ast_name: slot_cond }` |
| `--gen_xesy`         | Scaffold a new dialect file            | `xell --gen_xesy my.xesy`                        |

---

## Defining a Dialect

Run `xell --gen_xesy [output.xesy]` to scaffold a dialect. The tool writes a `.xesy` file containing the three sections with sensible defaults, ready for editing:

```ini
[Meta]
dialect_name = "My Custom Xell Dialect"
author = ""
xell_version = "0.1.0"
inherits = "default"
layout = "xell"
version = "1"

[KeyWords]
# Uncomment and customize any canonical keyword below
# fn = ""
# if = ""

[PEG]
# Add or override PEG rules using cpp-peglib syntax
```

- The file is plain INI-like text; `#` starts a comment.
- Only `[Meta]` is required. `[KeyWords]` and `[PEG]` may be empty.
- Sections may appear in any order; the compiler collects them before validating.
- A source file selects its dialect with an `@grammar` line, which `xell --revert` adds for you. There is no command-line option for it:

```xell
@grammar "my.xesy"
```

---

## `[Meta]` — Identity and Layout

The `[Meta]` section tells the compiler what the dialect is and how its blocks are written.

| Key            | Meaning                                                   | Default     |
| -------------- | --------------------------------------------------------- | ----------- |
| `dialect_name` | Human-readable name (for error messages)                  | `"Xell"`    |
| `author`       | Free-form credit string                                   | `""`        |
| `xell_version` | Version of Xell the dialect targets                       | `"0.1.0"`   |
| `version`      | Dialect's own version string                              | `"1"`       |
| `inherits`     | Parent grammar: `"default"` or `"none"`                   | `"default"` |
| `layout`       | Block delimiter style: `"xell"`, `"brace"`, or `"indent"` | `"xell"`    |
| `block_start`  | Word or symbol that opens a block (xell layout only)      | `":"`       |
| `block_end`    | Word or symbol that closes a block (xell layout only)     | `";"`       |

```ini
[Meta]
dialect_name = "Pylang"
inherits = "default"
layout = "indent"
version = "1"
```

- `inherits = "default"` starts from Xell's reference grammar. Every rule that isn't overridden behaves exactly as in plain Xell.
- `inherits = "none"` disables the reference grammar entirely — you must supply all rules yourself. This is intended for experimental languages layered on top of Xell.
- An unknown `layout` value is an error.

### Layouts

`layout` controls what opens and closes a block. It rewrites the built‑in `BlockStart` / `BlockEnd` rules (and the conditional/try/incase rules that reference them).

| Layout             | Block opens with               | Block closes with | Example                    |
| ------------------ | ------------------------------ | ----------------- | -------------------------- |
| `"xell"` (default) | `:`                            | `;`               | `if x > 0 : print(x);`     |
| `"brace"`          | `{`                            | `}`               | `if x > 0 { print(x); }`   |
| `"indent"`         | `:` + newline + indented lines | dedent            | `if x > 0 :\n    print(x)` |

```xell
# With layout = "brace"
if x > 0 {
    print(x)
}
```

The `indent` layout is implemented by converting indentation into the two sentinel characters `\x1E` and `\x1F`, which are not legal source characters — so you can't accidentally produce them by typing.

An indented block needs at least one line, so an empty block is written with `none` (a no-op statement):

```xell
class Empty:
    none
```

`none` alone is also accepted as a member of a `class`, `struct`, `interface` or `mixin` body in every layout, where it does nothing.

### Custom block words

With the `xell` layout, `block_start` and `block_end` replace `:` and `;`:

```ini
[Meta]
block_start = "begin"
block_end = "end"
```

```xell
fn sign(n) begin
    if n < 0 begin give -1 else begin give 1 end
end
```

- Set both, and only with `layout = "xell"`. They must differ and must not be spelled like a keyword of the dialect.
- As with `: ;`, one closer ends a whole `if … elif … else` or `try … catch … finally` chain.
- Word delimiters are reserved: `end` can no longer be a variable name, while `endpoint` still can.

---

## `[KeyWords]` — Renaming Keywords

The `[KeyWords]` section lets you override the surface form of any canonical Xell keyword. Keys are the **canonical** keyword names (the ones the AST understands); values are the words you want to use instead.

```ini
[KeyWords]
fn = "def"
give = "return"
if = "when"
else = "otherwise"
true = "yes"
false = "no"
none = "nil"
```

With this dialect, the following Xell source is valid:

```xell
def add(a, b) :
    return a + b
;

when x > 0 :
    print("positive")
otherwise :
    print("non-positive")
;
```

Rules and behaviour:

- **Keys must be known canonical keywords.** The valid set is exactly the keys of the internal `keywordRuleNames()` table (`fn`, `give`, `if`, `elif`, `else`, `for`, `while`, `in`, `break`, `continue`, `try`, `catch`, `finally`, `throw`, `incase`, `let`, `be`, `loop`, `do`, `bring`, `from`, `as`, `module`, `export`, `requires`, `enum`, `struct`, `class`, `inherits`, `immutable`, `private`, `protected`, `public`, `static`, `interface`, `implements`, `abstract`, `mixin`, `with`, `yield`, `async`, `await`, `true`, `false`, `none`, `and`, `or`, `not`, `is`, `belong`, `bind`, `shell`, `of`, `get`, `set`). An unknown key is a **fatal validation error** that names the offending line.
- **Word boundaries are automatic.** Every custom keyword rule is emitted with `!IdentCont` after the literal, so `iffy` never parses as `if` + `fy`. You don't need to add boundary checks.
- **Values may contain spaces**, but if the value ends with an identifier character the boundary check is added (`!IdentCont`); otherwise it is omitted, so a value ending in an operator (`=>`, `::`) works correctly.
- The value `""` (the commented-out default in the scaffold) means "leave the canonical keyword unchanged" — the empty string is ignored.

```ini
[KeyWords]
fn = "def"      # OK — 'def' takes the place of 'fn'
foo = "bar"     # ERROR: 'foo' is not a canonical keyword
```

---

## `[Operators]` — Respelling Operators

Each line maps a canonical operator symbol to the dialect's spelling. Quote both sides:

```ini
[Operators]
"==" = "equals"
"+" = "plus"
"->" = "::"
"=>" = "~>"
```

Operators that can be respelled: `|| && |> | ^ & == != >= <= > < << >> + - * / % ** ! ~ ++ -- => ->`. A spelling cannot contain spaces. Compound assignment (`+=` …), module paths in `bring` / `requires` and the return-type arrow keep their canonical spelling.

---

## Converting Between Dialects

`xell --convert <file> [map.xesy]` rewrites a dialect file as canonical Xell; `xell --revert <file> <map.xesy>` rewrites a file into the map's dialect (adding its `@grammar` line). Both work in place and change only keywords, operators (also inside f-string `{…}` and shell `@{…}` code) and block delimiters. Comments, blank lines, strings and relative indentation stay as written.

- Between `: ;`, `{ }` and custom block words, a conversion and its reverse give back the original file byte for byte.
- Into the indent layout, one-line blocks are split onto their own lines, and an empty block gets an indented `none`. Converting back keeps that `none` (it might have been written by hand).
- The result is parsed again in the target dialect and must have the same structure, or nothing is written. Converting a variable named like a reserved word of the target (for example `end`) therefore fails with a parse error.
- A dialect whose `[PEG]` section redefines `BlockStart` / `BlockEnd`, or a rule that uses them, cannot be converted into or out of: the converter takes block delimiters only from `[Meta]`.

---

## `[PEG]` — Grammar Overrides

The `[PEG]` section lets you add or replace grammar rules using cpp‑peglib syntax. Each rule is a single block in the form:

```
RuleName <- <alternatives>
```

A rule body may end with a **node tag** — a pair of braces containing `ast_name: <CanonicalNode>` — that tells the lowerer what AST node to produce.

```peg
IfStmt <- KW_IF SlotCond _ BlockStart _ SlotBody _ BlockEnd { ast_name: IfStmt }
```

- **Rule names** are matched literally (no whitespace inside the name).
- **Overriding** works by name: if a rule with the same name already exists (from `inherits`), yours replaces it; the compiler's deduplication logic keeps only the last definition.
- **`ast_name` values** must be one of:
  - a **canonical AST node** from `ast_schema.hpp` (e.g. `IfStmt`, `BinaryExpr`, `FnDef`), or
  - a **semantic slot tag** (`slot_*`) or **keyword tag** (`kw_*`).
    Anything else is a **validation error** naming the offending rule.
- **Semantic slots** are how the lowerer finds structure. A slot is a rule whose name begins with `slot_`; the lowerer looks up e.g. `slot_cond`, `slot_body`, `slot_else_body`, `slot_lhs`, `slot_op`, `slot_rhs`. The `ast_schema.hpp` registry declares, for each canonical node, which slots are **required** and which are **optional** — and the validator enforces it (see below).
- **Sub-expression parsing** for f‑strings and shell‑block interpolation uses the _active_ dialect grammar. If you rename `fn` to `def`, f‑string expressions like `f"{fn x => x}"` are re‑parsed with the same keyword table, so consistency is preserved.

### Required slots

For every rule you write with a **canonical** `ast_name`, the validator computes which `slot_*` tags are reachable in the rule (stopping at nested canonical nodes) and compares them against the schema's `requiredSlots`.

```peg
# Missing slot_body — IfStmt requires slot_cond AND slot_body
IfStmt <- KW_IF SlotCond _ BlockStart _ BlockEnd { ast_name: IfStmt }
```

This fails with:

```
Grammar validation error in 'my.xesy' rule 'IfStmt' ({ ast_name: IfStmt }):
missing required semantic slot 'slot_body'
```

The correct form supplies the slot:

```peg
IfStmt <- KW_IF SlotCond _ BlockStart _ SlotBody _ BlockEnd { ast_name: IfStmt }
```

You can always supply **extra** slots beyond the required set; the schema's `optionalSlots` list documents the ones the lowerer understands.

### Nested nodes don't leak slots

The slot collector stops at **nested canonical nodes**, so slots inside an embedded `FnDef` (e.g. inside `DecoratedFnDef`) don't accidentally satisfy the outer node's requirements.

```peg
DecoratedFnDef <- SlotDecorators SlotFn { ast_name: DecoratedFnDef }
SlotDecorators <- (DecoratorItem _)+        { ast_name: slot_decorators }
SlotFn         <- FnDef                     { ast_name: slot_fn }
```

The inner `FnDef`'s `slot_name`, `slot_params`, and `slot_body` are not surfaced to `DecoratedFnDef`, which only needs `slot_decorators` and `slot_fn`.

---

## Complete Example

Suppose you want a Python-flavoured dialect that:

1. renames `fn` → `def`, `give` → `return`, `true`/`false` → `True`/`False`, `none` → `None`,
2. keeps Xell's block layout (so no brace or indent rewriting),
3. replaces `ElifBranch` so that `elif` becomes `elsif`.

```ini
# pylang.xesy
[Meta]
dialect_name = "Pylang"
author = "your name"
xell_version = "0.1.0"
inherits = "default"
layout = "xell"
version = "1"

[KeyWords]
fn      = "def"
give    = "return"
true    = "True"
false   = "False"
none    = "None"
and     = "and"
or      = "or"
not     = "not"

[PEG]
# Rename "elif" to "elsif" at the grammar level as well — the keyword
# override changes the token, but the rule name matches 'elif' in the base
# grammar, so we override the rule to point at the custom keyword.
ElifBranch <- KW_ELIF SlotCond _ BlockStart _ SlotBody _ { ast_name: slot_elif }
```

Source in this dialect:

```xell
def factorial(n) :
    if n <= 1 :
        return 1
    elsif n == 2 :
        return 2
    else :
        return n * factorial(n - 1)
    ;
;

print(factorial(5))   # 120
```

Key points shown:

- `def`, `return`, `elsif`, `True`/`False`/`None` all parse as their canonical counterparts.
- `layout = "xell"` means `:` … `;` is unchanged.
- The `[PEG]` rule is a placeholder here — because keyword overrides already happen at the token level, the base grammar's `ElifBranch` rule still matches `elsif`. Overriding the rule is only needed when you want to change the **shape** of the branch (extra tokens, different slots).

---

## What NOT to Do

### 1. Renaming a keyword that isn't canonical

```ini
[KeyWords]
loopwhile = "loop"   # error
```

**Why it fails:** `[KeyWords]` keys are looked up in `keywordRuleNames()`, which contains exactly the canonical keyword names from the reference grammar. An unknown key produces:

```
Unknown keyword 'loopwhile' in [KeyWords] of 'my.xesy' (line N)
```

The compiler reports this via `ModuleError` at the keyword's source line (tracked separately during `.xesy` parsing), so you can find it immediately.

```ini
[KeyWords]
loop = "forever"   # correct — 'loop' is canonical
```

### 2. Unknown `ast_name` tag

```peg
IfStmt <- KW_IF SlotCond _ BlockStart _ SlotBody _ BlockEnd { ast_name: IfStatement }
```

**Why it fails:** the validator checks every `{ ast_name: X }` against `canonicalAstSchema()` and the semantic tag prefixes. `IfStatement` is not a registered node, so:

```
Grammar error in rule 'IfStmt': unknown ast_name 'IfStatement'
(not a canonical Xell AST node)
```

The correct tag is `IfStmt`.

```peg
IfStmt <- KW_IF SlotCond _ BlockStart _ SlotBody _ BlockEnd { ast_name: IfStmt }
```

### 3. Missing a required semantic slot

```peg
ForStmt <- KW_FOR SlotVars _ KW_IN SlotIterables _ BlockStart _ BlockEnd { ast_name: ForStmt }
```

**Why it fails:** `ForStmt` in `ast_schema.hpp` declares `requiredSlots = { "slot_vars", "slot_iterables", "slot_body" }`. The rule above supplies `slot_vars` and `slot_iterables` but no `slot_body`, so the validator rejects it. The lowerer would otherwise crash on `firstSlot(slots, "slot_body")` returning null.

```peg
ForStmt <- KW_FOR SlotVars _ KW_IN SlotIterables _ BlockStart _ SlotBody _ BlockEnd { ast_name: ForStmt }
```

### 4. Relying on whitespace‑sensitive keywords without boundaries

```ini
[KeyWords]
fn = "func"
```

If you write `func_tion(x)` in source, **it will not** parse as `func` followed by `_tion` because every custom keyword rule is emitted with `!IdentCont` automatically. But if you hand‑write a `[PEG]` rule that matches a bare word and omit the boundary check, you can break this guarantee:

```peg
# WRONG — 'iffy' will match
KW_IF <- 'if' { no_whitespace }
```

**Why it fails:** `KW_IF` is used as a token boundary; without `!IdentCont`, `iffy` becomes `if` + `fy`. Always include the boundary if you replace a keyword rule by hand, or better — use `[KeyWords]` and let the compiler emit the safe version.

```peg
# Correct
KW_IF <- 'if' !IdentCont { no_whitespace }
```

---

## See Also

- [Lexical Structure](../core/syntax-basics.md) — tokens the grammar must produce.
- [Modules and Imports](../modules/modules-definition.md) — `module`, `bring`, `requires` (all of which are keyword‑overridable).
- [Shell Integration](../core/shell.md) — how `shell { … }` and `@{expr}` interact with the active dialect.
- [PEG and Dynamic Grammar](../advanced/peg-and-dynamic-grammar.md) — canonical nodes and their required slots (for advanced `[PEG]` authoring).

---

**Previous:** [Modules and Imports](../modules/modules-definition.md)  
**Next:** [Shell Integration](../core/shell.md)
