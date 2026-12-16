# PEG frontend fix plan

Status: **PROPOSAL, awaiting approval.** No file under `src/` has been changed. Compiler, parser, grammar and lowerer changes start only after you approve this plan.

The only repo changes made while preparing it are test-side:

- `test/parser_diff_test.cpp` (new)
- `test/peg_probes/**` (new: 460 probe files plus `known_drifts.txt`)
- a `parser_diff_test` target in `CMakeLists.txt`

Inputs: `PARSER_DRIFT_REPORT.md` (D1 to D21), plus the white-box audit below (D22 to D32).

---

## 1. White-box audit results

### 1.1 Method

- Every `TokenType` in `src/lexer/token.hpp` (about 130 tokens) was mapped to the grammar rule or lowerer branch that handles it.
- Every `Parser::parse*` method (59) was checked against its PEG counterpart.
- Every distinct `ParseError("…")` message in `parser.cpp` (62) was turned into a probe, because each message marks a branch the legacy parser deliberately handles.
- About 200 further probes were added (`test/peg_probes/ast/statements_and_blocks`).

### 1.2 Token and method coverage

| Token / method group | PEG handling | Status |
|---|---|---|
| All 56 keyword tokens | `KW_*` rules (`default_grammar.hpp:30-89`) | OK; same behaviour as identifier / named arg / param / member |
| `EQ NE GT LT GE LE` | `OpKw*` rules (`:417-430`) | **D3** |
| `IS` + `NOT` (compound `is not`) | none | **D22 (new)** |
| `PLUS_EQUAL … PERCENT_EQUAL`, `SLASH_EQUAL` | `SlotAssignOp` (`:300`) | OK |
| `STAR_STAR_EQUAL AMP_EQUAL PIPE_EQUAL CARET_EQUAL LSHIFT_EQUAL RSHIFT_EQUAL` | missing | **D15** |
| `TILDE` as unary / bitwise-NOT (`parser.cpp:2930-2945`) | only `~{` frozen set (`:549`) | **D23 (new)** |
| `DOT` (statement terminator) | `StmtEnd` unused (`:140`) | **D1** |
| `ELLIPSIS`, `ARROW`, `FAT_ARROW`, `PIPE PIPE_PIPE AMP_AMP BAR AMP CARET LSHIFT RSHIFT BANG BANG_EQUAL` | ordinary rules | OK |
| `AT` + debug decorators (`@debug @breakpoint @watch @checkpoint @profile @log @track`) | `DebugStmt` (`:314-332`) | OK except `@notrack` **D11**. `@breakpoint(5)` is rejected by both. |
| `AT` + `@safe_loop` before `loop` (`parser.cpp:2176`) | missing | **D24 (new)** |
| `AT` + `IMMUTABLE` as decorator name (`parser.cpp:1903`) | `DecoratorItem` takes `Identifier` only (`:193`) | **D25 (new)** |
| `NUMBER` (hex / oct / bin / `_` / exponent), `IMAGINARY` with exponent | decimal only | **D8** (`1e3i` added) |
| `STRING` / `BYTE_STRING` escapes | `ast_lowerer.hpp:196-215` | **D9** |
| `F_STRING` `\{` escape | not handled | **D32 (new)** |
| `RAW_STRING`, `rb"…"`, `rf"…"` | both frontends treat `rb`/`rf` as identifier + string | no drift (legacy gap, ignore) |
| `SHELL_CMD`, `SHELL` | `ShellCmdExpr`, `ShellBlock` | OK except **D10**, **D19**, **D27 (new)** |
| `RAW_SHELL_BLOCK` (lexer.cpp:1223; `parser.cpp:4077`) | `ShellBody` | OK except **D10** |
| `NEWLINE` | `%whitespace` swallows it | **D2** |
| `parseDestructuringPattern` / `parseTopLevelDestructuringPattern` | `Destruct*` (`:302-310`) | **D6**, **D26 (new)**, **D30 (new)** |
| `parseBringStmt` (`from "dir" bring …`, `parser.cpp:2283`) | `BringStmt` (`:246`) | **D28 (new)** |
| `parseDecoratedFnDef` | `DecoratedFnDef/ClassDef` | **D24, D25** |
| `parseFString` | lowerer `FStringExpr` | **D32** |
| literal range checks (`parser.cpp:3028`, and int/float range) | `std::stoll` / `stod` in lowerer (`ast_lowerer.hpp:1018-1033`) | **D29 (new)**: PEG aborts the process |
| every other `parse*` | has an equivalent | probed, no further drift |

### 1.3 Newly discovered drifts (D22 to D32)

Each row has a probe under `test/peg_probes/ast/…` or `runtime/`.

| # | Construct | Legacy | PEG | Sev. |
|---|---|---|---|---|
| **D22** | `a is not b` | op `"is not"` (`parser.cpp:2693-2729`); prints `true` | parsed as `a is (not b)`; prints `false`; silent wrong result | **Critical** |
| **D23** | `~5`, `~a & b` (bitwise NOT) | `-6` (`parser.cpp:2930`) | syntax error | **Critical** |
| **D24** | `@safe_loop` / `@safe_loop(max_iterations=5)` / `@safe_loop 5` before `loop:` | `LoopStmt.safeLoop/maxIterations` (`parser.cpp:2176`) | syntax error. Breaks `golden/regression/break_nested.bug/*`. 13 repo `.xel/.xell` files mention `@safe_loop`. | **Critical** |
| **D25** | `@immutable` before a class | accepted (`parser.cpp:1903`) | syntax error. Breaks the fuzzer inputs `fuzz_1784794647`, `668` and `705`. | **Critical** |
| **D26** | `{"a": x} = f()` (string key in map pattern) | accepted (`parser.cpp:162`) | syntax error | Behavioral |
| **D27** | `shell(timeout=10) { … }` (`=` as well as `:`) | accepted | syntax error (`NamedArgExpr` is `:` only, `:472`) | Behavioral |
| **D28** | `from "dir" bring a` statement | accepted (`parser.cpp:2283`) | syntax error | Behavioral |
| **D29** | `x = 99999999999999999999`, `1.0e999`, `007` | `ParseError` (range / leading-zero, `parser.cpp:3028`) | int overflow: process dies with `Fatal error: stoll`; float overflow: syntax error; `007` accepted | Behavioral (crash) |
| **D30** | `[...a, b] = f()`, `[...a, ...b] = f()` | `ParseError: rest must be last / only one` (`parser.cpp:127,217`) | accepted silently | Minor (PEG too permissive) |
| **D31** | `static x = 1` in a `struct` | error | accepted | Minor (PEG too permissive) |
| **D32** | ``f"\{a}"`` | literal `{a}` | interpolates `\` + a, printing `\1` | Minor |

Behaviours that stay as they are on purpose:
- `D18` PEG sets `isExported`.
- `D21` PEG-only syntax is kept.

### 1.4 The 9 files that fail only under legacy (PEG improvements to keep)

Probe result, `LEGACY_ERR`:

| # | File | Legacy error | Why PEG accepts it |
|---|---|---|---|
| 1 | `test/scripts/module_test/lint_import_test.xel:116` | `Expected 'bring' after 'from "dir"'` | `bring Circle of shapes from "class_module.xel"`: PEG `BringPart` supports `of` + `from` together (`:248`) |
| 2 | `Test_suit/tests/fuzzer/results/fuzz_1784794539.xell:4` | `Expected field definition or method in class body` | `async fn` inside a class body (`ClassMethodDef` → `FnDef` with `SlotAsync`) |
| 3 | `…/fuzzer/results/fuzz_1784794601.xell:5` | same | same |
| 4 | `…/fuzzer/results/fuzz_1784794720.xell:4` | same | same |
| 5 | `…/fuzzer/results/fuzz_1784794812.xell:4` | same | same |
| 6-9 | `Test_suit/tests/golden/regression/fuzzer_gen/fuzz_1784794{539,601,720,812}.xell` | same | exact copies of 2 to 5 |

So the 9 files are 1 real test file plus 4 fuzzer inputs, each duplicated in `fuzzer_gen/`.

Runtime follow-up: `fuzzer_gen/fuzz_1784794812.xell` parses under PEG but then **times out** (an infinite loop in the generated program). `fuzzer_gen/fuzz_1784794539.xell` passes under PEG.

Additional PEG-only accepts from the probes, kept per D21 or noted as permissive:
- `enum E: A, B = 2, C ;` and `export enum`
- chained ternary, lambda defaults, `{a + 1: 2}` and `{a if b else c: 1}`
- a second `requires … of …` line in a module
- `static` in struct (D31, permissive)

Each stays recorded as `LEGACY_ERR` in `known_drifts.txt`, so a PEG change that loses one of them fails the test.

### 1.5 Baseline observations

- **The golden suite is not a usable oracle today.** `Test_suit/tests/runner/test_runner.py` reports 2 of 92 passing on the legacy frontend at HEAD. The expected files are stale; for example `json_parse_basic.xell` fails with `ValueError: invalid format specifier`. So golden pass/fail cannot show PEG parity.
  - I compared *actual* outputs of `xell` and `xell --peg` instead.
  - Over 210 corpus files (`golden/**`, `test/scripts/**`, `test/fixtures/**`, fuzzer results, run in a scratch copy), 65 gave identical output.
  - The non-fuzz differences were exactly `notrack_test` (D11), `break_nested` and `good_nested` (D24), and `lint_import_test` (PEG improvement). The 3 module-test files that fail with `unexpected 'else'` fail the same way in both frontends.
  - The fuzzer-result differences are error-message wording on inputs both reject.
  - Action in Phase 0: fix or refresh the stale golden expectations in a separate change, so goldens can become a second oracle.
- **The C++ unit tests never exercise PEG.** `property_test`, `class_test`, `forloop_test` and the other 30 or so `test/*_test.cpp` files build `Lexer` + `Parser` directly. Only `peg_pipeline_test` touches the PEG engine. Constructs such as `~`, `0x`, `\x41`, `**=`, `<<=`, `&=`, `^=` and `get name(self)` appear **only** in those C++ tests, so no `.xel` file covers them. Phase 0 adds a frontend switch (below).
- Grammar rules `ElifBranch`, `IfStmt`, `TryCatchStmt`, `CatchClause`, `InCaseStmt` and `InCaseBranch` are **re-declared** for brace and indent layouts (`default_grammar.hpp:712-733`). Any fix touching them must be made in all three places.

---

## 2. Design policies and how each phase honours them

1. **Stay scannerless.** All fixes are PEG rules or `ast_lowerer.hpp` code. Nothing new is added to `src/lexer/`.
2. **`.xesy` modularity.** Checklist applied to every grammar edit:
   - Never hard-code a canonical keyword text in a rule that has a `KW_*` rule. Use `KW_*`, `OpKw*` and the `Slot*` tagging.
   - Contextual words that are not in `keywordRuleNames()` (`get`, `set`, `on`, `off`, `sample`, `when`, `pause`, `var`, `fn`, `class`, `obj`, `loop`, `conditions`, `scope`, `perf`) cannot be renamed by a dialect today. D7 fixes the first two (see decision 3).
   - Any rule that hard-codes block shape must also be added to the brace and indent override blocks (`:710-735`). That applies to D11, D13 and D24.
   - `BlockStart`/`BlockEnd` are used by name, never as `':'`/`';'`, except where the current grammar already does (`IfExpr`, `InCaseExprBranch`).
   - Lowerer code that compares operator text must go through a keyword-to-canonical map built from the active `XesyConfig`, not from the English words.
3. **D1.** `.` is an inline terminator via `StmtEnd`; `1.` stays a float syntax error.
4. **D16.** `!` is normalized to `not` in `ast_lowerer.hpp`.
5. **D18.** Keep PEG's `isExported = true`. The diff test records this as an *accepted* divergence (nested `export module` stays `DIFF` forever, id `ACCEPTED-D18`).
6. **D21.** Keep chained ternary, lambda defaults, expression map keys and optional enum commas. The D5 and D2 fixes are written so these keep working, and each stays pinned by a probe.

---

## 3. Decisions I need from you

1. **D2 (newline sensitivity), how to get "newline ends the statement at depth 0, but is whitespace inside `()`/`[]`/`{}`".** Legacy does exactly that (probed: `(1⏎+ 2)`, `f(1⏎, 2)` and `[1⏎]` parse; `x = 1 +⏎ 2`, `a and⏎ b` and `f = (a) =>⏎ a` do not).
   - **Option A (recommended).** `%whitespace` becomes horizontal-only (`HS`: spaces, tabs, `\r`, block comments). Every place the grammar already writes `_` between tokens inside brackets keeps newline-skipping. Binary-operator slots use `HS`, which also fixes D14.
     - Newlines are then **not** skipped before a binary operator even inside brackets, so `(a⏎ - b)` and `f(x⏎(y))` would no longer parse. Legacy accepts these today.
     - To keep them, add a bracketed-expression variant of the operator tail: inside brackets use `_` before `+ - * / …`. Cost: one extra rule per level (about 14).
   - **Option B.** Accept the limitation: continuation lines must end the previous line with an operator or comma. This cannot be had without the extra rules.
   - **Option C.** A pre-pass that blanks newlines inside brackets, like `LayoutPreprocessor`. Rejected: it needs string/comment/shell awareness, i.e. a lexer.

   I plan Option A with the bracketed tails, and will verify against the `bracket_nl_*` probes added in Phase 0.
2. **D18 and D21 in the diff test.** Confirm that entries `ACCEPTED-D18` (nested `export module`) and the `LEGACY_ERR` entries remain permanently in `known_drifts.txt`. The test then fails if they ever *disappear* unexpectedly.
3. **D7 / `get`, `set`.** To make them dialect-renamable I would add `get`/`set` to `keywordRuleNames()` (`default_grammar.hpp:27-91`) but **exclude them from the `Keyword` alternation** (`:699-706`). They must remain valid identifiers outside class bodies. This changes the template emitted by `xell --gen_xesy` (`main.cpp:105`). Alternative: leave them hard-wired (smaller change, not dialect-renamable).
4. **D13 / `try` without `catch`.** Legacy accepts it, but is it meaningful (finally-only)? I propose accepting `try` + optional `catch` + optional `finally` and requiring at least one of `catch`/`finally`. Say if you want `try` alone allowed.

---

## 4. Phased plan

Every phase ends with the same gate:

```
cmake --build build -j && ctest --test-dir build --output-on-failure -R 'parser_diff_test|peg_pipeline_test|parser_test'
build/parser_diff_test            # prints NEW DRIFT / CHANGED / FIXED? lines
```

`FIXED?` lines are removed from `test/peg_probes/known_drifts.txt` in the same commit. A phase is done when its drift ids have no entries left (except `ACCEPTED-*` / `LEGACY_ERR`).

### Phase 0: test harness (done, pending your review)

Already in the tree:

| Item | Location |
|---|---|
| AST differential + runtime differential test | `test/parser_diff_test.cpp`; CMake target `parser_diff_test` (`CMakeLists.txt`, after `peg_pipeline_test`) |
| Column-free serializer copy generated at configure time | `${build}/parser_diff_gen/ir/module_ir_nocol.hpp` (from `src/ir/module_ir.hpp`; no `src/` edit) |
| Probes | `test/peg_probes/ast/{lexical_and_expr,statements_and_blocks,sn}/` (433 files) and `test/peg_probes/runtime/` (27 files) |
| Recorded current drifts (the ratchet; 135 entries, drift-id column still empty, to be filled in Phase 0) | `test/peg_probes/known_drifts.txt` (regenerate with `parser_diff_test --regen`) |
| Corpus scanned in addition to probes | `test/scripts`, `test/fixtures`, `stdlib`, `demo`, `readme`, `Extensions/examples`, `Test_suit/tests/golden` |

Still to do in Phase 0 (test-only):

1. **Extra probes** to pin behaviour before D2 / D5 / D1 are touched:
   - `bracket_nl_*`: `(a⏎ - b)`, `f(x⏎(y))`, `[a⏎ for a in b]`, `x = {⏎1: 2}`
   - `lambda_*`: `f(z, b => c)`, `(a=1)=>a`, `a=>b=>a+b`, `f((a, b) => a, 1)`
   - `dot_*`: `x = y.`, `print(x). if a: b ;`, `[...a]`, `1.` (must fail), `1 .abs`
   - `is_not`, `~`, `@safe_loop` variants, `@immutable`
   - indent-layout and brace-layout variants of every block probe (use `@grammar` + a small `.xesy` under `test/peg_probes/dialects/`)
   - a custom-`[KeyWords]` dialect probe (`eq` renamed, `and` renamed)
2. **Frontend switch for the C++ unit tests.** Add `test/support/frontend.hpp` with `parseSource(src)` honouring `XELL_TEST_FRONTEND=peg`. Migrate `parser_test`, `property_test`, `class_test`, `forloop_test`, `let_be_test`, `expr_loop_test`, `decorator_test` first. This is how the `~`, `0x`, `\x41` and compound-assign constructs get PEG coverage.
3. **Golden suite refresh.** Regenerate stale `.expected` files in a separate commit, then run `Test_suit` with a `--xell` wrapper `xell --peg "$@"` as a second oracle. (The wrapper approach was verified.)
4. **CTest registration** for the golden run under both frontends (`ctest -R golden_legacy|golden_peg`).

Verify: `ctest -R parser_diff_test` passes on HEAD (all current drifts recorded), and fails after any grammar edit that changes behaviour.

### Phase 1: silent miscompiles and AST lowering (D2, D3, D4, D6, D22)

| Id | Change | Target |
|---|---|---|
| **D3** | Find why `hasSlotTag(opSlot, "kw_eq")` never matches (dump `Ast` for `a eq b`). Fix at the source of the tag. Fallback: map operator text through the active dialect's keyword table (custom word → canonical → symbol). `is/and/or/not/belong` currently work only through the raw-text fallback, which breaks as soon as a dialect renames them. | `ast_lowerer.hpp:336-350` (`normalizeOpNode`), call sites `:1091,1114,1135`; `default_grammar.hpp:416-430` |
| **D22** | Add `is not` as one operator: `SlotEqOp <- (OpKwIs _ OpKwNot / OpKwIs / …)` emitting op `"is not"`. Both words come from `KW_IS`/`KW_NOT`. | `default_grammar.hpp:414-419` + `normalizeOpNode` |
| **D4** | `lowerAssignChain` must fold every `AssignChainStep` (call / index / member), and the final `->member`/`[index]` becomes the assignment target. Add a lowerer unit test comparing against legacy AST for the four repros. | `ast_lowerer.hpp:357-420` (lowerAssignChain, `AssignChainStep` branch ~`:403`); `default_grammar.hpp:293-299` |
| **D6** | Read the alias from the `DestructItem` child of `slot_destruct_map_item`, not `nodes[1]`. Add `{"k": x}` (D26) in the same edit. | `ast_lowerer.hpp:1582-1600`; `default_grammar.hpp:310` |
| **D2** | Option A: `%whitespace <- HS` (`:576`); operator slots (`:394,406,441,447,458` and the other binary/postfix slots) use `HS` before the operator and `_` after it only where legacy allows; bracketed expressions get `_`-tolerant operator tails; `Postfix_Call`/`Index`/`Slice`/`Member`/`IncDec` (`:468-485`) require same-line `(`/`[`/`->`. `GiveHasValue`-style predicates (`:217-229,463`) are unchanged. D14 is fixed by the same `%whitespace` change. Re-check the brace/indent overrides (`:710-735`) and `layout_preprocessor.hpp`. | `default_grammar.hpp:135-136,394-485,576` |

Verify:

```
build/parser_diff_test                     # D2/D3/D4/D6/D22/D14 entries -> FIXED?
build/xell --no-cache --peg test/peg_probes/runtime/nl_neg.xell      # 5
build/xell --no-cache --peg test/peg_probes/runtime/keyops.xell      # true true false true false false
build/xell --no-cache --peg test/peg_probes/runtime/chain_member.xell
build/xell --no-cache --peg test/peg_probes/runtime/chain_index.xell
build/xell --no-cache --peg test/peg_probes/runtime/destruct_alias.xell
```

Risk: D2 is the largest change. `.xesy` dialects that override expression rules must be tested (Phase 0 dialect probes).

### Phase 2: grammar and lookahead (D1, D5, D7, D11 to D16, D18, D21, D23 to D28, D30)

| Id | Change | Target |
|---|---|---|
| **D1** | `Program <- _ (Statement StmtTerm? (_ Statement StmtTerm?)*)? _` with `StmtTerm <- HS '.' !'.'`. Add `'.'` to the "value follows" negative lookaheads of `give/break/throw/yield` (`:217,219,229,463`). `IntLiteral <- < [0-9]+ > !IdentCont !'.'` so `1.` stays an error (FloatLiteral already tried first); add a clear message. Also block-final `give a. ;`. | `default_grammar.hpp:132,140,217-229,463,566` |
| **D5** | Replace the bare `SlotParams` alternative of `LambdaExpr` with a single identifier: `('(' _ SlotParams? _ ')' / SlotParamName) HS '=>' …`. | `default_grammar.hpp:521` |
| **D7** | `PropertyGet/Set`: build the word via a `KW_GET`/`KW_SET` rule with `no_whitespace` and `!IdentCont` (decision 3), or minimally add `{ no_whitespace }` to the two rules. Audit the same pattern in `'on'/'off'`, `'sample'`, `'when'`, `Track*` literals. | `default_grammar.hpp:287-288,315-331`, `:699-706` if decision 3 |
| **D11** | `TrackNotrack <- '@notrack' (_ TrackClause)*`; check `ast_lowerer.hpp:966` still sets `isNotrack`. Add to brace/indent overrides only if needed (it is not block-shaped). | `default_grammar.hpp:322-323` |
| **D12** | `SlotArgs`/`TupleLiteral`/`SlotParams`: allow trailing `','?`. | `default_grammar.hpp:470,548,199` |
| **D13** | Optional `SlotCatches` when `finally` present (decision 4); mirror in brace/indent `TryCatchStmt` overrides. | `default_grammar.hpp:223,717,730` |
| **D15** | `SlotAssignOp <- < ('**' / '<<' / '>>' / '+' / '-' / '*' / '/' / '%' / '&' / '\|' / '^')? '=' >`, longest first; check `Assignment`, `MemberAssignment`, `IndexAssignment` and that `a <= b` / `a == b` are not captured. | `default_grammar.hpp:300` |
| **D16** | In the lowerer, map unary `!` to `not` (`UnaryExpr` branch near `:1091`). | `ast_lowerer.hpp` (UnaryExpr lowering) |
| **D18** | No change; recorded as `ACCEPTED-D18`. | |
| **D21** | No change; pinned by probes. Verify D5 and D2 keep `(a=1)=>a`, `a if c else b if d else e`, `{a+1: 2}`, enum without commas. | |
| **D23** | `~` as `UnaryExpr` op `~` in `SlotUnaryOp`, but only when not followed by `{` (frozen set). Smart-cast `~int(x)` is not implemented by legacy either (it fails at runtime), so skip it. | `default_grammar.hpp:458` |
| **D24** | `DecoratedLoopStmt <- SlotDecorators LoopStmt`, with optional `(max_iterations = N)` or bare `N` after `@safe_loop`. The lowerer sets `LoopStmt.safeLoop/maxIterations` (legacy: `parser.cpp:2176`). Add to Statement order before `LoopStmt`. Brace/indent: `LoopStmt` already uses `BlockStart/End`, so no override. | `default_grammar.hpp:150-165,190-193`; `ast_lowerer.hpp` (decorated branch) |
| **D25** | `DecoratorItem <- '@' < Identifier / KW_IMMUTABLE >` (works with a renamed `immutable`). | `default_grammar.hpp:193` |
| **D26** | Done together with D6. | |
| **D27** | `shell(...)` options: accept `name = value` as well as `name: value` (`SlotArgName _ ('=' / ':') _ SlotValue` inside `ShellBlock` args only). | `default_grammar.hpp:533` |
| **D28** | `FromDirBringStmt` for `from "dir" bring …`. | `default_grammar.hpp:246` |
| **D30** | Lowerer validation: reject a rest element that is not last, or more than one rest. | `ast_lowerer.hpp:~1560` |

Verify:

```
build/parser_diff_test
for f in demo.xel string_utils.xel; do build/xell --no-cache --peg Extensions/examples/$f; done
build/xell --no-cache --peg Test_suit/tests/golden/regression/break_nested.bug/good_nested.xell
```

### Phase 3: lexical and escape parity (D8, D9, D10, D29, D32, D19)

| Id | Change | Target |
|---|---|---|
| **D8** | Add before the decimal rules: `HexLiteral [0][xX][0-9a-fA-F_]+`, `OctLiteral`, `BinLiteral`; `_` separators in decimal digits; `[eE][+-]?[0-9_]+` exponents for float and imaginary (`1e3i`). Lowerer converts (strip `_`, base prefixes). Order: Imaginary, Float, then Int. Reject leading-zero decimals (D29) with the legacy message. | `default_grammar.hpp:564-566`; `ast_lowerer.hpp:1016-1033` |
| **D9** | Port the escape switch of `lexer.cpp:515-560`: `\a \b \f \v \x?? \u???? \U????????`, plus UTF-8 encoding (`lexer.cpp:479-497`). Apply to string and bytes literals (`\x00` stays a raw byte in bytes). Keep behaviour of unknown escapes identical to legacy (verify with probe `esc_unknown`). | `ast_lowerer.hpp:196-215` |
| **D10** | Quote-aware `ShellBraces`: `'"' (!'"' ('\\' . / .))* '"' / "'" … "'" / '{' … '}' / ![{}"']`. Follow `lexer.cpp:714-791` for escapes. | `default_grammar.hpp:534-535` |
| **D29** | Catch `std::out_of_range` / `std::invalid_argument` around `stoll`/`stod` and rethrow `ParseError("Integer literal out of 64-bit range: '…'", line)` (legacy wording); same for floats. | `ast_lowerer.hpp:913,956,1018-1033` |
| **D32** | In f-string scanning, `\{` and `\}` produce literal braces. | `ast_lowerer.hpp:~230-270` |
| **D19** | Preserve the leading space of `$ cmd` text or normalize both frontends; low priority, behaviour-neutral. | `default_grammar.hpp:537` |

Verify:

```
build/parser_diff_test
build/xell --no-cache --peg test/peg_probes/runtime/esc.xell        # AB / 1 / 2 / smiley
build/xell --no-cache --peg test/peg_probes/runtime/shellbrace.xell
printf 'x = 99999999999999999999\n' > /tmp/t.xell && build/xell --peg /tmp/t.xell   # ParseError, not 'Fatal error: stoll'
```

### Final gate (after Phase 3)

1. `ctest --test-dir build` is green with `known_drifts.txt` containing only `ACCEPTED-*` and `LEGACY_ERR` entries.
2. `XELL_TEST_FRONTEND=peg ctest` is green for all migrated unit tests.
3. Golden suite (refreshed) passes under both wrappers.
4. ASan/UBSan build: `parser_diff_test` over the whole corpus, to catch packrat / left-recursion regressions.
5. Only then consider switching the default frontend. The IR cache key already includes the grammar text (`frontend_compiler.hpp`), so changed grammars invalidate caches automatically.

## 5. Risks

- D2 changes global whitespace handling. Every `.xesy` that overrides expression rules, or relies on `_` before `+`/`-`, needs a probe (`tmp/*.xesy` and `stdlib/dialect_template.xesy` are not yet exercised).
- Keyword-operator and `is not` handling depends on how `ast_name` tags propagate in peglib. Confirm with a dump before relying on `hasSlotTag`.
- Left-recursive rules plus packrat can behave differently once operator slots are not whitespace-prefixed. Run the 460-probe suite after each edit, not only at phase end.
- Probes `lambda_*`, `bracket_nl_*` and the dialect probes are specified here but not yet written; they are the first Phase 0 task.

Awaiting your approval, and answers to the four decisions in section 3, before touching `src/`.

## 6. Progress (Phases 0–3 executed)

All work is in `src/peg_frontend/`, plus the approved data-structure changes for
D26 (`MapEntry::keyExpr` in `src/parser/ast.hpp`, IR schema v3 in
`src/ir/module_ir.hpp`) and `not belong` / evaluated destructuring keys in
`src/interpreter/interpreter.cpp`. `src/parser/` logic is untouched.

### Differential gate (`build/parser_diff_test`)

| | Phase 0 baseline | After Phase 3 |
|---|---|---|
| SAME | 365 | 484 |
| DIFF | 50 | 30 |
| PEG_ERR | 93 | 1 |
| LEGACY_ERR | 34 | 27 |
| RT_SAME / RT_DIFF | 7 / 20 | 22 / 5 |
| DIALECT_SAME / DIALECT_ERR | 7 / 18 | 25 / 0 |
| PEG_OK / PEG_EXPECT_FAIL | 1 / 19 | 18 / 2 |
| known_drifts.txt entries | 234 | 65 (0 mismatches) |

Intentional differences carry an id in `known_drifts.txt`: `ACCEPTED-D3`,
`ACCEPTED-D12`, `ACCEPTED-D13`, `ACCEPTED-D17`, `ACCEPTED-D21`, `ACCEPTED-D22`,
`ACCEPTED-D26`, `ACCEPTED-D31`, `ACCEPTED-CALL-NL`, `ACCEPTED-PARENLESS`,
`ACCEPTED-D20-MSG`. Untagged `DIFF`/`LEGACY_ERR` entries are fuzzer/corpus
files where only legacy fails or where lines differ on multi-line nodes.

### Unit tests (passed / total, legacy vs `XELL_TEST_FRONTEND=peg`)

| Test | Legacy | PEG baseline | PEG now |
|---|---|---|---|
| abstract | 12/12 | 0/12 | 12/12 |
| property | 13/13 | 0/13 | 13/13 |
| struct | 69/69 | 60/69 | 69/69 |
| decorator | 18/18 | 14/18 | 18/18 |
| class | 41/45 | 38/45 | 41/45 |
| kwargs | 16/16 | 15/16 | 16/16 |
| expr_loop | 45/45 | 18/45 | 44/45 |
| interpreter | 511/519 | crash | 484/519 (before the bind/belong-none fix) |
| casting_overload | 79/79 | 62/79 | 70/79 |
| magic | 38/38 | 29/38 | 33/38 |
| builtin | 174/175 | 163/175 | 168/175 |
| module | 111/111 | 108/111 | 110/111 |

Legacy results are unchanged in every suite.

### Additions found during execution (not in D1–D32)

- `in` / `not in` (and `!` spellings of `is not` / `not in`) were missing from the PEG grammar.
- incase values are and-level expressions separated by `or` (legacy `parseLogicalAnd`).
- incase *expression* results stop at `is` / `belong` (legacy `stopAtInCaseIs_`): generated `*_I` rule copies.
- `~Name(args)` smart cast (legacy) vs `~x` bitwise NOT (D23).
- abstract method signatures `fn area(self) ;`.
- loop *expression* bodies stop at a statement-level `give` (default value).
- `belong` / `bind` clauses lowered the keyword into the type / bound name; `belong none`.
- empty tuple `()`; lambda/`get`/`set` property accessors named `__get_p` / `__set_p` and merged per name.

### Architecture requirements

1. `peg_error_mapper.hpp` is wired into `XellPegEngine::parse`; lexical diagnostics are raised as
   `LexerError`, structural ones use the legacy wording (`Expected ';' to close if statement`,
   `Expected ';' to end property body`, `Expression-mode if requires an 'else' branch`, missing
   catch/finally for D13). No error rules were added to the grammar.
2. Spans: `AstLowerer::setSourceText` gives exact end line/column for multi-line nodes.
   `XellPegEngine::collectKeywordSpans` returns every keyword as a byte range of the *original*
   source (indent-layout markers mapped out) and `XellPegEngine::convertKeywords` rewrites only
   those ranges; `peg_pipeline_test` checks that convert + revert is byte-identical with comments,
   block comments, blank lines and strings in place. Block-layout conversion (`: ;` ↔ braces ↔
   indentation) is not part of this.

### Open items: decisions applied

1. **Map keys (Python rule, kept).** `{"name": 1}` is a string key; `{name: 1}` evaluates `name`
   (any hashable value: frozen set `~{...}`, `__hash__` instance, ...). Map destructuring uses the
   same rule. Tests moved to quoted keys; legacy `[expr]:` computed-key tests run through a
   `computedKeys()` helper under PEG; a PEG-only test pins variable / frozen-set keys and
   destructuring. Corpus scripts already used quoted keys.
2. **Same-line `(` for calls.** `Postfix_Call` uses `~OpWs '('` (HS at statement level), so
   `await 4⏎(1 <= 2)` is two statements; arguments may span lines (`hola(⏎ 2⏎)`). Inside brackets
   the generated `_B` copy still allows `f(x⏎(y))` (legacy). `ACCEPTED-CALL-NL` is gone.
3. **Statement separation.** Two statements of one body on the same line need `.` or a block end
   (`;`, `}`, DEDENT) between them, else `ParseError: Expected a newline or '.' between statements
   on the same line` (plus `(a call needs parentheses: 'print(...)')` for `print "x"`).
   `PegErrorMapper::checkStatementSeparation` runs on the successful tree, so no grammar change.
   Class/struct *member* lists keep the legacy one-line form `struct P : x = 0 y = 0 ;`.
   New tag `ACCEPTED-STMT-SEP` (16 probes, among them the retired word operators `a lt b`).
4. **Unit-test parity.** See the table below. Grammar additions: legacy `Type(name)` parameters,
   `name of obj` member access, access sections that do not nest (`private:` ... `public:`),
   "too many aliases" check, `else`-expected detection via literals. Runtime: `struct` static
   fields and static methods, `LambdaExpr::defaults` (IR schema v4). Stale tests fixed:
   `; elif` / `; else` / `; finally` (one `;` closes the chain, both frontends failed them) and
   `x is Class` type checks (runtime `is` is value equality; now `belong`).
5. **Full dialect `convert` / `revert`.** `XellPegEngine::convertDialect(src, from, to)`
   (`dialect_converter.hpp`) rewrites keywords, operators (new `[Operators]` section, generated
   `OP_*` rules, lowered to canonical symbols) and block layout between `: ;`, braces and
   indentation (if/try chains share one `;` in the xell layout; one-line blocks are split for the
   indent layout; empty blocks cannot become indent blocks). f-string `{...}` and shell `@{...}`
   interpolations are converted too. The result is re-parsed with the target dialect and must
   give the same canonical token stream. CLI: `xell --convert <file> [map.xesy]`,
   `xell --revert <file> <map.xesy>`. The indent layout also gained `private:` sections.
   Round trips through braces are byte-identical; through indentation they are byte-identical
   for multi-line blocks (one-line blocks come back expanded).
   Empty blocks: converting to indentation writes an indented `none`; converting back keeps it.
   `none` alone is a no-op member of class / struct / interface / mixin bodies in every layout
   (PEG only; the legacy parser is not changed). The structure check treats a block holding only
   `none` as empty. Custom block words: `[Meta] block_start` / `block_end` (xell layout,
   shared chain closer, reserved like keywords, validated). Conversion refuses dialects whose
   `[PEG]` redefines `BlockStart` / `BlockEnd` or a rule that uses them.

Remaining: `rb"..."` / `rf"..."` prefixes are rejected by both frontends (message differs).
