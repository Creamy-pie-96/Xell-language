# PEG Frontend & Dynamic Grammar (`.xesy`)

> **Previous:** [Gotchas & Pitfalls](gotchas.md)

---

Xell parses source with a **PEG (Parsing Expression Grammar) frontend** by default, which also enables **custom syntax dialects** via `.xesy` files and the `@grammar` directive. The older hand-written Lexer + Parser is kept behind the `--legacy` flag.

---

## Architecture Overview

The unified front-end entrypoint is `FrontendCompiler` (`src/common/frontend_compiler.hpp`), which routes source files based on `CompileOptions`:

1. **Files with `@grammar` directive** (or an explicit `grammarPath`) → routed to the **PEG frontend** immediately.
2. **`--legacy` CLI flag** (`globalUseLegacy() == true`) → routed to the old hand-written **Lexer + Parser**.
3. **Otherwise** → routed to the **PEG frontend** with Xell's default PEG grammar.

`FrontendCompiler` also supports caching via `ModuleIRCache` in `~/.cache/xell` (or `$XDG_CACHE_HOME/xell`, overridable with `XELL_CACHE_DIR` / `--cache-dir`, and disabled with `--no-cache`).

---

## Core Components (`src/peg_frontend/` & `src/PEG/`)

| Component | File | Role |
|---|---|---|
| **peglib** | `src/PEG/peglib.h` | Underlying C++ PEG parser library (`peg::parser`, `peg::Ast`). |
| **PegEngine** | `src/peg_frontend/peg_engine.hpp` | Parses source using either a resolved `XesyConfig` or the default Xell PEG grammar, and provides `SubExprParser` for f-string and shell-block interpolations using the active PEG grammar. |
| **Default Grammar** | `src/peg_frontend/default_grammar.hpp` | Built-in PEG grammar for standard Xell syntax. |
| **LayoutPreprocessor** | `src/peg_frontend/layout_preprocessor.hpp` | Pre-pass (Phase 2.5) for indentation-based dialects (`processIndentLayoutWithMap`): converts indentation changes into synthetic `INDENT` (`\x1E`) and `DEDENT` (`\x1F`) markers while preserving newline counts and recording `lineColAdjustments` for `SourceSpan` accuracy. |
| **GrammarValidator** | `src/peg_frontend/grammar_validator.hpp` | Layer C validator (`GrammarValidationResult`) that validates and compiles `.xesy` PEG grammars once before parsing. |
| **AST Schema** | `src/peg_frontend/ast_schema.hpp` | Canonical AST node registry (`canonicalAstSchema()`, `AstNodeSchema`) defining valid Xell AST node names and their required/optional semantic slot tags (`slot_<name>`). |
| **AstLowerer** | `src/peg_frontend/ast_lowerer.hpp` | Order-independent named-slot lowering (`peg::Ast` → `xell::Program`) with zero legacy Lexer/Parser fallbacks. |

---

## `.xesy` Dynamic Grammar Format

`.xesy` files (`src/common/dialect_convert.hpp`) use a sectioned configuration format parsed into `dialect::XesyConfig` and `dialect::XesyMeta`:

```ini
[Meta]
dialect_name = "My Dialect"
author = "Zero"
xell_version = "0.1.0"
inherits = "default"        # "default", "none", or path to parent .xesy
layout = "xell"             # "xell", "brace", or "indent"
version = "1"

[KeyWords]
if = "jodi"
else = "nahole"

[PEG]
IfStmt <- SlotCond 'then' SlotBody (SlotElse)? '.' { ast_name: IfStmt }
```

### Layout Modes

- `"xell"` (default): Standard Xell `:` and `;` block delimiters.
- `"brace"`: Brace-delimited blocks.
- `"indent"`: Indentation-sensitive blocks processed by `LayoutPreprocessor` using `INDENT_CHAR` (`\x1E`) and `DEDENT_CHAR` (`\x1F`).

### Inheritance & Validation

- `inherits` can be `"default"` (recommended), `"none"` (standalone grammar), or a path to a parent `.xesy` file.
- `[Meta]` also supports `dialect_name`, `author`, `xell_version`, `version`, and `layout` (`"xell"`, `"brace"`, or `"indent"`).
- `[KeyWords]` maps canonical Xell keywords (such as `fn`, `if`, `elif`, `else`, `for`, `in`, `while`, `loop`, `break`, `continue`, `return`, `yield`, `try`, `catch`, `finally`, `throw`, `class`, `struct`, `interface`, `enum`, `mixin`, `abstract`, `inherits`, `implements`, `with`, `match`, `case`, `default`, `bring`, `module`, `requires`, `let`, `const`, `true`, `false`, `none`, `and`, `or`, `not`, `is`, `in_range`, `async`, `await`, `shell`, `defer`, `using`, `scope`, `give`, `take`) to custom dialect keywords.
- `[PEG]` rules reference `ast_name` and named semantic slots (`slot_cond`, `slot_body`, etc.), which `GrammarValidator` checks against `canonicalAstSchema()` and `AstLowerer` lowers directly to `xell::Program`.

### Slot Isolation

Named slots (`slot_<name>`) are **isolated per AST node**: nested `ast_name` nodes do not leak their internal slots to an enclosing node. For example, an `IfStmt`'s `slot_cond` and `slot_body` only see direct slot children of that `IfStmt` node, not slots inside nested statements or expressions.

### Common Errors & Validation Rules

`GrammarValidator` rejects invalid `.xesy` files before parsing:

1. **Renaming a non-canonical keyword** in `[KeyWords]` (e.g., `defn = "foo"` instead of `fn = "foo"`) fails validation because only canonical Xell keywords can be overridden.
2. **Unknown `ast_name` tag** (e.g., `{ ast_name: MyCustomStmt }`) fails validation against `canonicalAstSchema()`.
3. **Missing a required semantic slot** (e.g., `IfStmt` without `slot_cond` or `slot_body`) fails validation.
4. **Missing word boundaries** in `[PEG]` keyword rules (e.g., `'if'` without `!IdentCont` instead of `'if' !IdentCont`) causes identifiers like `iffy` to misparse as `if` + `fy`.

> **See also:** [Custom Dialects (`.xesy`)](../tooling/dialect-conversion.md) for a full user-facing guide and complete examples.
