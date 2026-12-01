# Documentation Reconciliation Plan (`DocsV2` → `Documentation/docs`)

## 1. Adoption & Reconciliation Table

| Item | Where it's from | Adoption Type | Target Old File / Section | Source Files to Verify Against |
| :--- | :--- | :--- | :--- | :--- |
| Scientific notation (`e`/`E`) & triple-quote dedent (`"""` vs `'''`) | `DocsV2/Lex.md` | Merge details | `docs/core/syntax-basics.md` (Literals → Numbers & Strings) | `src/lexer/lexer.cpp`, `src/lexer/token.hpp` |
| Significant newline rules & multi-line comment nesting check | `DocsV2/Lex.md` | Merge details | `docs/core/syntax-basics.md` (Significant Newlines & Comments) | `src/lexer/lexer.cpp` |
| Shell embedding lexer rules (`$cmd`, `shell { ... }`, `@{expr}`, `\@{`) & lexer error cases | `DocsV2/Lex.md` | Add new section | `docs/core/syntax-basics.md` (Shell Embedding / What NOT to Do) | `src/lexer/lexer.cpp` |
| Detailed escape sequence table (`\0`, `\a`, `\b`, `\f`, `\v`, byte strings) | `DocsV2/Lex.md` | Merge details | `docs/core/syntax-basics.md` / `docs/core/data-types.md` | `src/lexer/lexer.cpp` |
| Destructuring without `let`, paren-less calls, chained comparisons, `in`/`not in`, `is`, `**` | `DocsV2/Language Syntax.md` | Merge details | `docs/core/syntax-basics.md` & `docs/core/expressions.md` | `src/parser/parser.cpp`, `src/parser/ast.hpp` |
| `.xesy` INI-like format (`[Meta]`, `[KeyWords]`, `[PEG]`), valid keywords, slot-isolation, error examples | `DocsV2/Custom Dialects.md` | Add new section / Replace | `docs/advanced/peg-and-dynamic-grammar.md` & `docs/tooling/dialect-conversion.md` | `src/peg_frontend/*`, `src/common/dialect_convert.hpp`, `src/main.cpp`, `stdlib/dialect_template.xesy` |
| Remove `let x = ...` as variable declaration; document `x = expr` + `Environment::set` vs `define` | `DocsV2/Variable.md` | Merge details / Add new section | `docs/core/variables-binding.md` & `docs/core/data-types.md` (and `let` in all core/stdlib examples) | `src/parser/parser.cpp`, `src/interpreter/environment.hpp` |
| String mutability, `int64_t` overflow, cross-type numeric equality/hashing, `toString` table, cyclic `==` | `DocsV2/Variable.md` | Merge details / Add new section | `docs/core/data-types.md` | `src/interpreter/xobject.hpp`, `src/interpreter/xobject.cpp`, `src/lexer/lexer.cpp` |
| `for` expression single-value return (`break VALUE` / `give DEFAULT`), `loopEnv` single-scope gotcha | `DocsV2/Control Flow.md` | Merge details / Add new section | `docs/core/expressions.md` & `docs/core/control-flow.md` | `src/interpreter/interpreter.cpp` (`evalForExpr`, `execFor`) |
| `incase` `belong` inheritance (`isOrInherits`) & full built-in type list | `DocsV2/Control Flow.md` | Merge details | `docs/core/pattern-matching.md` | `src/interpreter/interpreter.cpp`, `src/parser/parser.cpp` |
| `@safe_loop(N)` / `max_iterations = N` & heuristic branch analysis | `DocsV2/Control Flow.md` | Merge details | `docs/core/decorators.md` & `docs/core/control-flow.md` | `src/interpreter/interpreter.cpp` (`analyzeSafeLoopStmts`) |
| `@dataclass` implementation (`__init__`, `__eq__`, `__print__`) & interfaces not in `isOrInherits` | `DocsV2/Objects Structs and Classes.md` | Merge details | `docs/core/decorators.md`, `docs/oop/oop-classes.md`, `docs/oop/oop-interfaces.md` | `src/interpreter/interpreter.cpp`, `src/interpreter/xobject.hpp` |
| `give` in generators (discards value), `containsYield` AST limits, `pendingOutput` & multi-source `for` | `DocsV2/Generators & Async.md` | Merge details / Add new section | `docs/core/generators.md` | `src/interpreter/interpreter.cpp`, `src/builtins/builtins_generator.hpp` |
| `async` / `await` "frontend-only" claim | `DocsV2/Generators & Async.md` | Skip | N/A (verified `evalAwait` is implemented in `interpreter.cpp:6775`) | `src/interpreter/interpreter.cpp` |
| Bare `throw` re-raise claim | `DocsV2/Error Handling & Error Types.md` | Skip | N/A (verified `execThrow` throws `RuntimeError` in `interpreter.cpp:8007`) | `src/interpreter/interpreter.cpp` |
| Registered error class names (`DivisionByZero`, `FileNotFound`, etc.) vs unregistered C++ categories; `try`/`catch` sibling scopes & no `try`/`finally` without `catch` | `DocsV2/Error Handling & Error Types.md` | Merge details | `docs/reference/error-types.md` & `docs/core/error-handling.md` | `src/lib/errors/error.hpp`, `src/interpreter/interpreter.cpp` (`registerErrorClasses`) |
| `generator` tracked by GC, deferred GC with `backgroundThreads_`, module `dataRefs` vs `shared_ptr` | `DocsV2/Memory Management, GC & Ordered Hash Table.md` | Merge details / Add new section | `docs/advanced/garbage-collection.md` | `src/xobject/gc.hpp`, `src/xobject/gc.cpp` |
| Integral-float & zero-imag-complex hash equality, `siphash` deterministic key | `DocsV2/Memory Management, GC & Ordered Hash Table.md` | Merge details | `docs/advanced/hash-system.md` | `src/hash/hash_algorithm.hpp` |
| Default export-all when no `export`, snapshot vs live exports, `@eager` is a no-op | `DocsV2/Modules, Imports & Linking.md` | Merge details | `docs/modules/modules-definition.md` & `docs/modules/modules-import.md` | `src/interpreter/interpreter.cpp`, `src/module/xmodule.hpp` |
| Stdlib search path `TODO(bytecode)`, `.xell_meta` actual usage, `ModuleLinker`, `ModuleIRCache` (`.xelir`) | `DocsV2/Modules, Imports & Linking.md` | Merge details / Add new section | `docs/modules/modules-resolution.md` & `docs/tooling/module-indexing.md` | `src/module/module_resolver.cpp`, `src/module/module_linker.hpp`, `src/ir/module_ir.hpp` |
| Tier 1 without `casting`, Tier 2 `bring *` flat registration vs bare `bring` placeholder | `DocsV2/Modules, Imports & Linking.md` | Merge details | `docs/modules/modules-builtins.md` | `src/builtins/module_registry.hpp`, `src/builtins/register_all.hpp` |
| `Int`/`Float`/`Complex`/`number` vs `int`/`float`/`complex`/`num`, `print` returning `0`, `str` vs `__str__`, `format()` edge cases, `input`/`exit`/`type`/container cast details | `DocsV2/Builtins Core IO, Types, Casting & Utilities.md` | Merge details | `docs/core/builtins.md` & `docs/reference/builtin-index.md` | `src/builtins/builtins_io.hpp`, `builtins_type.hpp`, `builtins_casting.hpp`, `builtins_util.hpp` |
| Bytes (Tier 1) builtins | `DocsV2/Builtins  Strings, Bytes, Regex & Tex.md` | Add new file | `docs/stdlib/stdlib-bytes.md` | `src/builtins/builtins_bytes.hpp` |
| TextProc (Tier 2) builtins | `DocsV2/Builtins  Strings, Bytes, Regex & Tex.md` | Add new file | `docs/stdlib/stdlib-textproc.md` | `src/builtins/builtins_textproc.hpp` |
| Regex edge cases & `bring` syntax | `DocsV2/Builtins  Strings, Bytes, Regex & Tex.md` | Merge details | `docs/stdlib/stdlib-regex.md` | `src/builtins/builtins_regex.hpp` |
| Collection gotchas (`sort` in-place, `range(10,0)`, `to_set(set)`, `len(bytes)`, `has` vs `contains`) | `DocsV2/Builtins — Collections (List, Map, Col.md` | Merge details | `docs/stdlib/stdlib-collections.md` | `src/builtins/builtins_list.hpp`, `builtins_map.hpp`, `builtins_collection.hpp` |
| DateTime, JSON/CSV/TOML/YAML, Archive, Math edge cases & `bring` syntax | `DocsV2/Builtins — Math, DateTime, JSON, Hash .md` | Merge details | `docs/stdlib/stdlib-datetime.md`, `stdlib-json.md`, `stdlib-archive.md`, `stdlib-math.md` | `src/builtins/builtins_datetime.hpp`, `builtins_json.hpp`, `src/common/json.hpp`, `builtins_archive.hpp`, `builtins_math.hpp` |

---

## 2. Suspicious or Outdated Old-Doc Claims

1. **`let x = ...` used across `docs/core/` and `docs/stdlib/`**: `let` is only for RAII (`let EXPR be NAME : ... ;`); `let x = 10` is a `ParseError`.
2. **`docs/tooling/dialect-conversion.md`**: Still documents an obsolete JSON `.xesy` format, `@convert`, and `--gen_xesy` / builtin renaming.
3. **`docs/core/data-types.md`**: Claims `int` is "arbitrary-precision (C++ `int64_t` under the hood, with overflow wrapping)" and `string` is immutable.
4. **`docs/core/expressions.md`**: Claims `for` expressions return a `list` of yielded values.
5. **`docs/core/pattern-matching.md`**: Claims `belong` does exact name matching without inheritance.
6. **`docs/core/decorators.md`**: Claims `@dataclass` is "Currently a placeholder".
7. **`docs/core/generators.md`**: Claims `give 3` in a generator returns `3` as the final value.
8. **`docs/core/error-handling.md`**: Shows `try ... finally` without `catch` (invalid syntax).
9. **`docs/advanced/garbage-collection.md`**: Claims `generator` is untracked by GC.
10. **`docs/modules/modules-definition.md` & `modules-resolution.md`**: Claims modules export nothing by default, exports are live bindings, and stdlib path is active in resolution.
11. **`docs/core/builtins.md`**: Claims `Int`/`Float`/`Complex`/`number` are simple aliases and documents `to_int`/`to_float`/`to_str`.

---

## 3. Questions for You

1. **New stdlib files**: Should I create `docs/stdlib/stdlib-bytes.md` and `docs/stdlib/stdlib-textproc.md` as separate files (matching `stdlib-regex.md`, `stdlib-json.md`, etc.), or merge Bytes into `stdlib-string.md`?
2. **`docs/tooling/dialect-conversion.md`**: Since it describes an obsolete JSON `.xesy` format, should I rewrite it in-place to match the current `[Meta]`/`[KeyWords]`/`[PEG]` `.xesy` format and `xell gen xesy` / `--dialect`, or keep a note about the old format?
3. **Broken/draft links**: When integrating `DocsV2` content, I will fix all internal links to use relative paths within `Documentation/docs/` (e.g., `../core/...`, `../stdlib/...`). Any specific link conventions you prefer?
