# Xell Parser Drift Report: legacy hand-coded lexer/parser vs PEG frontend

Scope: read-only audit. No source file was modified. Both frontends are still in the tree and selectable at runtime (`xell` = legacy, `xell --peg` = PEG, routed in `src/common/frontend_compiler.hpp`).

| | Legacy | PEG |
|---|---|---|
| Lexer | `src/lexer/lexer.cpp`, `token.hpp` | none (scannerless); the grammar is `src/peg_frontend/default_grammar.hpp` |
| Parser | `src/parser/parser.cpp` | `peg_engine.hpp` + `ast_lowerer.hpp` (parse tree to `ast.hpp` nodes) |

## How the differential was run

- **AST diff:** A throwaway harness built outside the repo, in the session scratchpad (`/tmp/claude-1000/s/238642035962/scratchpad/{diff,stmt}.cpp`), links `build/libxell_lib.a`. It parses a file with both frontends and serializes each AST with the IR serializer (`ModuleIRCache::writeStmt`). The harness uses a scratch copy of `module_ir.hpp` that drops column data, so only structure, strings and line numbers are compared. It is not part of the repo.
- **Runtime diff:** the same script run with `xell --no-cache` and `xell --no-cache --peg`, comparing output.
- **Corpus:** all 226 `.xell`/`.xel`/`.nxel` files in the repo (`build*` and `tmp/` excluded). Results:
  - 67 files give identical ASTs.
  - 15 files give different ASTs. Two of those are JSON `.nxel` files, not Xell source.
  - 14 files fail only under PEG.
  - 9 files fail only under legacy.
  - 121 files fail under both, mostly fuzzer negatives. I did not triage those individually.
- **Probes:** about 330 minimal snippets covering every construct in the grammar, in `scratchpad/bt/`, `sn2/` and `rt/`.

Not covered:
- `layout: brace` and `layout: indent` dialects.
- Custom `[KeyWords]` in `.xesy` files.
- `.xesy` files under `tmp/`.

Clean areas, with no drift found:
- operator precedence and associativity: `**` right-assoc, unary vs `**`, `not`, chained comparison, shift, bitwise, `&&`/`||`/`|>`, ternary
- keyword set: all 56 keywords behave the same as identifiers, named args, params and members
- `->`, `-->`, `--`, `++`, `=>`, `>=` and `|` vs `||` vs `|>` tokenization in ordinary code
- f-string, raw string, `{}`/set/map/comprehension/frozenset/slice/spread literals
- if/for/while/loop/do/incase/class/struct/enum/decorator/bring forms

---

## 1. Summary table

| # | Category | Construct | Hand-coded behavior | PEG behavior | Severity |
|---|---|---|---|---|---|
| D1 | Terminator | `.` statement end (`x = y.`, `bring a from "f".`) | accepted (`parser.cpp:74`) | syntax error; `StmtEnd` is a dead rule | **Critical** |
| D2 | Whitespace | newline inside/after an expression | newline ends the statement | newline is skipped, so the next line continues the expression; silent miscompile | **Critical** |
| D3 | AST/lowering | keyword comparison ops `eq ne lt gt le ge` | normalized to `== != < > <= >=` | op string stays `eq`, etc.; runtime `NotImplementedError` | **Critical** |
| D4 | AST/lowering | chained assignment targets `a->b->c = v`, `a[0][1] = v`, `f()[0] = v` | full target | intermediate links dropped; wrong store or runtime error | **Critical** |
| D5 | Ordered choice | lambda in arg/element list `f(z, b => c)` | `z` and `b => c` are separate args | `LambdaExpr` alt `SlotParams` swallows `z, b` as params | **Critical** |
| D6 | AST/lowering | map destructuring alias `{x: p} = o` | binds `p` | binds `x`; `p` undefined | **Critical** |
| D7 | Lookahead | class `get p(self):` / `set p(v):` | property | syntax error (`!IdentCont` after whitespace skip) | **Critical** |
| D8 | Lexical | number literals `0x1F 0b101 0o17 1_000 1e5 1.5e-3` | accepted | rejected | **Critical** |
| D9 | Lexical | string escapes `\x41 \u0041 \U0001F600 \a \b \f \v`, bytes `\x00` | decoded | left as raw backslash text (wrong value, no error) | **Critical** |
| D10 | Lexical | `shell { echo "}" }` (brace inside quotes) | quote-aware | brace counter only; syntax error | **Critical** |
| D11 | Statement | `@notrack var(i)` | one `TrackStmt` with clauses | `@notrack` takes no clauses, so `var(i)` becomes a stray statement | **Critical** |
| D12 | Grammar | trailing comma in call args and tuple (`f(1,)`, `(1, 2,)`) | accepted | rejected | Behavioral |
| D13 | Grammar | `try:` block with no `catch` | accepted | rejected (`SlotCatches` requires 1 or more) | Behavioral |
| D14 | Lexical | block comment between operands (`1 --> c <-- + 2`) | accepted | rejected | Behavioral |
| D15 | Grammar | compound assign `**= |= &= ^= <<=` | accepted | rejected (`SlotAssignOp` only `+ - * / %`) | Behavioral |
| D16 | AST | `!a` unary op | normalized to `not` | op string `!` | Minor |
| D17 | AST | `x = 1` where the value spans lines (multi-line map, triple string, `@watch("..")` sub-expr) | per-node `line` differs from PEG | not fully decoded; line numbers differ | Minor |
| D18 | AST | `ModuleDef::isExported` for `export module` | never set | set to true | Minor |
| D19 | AST | `$ ls -l` command text | `" ls -l"` (leading space kept) | `"ls -l"` | Minor |
| D20 | Errors | message text and location on malformed input | specific (`Expected ';' to close if statement`) | generic (`syntax error, unexpected 'x', expecting ...`); unterminated string reports line 2 vs 1 | Minor |
| D21 | Grammar | PEG accepts what legacy rejects: chained ternary `a if c else b if d else e`, lambda default `(a=1)=>a`, map expr keys `{a+1: 2}`, enum without commas, line-leading `+ b` continuation | ParseError | accepted | Minor (PEG more permissive) |

D1 to D11 are 11 distinct drifts, and D4/D6/D3/D2 are AST or precedence mismatches. The 5-drift threshold is exceeded.

---

## 2. Side-by-side references and minimal repros

Line numbers refer to the working tree at `b069116` plus the dirty `testing.xell`.

### D1. `.` statement terminator is not in the PEG grammar (Critical)

- Legacy: `parser.cpp:74-78` `consumeStatementEnd()` consumes `TokenType::DOT`.
- PEG: `default_grammar.hpp:140` defines `StmtEnd <- ( '.' / ... )`, but nothing references it. `Program` (`:132`) is `Statement (_ Statement)*`.
- Repro:
  ```xell
  x = y.
  ```
  Legacy parses it (then `UndefinedVariable`). PEG: `syntax error, unexpected '.'`.
- Real files that fail under PEG: `Extensions/examples/demo.xel:11` (`bring ... .`) and `Extensions/examples/lib/string_utils.xel:44` (`break.`).

### D2. Newlines are whitespace inside expressions (Critical, silent)

- Legacy: tokens include `NEWLINE`; a newline ends the expression statement.
- PEG: `%whitespace <- [ \t\r\n]*` (`default_grammar.hpp:576`) is applied after every token. `_` (`:135`) includes `\n`. The operator slots start with `_` (`SlotAddOp :441`, `SlotMulOp :447`, `SlotBitOrOp :394`, `SlotBitAndOp :406`, `SlotUnaryOp :458`). `Postfix_Call :468`, `Postfix_Index :475` and `Postfix_Member :482` have no horizontal-only guard. `HS` (`:136`) exists but is not used for this.
- Repros (runtime, legacy vs PEG):
  ```xell
  x = 5
  y = x
  -1
  print(y)         # legacy 5, PEG 4   (y = x - 1)
  ```
  ```xell
  fn g(): give 1 ;
  x = g
  (2)              # legacy: x is <fn g>; PEG: g(2) -> ArityError
  ```
  ```xell
  l = [10, 20]
  x = l
  [0]              # legacy: [10, 20]; PEG: 10
  ```
  The fuzzer corpus hits this too: `Test_suit/tests/fuzzer/results/fuzz_1784794570.xell` has `vxklr = -7` followed by `(4 / ...)` on the next line, which PEG parses as a call on `7`.

### D3. Keyword comparison operators are not normalized (Critical)

- Legacy: lexer maps `eq ne lt gt le ge` to the symbol tokens, so `BinaryExpr.op` is `==`, etc.
- PEG: `SlotEqOp :416` and `SlotCmpOp :426` produce `OpKwEq ...` nodes tagged `kw_eq`, etc. `ast_lowerer.hpp:336-350` `normalizeOpNode` looks for those tags via `hasSlotTag`, but the output keeps the raw word, so the tags apparently never reach the slot. `and`, `or`, `not`, `is` and `belong` are unaffected because the raw-text fallback happens to equal the canonical name.
- Repro:
  ```xell
  a = 1
  b = 2
  print(a ne b)
  ```
  Legacy `true`. PEG: `NotImplementedError: 'binary operator 'ne'' is not yet implemented`.
- In-repo: `test/scripts/lint_test/mylib/str_lib.xel:4` (`eq`).
- Suspected consequence, not tested: custom `[KeyWords]` dialects, where the op text would be the custom word.

### D4. Assignment-chain lowering drops intermediate links (Critical)

- Legacy: `parser.cpp:607-700` builds the full target expression.
- PEG: grammar `AssignChain` (`default_grammar.hpp:293-296`); lowering in `ast_lowerer.hpp:357-420` (`lowerAssignChain`).
- Repros (runtime):
  ```xell
  a = [[1, 2], [3, 4]]
  a[0][1] = 9
  print(a)         # legacy [[1, 9], [3, 4]]; PEG [[1, 2], 9]
  ```
  ```xell
  class B: c = 0 ;
  class A: b = B() ;
  a = A()
  a->b->c = 5      # legacy OK; PEG AttributeError: 'A' has no field 'c'
  ```
  ```xell
  l = [1, 2]
  fn f(): give l ;
  f()[0] = 7       # legacy [7, 2]; PEG TypeError: index assignment not supported on function
  ```
  The AST dump also shows `a->b(1)->c = 2` losing `b`.

### D5. `LambdaExpr` swallows preceding arguments (Critical, ordered choice)

- Legacy: `parser.cpp:3159-3203` (paren form) and `:3278` (bare ident form) check for `=>` immediately after a single identifier. Params are never merged with earlier args.
- PEG: `Primary` (`:493`) tries `LambdaExpr` first. `LambdaExpr <- ( '(' _ SlotParams? _ ')' / SlotParams ) _ '=>' ...` (`:521`). The bare `SlotParams` alternative accepts `z, b` as a 2-parameter list. There is no `!','` guard or lookahead restricting it to one identifier.
- Repros (runtime):
  ```xell
  fn f(a, g): give g(a) ;
  z = 2
  print(f(z, b => b + 1))   # legacy 3; PEG ArityError: 'f' expects 2 arg(s), got 1
  ```
  ```xell
  z = 2
  l = [z, b => b + 1]
  print(len(l))             # legacy 2; PEG 1
  ```

### D6. Map destructuring alias binds the wrong name (Critical)

- Legacy: `parser.cpp:857+` (`parseDestructuringPattern`) binds the value pattern.
- PEG: `DestructMapItem <- SlotName (_ ':' _ DestructItem)?` (`:310`); lowering at `ast_lowerer.hpp:1582-1600` takes the alias from `item->nodes[1]`.
- Repro:
  ```xell
  o = {"x": 1, "y": 2}
  {x: p, y: q} = o
  print(p, q)      # legacy: 1 2; PEG: UndefinedVariable 'p'
  ```
  The AST dump shows PEG binds `x` and `y`.

### D7. Properties fail because of lookahead after whitespace skip (Critical)

- Legacy: `parser.cpp:1635-1680` (`get`/`set` are contextual keywords).
- PEG: `PropertyGet <- 'get' !IdentCont _ SlotName ...` (`default_grammar.hpp:287-288`). The literal `'get'` is followed by implicit whitespace skipping (`%whitespace`), so `!IdentCont` is evaluated against the `p` of `get p(`, which always fails. Unlike `GiveHasValue :217`, `SlotBpPause :319` and the `KW_*` rules, this rule has no `{ no_whitespace }`. This is my reading of the grammar, not separately verified.
- Repro:
  ```xell
  class A:
    x = 1
    get p(self): give self->x ;
  ;
  ```
  Legacy parses. PEG: `syntax error, unexpected 'p'`.
- The same pattern (literal then `!IdentCont`, without `no_whitespace`) is worth checking elsewhere: `'on'/'off'` (`:315`), `'sample'` (`:316`), `'when'` (`:317`) and the `TrackVars`-family literals (`:325-328`) have no word-boundary at all (`@debug online` matches `on`).

### D8. Number literals (Critical)

- Legacy: `lexer.cpp:298-425` handles `0x`, `0o`, `0b`, `_` separators and `e/E` exponents.
- PEG: `ImaginaryLiteral/FloatLiteral/IntLiteral` (`default_grammar.hpp:564-566`) are decimal only.
- Repros, each rejected by PEG: `x = 0x1F`, `x = 0b101`, `x = 0o17`, `x = 1_000`, `x = 1e5`, `x = 1.5e-3`.

### D9. String and bytes escapes (Critical, silent)

- Legacy: `lexer.cpp:515-560` decodes `\" \' \\ \n \t \r \0 \a \b \f \v \x` and `\u`/`\U` (`\u`/`\U` at `:479-497`).
- PEG: `ast_lowerer.hpp:196-215` handles only `\n \t \r \\ \" \' \0` and passes anything else through as backslash plus char.
- Repro (runtime):
  ```xell
  print("\x41\u0042")        # legacy AB; PEG \x41B
  print("\U0001F600")        # legacy a smiley; PEG \U0001F600
  print(len("a\rb\ac"))      # legacy 5; PEG 6
  print(len(b"ab\x00c"))     # legacy 4; PEG 7
  ```

### D10. Shell block brace scanning ignores quotes (Critical)

- Legacy: `lexer.cpp:714-791` tracks quotes while counting braces.
- PEG: `ShellBody <- < '{' ~ShellBraces* '}' >` and `ShellBraces <- ![{}] . / '{' ~ShellBraces* '}'` (`:534-535`) count braces only.
- Repro:
  ```xell
  x = shell { echo "}" }
  print(x)         # legacy: } then 0; PEG: syntax error
  ```

### D11. `@notrack` with clauses (Critical)

- Legacy: `parser.cpp:2032-2060` parses `@notrack` and `@track` with categories and groups into one `TrackStmt` (`isNotrack`).
- PEG: `TrackStmt <- (TrackNotrack / '@track' (_ TrackClause)*)` (`:322`). `TrackNotrack <- '@notrack'` takes no clauses, so `var(i)` is parsed as a separate expression statement.
- Repro (`test/fixtures/notrack_test.xel`):
  ```xell
  @debug on
  @notrack var(i)
  total = 0
  for i in [1, 2] :
    total = total + i
  ;
  print(total)     # legacy 3; PEG UndefinedVariable: 'i'
  ```

### D12. Trailing comma in call args and tuples (Behavioral)

- Legacy: `parser.cpp:3258` (tuple) and the call-argument loop near `:3302` accept a trailing comma.
- PEG: `SlotArgs <- ArgItem (_ ',' _ ArgItem)*` (`:470`) has no `','?` tail, unlike `SlotElements :552`. `TupleLiteral :548` also lacks it.
- Repros: `print(f(1, 2,))` and `print((1, 2,))`. Both are rejected by PEG.
- Parameter lists `fn f(a, b,)` are rejected by both.

### D13. `try` without `catch` (Behavioral)

- Legacy accepts `try:\n x = 1\n;`. PEG `TryCatchStmt :223` requires `SlotCatches` (`CatchClause (_ CatchClause)*`, 1 or more).

### D14. Block comment between operands (Behavioral)

- `x = 1 --> c <-- + 2`: legacy OK; PEG `unexpected '+'`. The operator slots start with `_ <...>` and `{no_whitespace}` (`:441`), which appears to interact badly with `BlockComment`. `x = --> c <-- 1` works in both.

### D15. Compound assignment operators (Behavioral)

- Legacy accepts `**=`, `|=`, `&=`, `^=`, `<<=`.
- PEG `SlotAssignOp <- < ('+' / '-' / '*' / '/' / '%')? '=' >` (`:300`) only supports 5 operators. `a **= 2` fails.
- Note: legacy rejects `//=`; both reject `//`.

### D16 to D21 (Minor)

- **D16:** `!a` yields op `!` under PEG and `not` under legacy. Both are handled at runtime by `interpreter.cpp:2343` and `:4509`, but the analyzer and IR consumers may key on one spelling.
- **D17:** Line numbers differ inside multi-line map literals, triple-quoted strings and the parsed sub-expression of `@watch("x > 5")` (`test/fixtures/watch_test.xel`, `ast_lowerer.hpp:918-921`). I did not decode which line each side picks; runtime error lines for `1/0` inside a multi-line map were the same.
- **D18:** `ast_lowerer.hpp:865-868` sets `ModuleDef::isExported`. Legacy `parseExportDecl` (`parser.cpp:2463-2528`) never does. Only `symbol_collector.hpp:417` and IR serialization read it, so the PEG behavior is arguably the correct one.
- **D19:** `$` command text: leading space preserved in legacy only.
- **D20:** Error text and position. Examples: `if a:\n x = 1` gives legacy `Expected ';' to close if statement` and PEG `syntax error, expecting '(' or '[' ...`. An unterminated string `x = "abc` gives legacy line 1 and PEG line 2. Lines otherwise matched across the 16 malformed inputs I tried.
- **D21:** PEG accepts: `a if c else b if d else e`, `(a = 1) => a`, `{a + 1: 2}`, `enum E:\n A, B = 2, C\n;`, `x = a\n  + b` (see D2).

---

## 3. Fix recommendations (highest priority first)

1. **D2, newline sensitivity.** Stop `%whitespace` from consuming `\n` inside expressions, or give expression operators and postfix tails an explicit same-line `HS` guard. Concretely:
   - Use `HS` instead of `_` in operator slots `:394 :406 :441 :447 :458` and in the other binary-op slots.
   - Make `Postfix_Call`, `Postfix_Index`, `Postfix_Slice` and `Postfix_Member` require same-line `(`, `[` and `->`, e.g. `SlotCallee HS '(' ...`.
   - Keep newline-insensitivity only inside `()`/`[]`/`{}` if the legacy lexer allows it (it does, per `call_nl` and `list_nl` probes).
   - This is the largest silent-miscompile risk. Add regression tests from the three runtime repros.
2. **D4, D6, D3.** Fix the lowering bugs in `ast_lowerer.hpp`:
   - `lowerAssignChain` (`:357-420`) must fold every `AssignChainStep`, not just the last.
   - `slot_destruct_map_item` (`:1582-1600`) must read the alias from the right child.
   - `normalizeOpNode` (`:336-350`): find out why `kw_eq`, `kw_ne` and the others never match, and fall back to a text map (`eq→==` etc.) if `ast_name` is not preserved on single-reference rules.
3. **D5, lambda ordered choice.** Replace the bare `SlotParams` alternative with a single identifier: `( '(' _ SlotParams? _ ')' / SlotParamName ) _ '=>' ...`, or add `!( _ ',' )` plus `&(... '=>')` lookahead so `a, b =>` is only taken inside parentheses.
4. **D1, `.` terminator.** Wire `StmtEnd` into `Statement`/`Program`, e.g. `Program <- _ (Statement StmtEnd? (_ Statement StmtEnd?)*)? _`. The `.` must not conflict with `FloatLiteral`; mirror the lexer rule that `1.` is an error.
5. **D7, properties.** Add `{ no_whitespace }` (or reorder to `'get' &[ \t] HS SlotName`) on `PropertyGet`/`PropertySet`, and audit the other literal-then-`!IdentCont` rules (`'on'/'off'`, `'sample'`, `'when'`, `TrackVars` family).
6. **D8, D9, D10 (lexical parity).**
   - Number literals: add `0[xX][0-9a-fA-F_]+`, `0[bB]`, `0[oO]`, `_` separators and `[eE][+-]?\d+` before `IntLiteral`/`FloatLiteral`. Order the longer forms first.
   - Escapes: port the `lexer.cpp:515-560` switch (`\a \b \f \v \x \u \U`) into the lowerer's unescape at `ast_lowerer.hpp:196-215`. Do the same for `BytesLiteral`.
   - Shell blocks: make `ShellBraces` quote-aware.
7. **D11.** Allow clauses after `@notrack` (`TrackNotrack <- '@notrack' (_ TrackClause)*`).
8. **D12, D13, D15.** Add `','?` to `SlotArgs` and `TupleLiteral`, make `SlotCatches` optional when `KW_FINALLY` or nothing follows, and extend `SlotAssignOp` to include `**`, `|`, `&`, `^`, `<<`, `>>` (whichever the legacy lexer's `*_EQUAL` tokens cover).
9. **D14.** Re-check `_ <...> {no_whitespace}` operator slots against `BlockComment`.
10. **D16 to D21.** Decide for each whether PEG or legacy is the intended behavior:
    - Normalize `!` to `not` in the lowerer for consistency.
    - Port `isExported` to the legacy parser, or document it.
    - Add error-message mapping for common mistakes (missing `;`, missing `:`).
    - Decide whether D21's extra PEG-accepted forms are intended language extensions; if so, back-port them or document them.

## 4. Suggested guard

The scratchpad harness (`diff.cpp`, `stmt.cpp`) is small. If you want a standing guard, it could become a `parser_diff_test` that fails on any AST difference across `test/scripts/**` and `Test_suit/**`. Today 15 of the 226 repo files diverge, and `peg_pipeline_test` does not currently catch it.
