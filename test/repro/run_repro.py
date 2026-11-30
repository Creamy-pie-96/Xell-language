#!/usr/bin/env python3
"""Repro & regression test runner for Xell bug report."""

import os
import shutil
import subprocess
import sys
import tempfile
from dataclasses import dataclass
from typing import Callable, Optional


@dataclass
class TestCase:
    name: str
    code: Optional[str] = None
    setup: Optional[Callable[[str], str]] = None  # returns main .xel path
    env_override: Optional[dict] = None
    expect_exit: Optional[int] = 0
    expect_stdout: Optional[str] = None
    expect_stdout_contains: Optional[list] = None
    expect_stderr_contains: Optional[list] = None
    expect_stderr_not_contains: Optional[list] = None
    timeout: float = 3.0
    tsan: bool = False


def make_b27_circular_module(tmp: str) -> str:
    a = os.path.join(tmp, "a.xel")
    b = os.path.join(tmp, "b.xel")
    with open(a, "w") as f:
        f.write('print("exec_a")\nbring mod_b\nmodule mod_a :\n    export x = 1\n;\n')
    with open(b, "w") as f:
        f.write('module mod_b :\n    export y = 2\n;\nbring mod_a\n')
    return a


def make_b29_shell_path(tmp: str) -> str:
    d1 = os.path.join(tmp, "p1")
    os.makedirs(os.path.join(d1, "echo"), exist_ok=True)
    main = os.path.join(tmp, "main.xel")
    with open(main, "w") as f:
        f.write(
            f'res = shell->capture(env: {{PATH: "{d1}:/bin:/usr/bin"}}) {{\n'
            '    echo hello\n'
            '}\n'
            'print(res->stdout)\n'
        )
    return main


def make_b32_export_module(tmp: str) -> str:
    m = os.path.join(tmp, "math_mod.xel")
    main = os.path.join(tmp, "main.xel")
    with open(m, "w") as f:
        f.write('export module math_mod :\n    export fn add(a, b): give a + b ;\n;\n')
    with open(main, "w") as f:
        f.write('bring math_mod\nprint(math_mod->add(2, 3))\n')
    return main


def make_b24_circular_file(tmp: str) -> str:
    a = os.path.join(tmp, "a.xel")
    b = os.path.join(tmp, "b.xel")
    with open(a, "w") as f:
        f.write('print("exec_a")\nbring * from "b.xel"\n')
    with open(b, "w") as f:
        f.write('bring * from "a.xel"\n')
    return a


def make_s2_9_diamond(tmp: str) -> str:
    with open(os.path.join(tmp, "shared.xel"), "w") as f:
        f.write("export module shared :\n    export count = 1\n;\n")
    with open(os.path.join(tmp, "mod_a.xel"), "w") as f:
        f.write("bring shared\nexport module mod_a :\n    export fn get_a(): give shared->count ;\n;\n")
    main = os.path.join(tmp, "main.xel")
    with open(main, "w") as f:
        f.write("bring mod_a\nbring shared\nprint(mod_a->get_a(), shared->count)\n")
    return main


def make_s2_10_cross_circular(tmp: str) -> str:
    a = os.path.join(tmp, "file_a.xel")
    b = os.path.join(tmp, "file_b.xel")
    with open(a, "w") as f:
        f.write('bring * from "file_b.xel"\nmodule mod_a : export v = 1 ;\n')
    with open(b, "w") as f:
        f.write("bring mod_a\n")
    return a


TESTS = [
    TestCase(
        name="b01_dangling_closure_env",
        code="""
fn make_fn():
    fn inner():
        a, b = [1, 2]
        give a
    ;
    give inner
;
f = make_fn()
print(f())
""",
        expect_exit=0,
        expect_stdout="1\n",
    ),
    TestCase(
        name="b01b_local_class_closure",
        code="""
fn make_cls():
    class Box:
        v = 42
        fn get(self):
            give self->v
        ;
    ;
    give Box()
;
b = make_cls()
print(b->get())
""",
        expect_exit=0,
        expect_stdout="42\n",
    ),
    TestCase(
        name="b02_current_interpreter_uaf",
        code="""
bring * of threading
fn worker():
    give 1
;
t = thread_spawn(worker)
thread_join(t)
class Key:
    x = 1
    fn __hash__(self):
        give self->x
    ;
;
k = ~Key()
s = {k}
print(len(s))
""",
        expect_exit=0,
        expect_stdout="1\n",
        tsan=True,
    ),
    TestCase(
        name="b03_generator_output_and_race",
        code="""
g = 0
fn gen():
    print("inside")
    g = g + 1
    yield 1
    g = g + 1
    yield 2
;
for x in gen():
    print(x)
;
print(g)
""",
        expect_exit=0,
        expect_stdout="inside\n1\n2\n2\n",
        tsan=True,
    ),
    TestCase(
        name="b04a_unchecked_cast_throw",
        code='throw {message: 123}\n',
        expect_exit=1,
        expect_stderr_contains=["123"],
    ),
    TestCase(
        name="b04b_unchecked_cast_and",
        code='m = {code: "OK"}\nx = m && 1\nprint(x)\n',
        expect_exit=0,
        expect_stdout="1\n",
    ),
    TestCase(
        name="b05a_raii_comp_env",
        code="""
try:
    x = [1 / 0 for i in [1]]
; catch e:
    y = 10
    print(y)
;
""",
        expect_exit=0,
        expect_stdout="10\n",
    ),
    TestCase(
        name="b05b_raii_method_access",
        code="""
class Vault:
    private:
        pin = 1234
    public:
        fn fail(self):
            throw "boom"
        ;
;
v = Vault()
try:
    v->fail()
; catch e:
    print("caught")
;
print(v->pin)
""",
        expect_exit=1,
        expect_stdout="caught\n",
        expect_stderr_contains=["AccessError"],
    ),
    TestCase(
        name="b06_track_infinite_loop",
        code="@track var(123)\n",
        expect_exit=1,
        expect_stderr_contains=["ParseError"],
        timeout=2.0,
    ),
    TestCase(
        name="b07_number_literals",
        code="print(1e5)\nprint(0x1E)\nprint(type(0x1E))\n",
        expect_exit=0,
        expect_stdout="100000\n30\nint\n",
    ),
    TestCase(
        name="b07b_leading_zero_number",
        code="print(08)\n",
        expect_exit=1,
        expect_stderr_contains=["Error"],
    ),
    TestCase(
        name="b08_toplevel_give",
        code="give 42\n",
        expect_exit=1,
        expect_stderr_contains=["Line 1", "RuntimeError"],
    ),
    TestCase(
        name="b09a_int64_div_min",
        code="x = -9223372036854775807 - 1\nprint(x / -1)\n",
        expect_exit=1,
        expect_stderr_contains=["OverflowError"],
    ),
    TestCase(
        name="b09b_int64_shift_64",
        code="print(1 << 64)\n",
        expect_exit=1,
        expect_stderr_contains=["Error"],
    ),
    TestCase(
        name="b10_snapshot_closures",
        code="""
count = 0
inc = () => :
    count = count + 1
;
inc()
print(count)
""",
        expect_exit=0,
        expect_stdout="1\n",
    ),
    TestCase(
        name="b11_module_truthy",
        code="""
module m:
    x = 1
;
if m:
    print("truthy")
else:
    print("falsy")
;
""",
        expect_exit=0,
        expect_stdout="truthy\n",
    ),
    TestCase(
        name="b12_break_newline",
        code="""
for x in [1, 2, 3]:
    break
    print(x)
;
print("done")
""",
        expect_exit=0,
        expect_stdout="done\n",
    ),
    TestCase(
        name="b13_kwargs_method",
        code="""
class Calc:
    fn sub(self, a, b):
        give a - b
    ;
;
c = Calc()
print(c->sub(b=2, a=10))
""",
        expect_exit=0,
        expect_stdout="8\n",
    ),
    TestCase(
        name="b14_int64_cmp_precision",
        code="print(9007199254740992 == 9007199254740993)\nprint(9007199254740992 < 9007199254740993)\n",
        expect_exit=0,
        expect_stdout="false\ntrue\n",
    ),
    TestCase(
        name="b15_comp_var_scoping",
        code="x = 99\nys = [x * 2 for x in [1, 2, 3]]\nprint(x)\n",
        expect_exit=0,
        expect_stdout="99\n",
    ),
    TestCase(
        name="b16_unclosed_else",
        code='if false:\n    print("a")\n;\nelse:\n    print("b")\n',
        expect_exit=1,
        expect_stderr_contains=["ParseError"],
    ),
    TestCase(
        name="b17_call_computed_expr",
        code="fns = [x => x + 1]\nprint(fns[0](5))\n",
        expect_exit=0,
        expect_stdout="6\n",
    ),
    TestCase(
        name="b18_in_vs_contains",
        code="fs = ~{1, 2, 3}\nprint(contains(fs, 2))\nprint(2 in fs)\n",
        expect_exit=0,
        expect_stdout="true\ntrue\n",
    ),
    TestCase(
        name="b19_map_comp_string_keys",
        code='m = {"k_{x}": x for x in [1, 2]}\nprint(m["k_1"], m["k_2"])\n',
        expect_exit=0,
        expect_stdout="1 2\n",
    ),
    TestCase(
        name="b20_access_control_destructuring",
        code="""
class Box:
    private:
        secret = 42
;
b = Box()
{secret} = b
print(secret)
""",
        expect_exit=1,
        expect_stderr_contains=["AccessError"],
    ),
    TestCase(
        name="b21_can_start_primary_fstring",
        code='x = 5\nprint f"val={x}"\n',
        expect_exit=0,
        expect_stdout="val=5\n",
    ),
    TestCase(
        name="b22_incase_expr_precedence",
        code="""
x = 5
r = incase x :
    bind v if v > 0 and v < 10 : v == 5
    else : false
;
print(r)
""",
        expect_exit=0,
        expect_stdout="true\n",
    ),
    TestCase(
        name="b23_frozenset_for",
        code="for x in ~{1, 2, 3}:\n    print(x)\n;\n",
        expect_exit=0,
        expect_stdout="1\n2\n3\n",
    ),
    TestCase(
        name="b24a_line0_immutability",
        code="immutable x = 1\nx++\n",
        expect_exit=1,
        expect_stderr_contains=["Line 2", "ImmutabilityError"],
    ),
    TestCase(
        name="b24b_circular_file_import",
        setup=make_b24_circular_file,
        expect_exit=1,
        expect_stdout="exec_a\n",
        expect_stderr_contains=["Circular", "a.xel"],
    ),
    TestCase(
        name="b25_fstring_escapes_triple",
        code='x = 42\nprint(f"line1\\nline2")\nprint(f"\\{x}")\nprint(f"""hello""")\n',
        expect_exit=0,
        expect_stdout="line1\nline2\n{x}\nhello\n",
    ),
    TestCase(
        name="b26_shell_adapter_nonposix",
        setup=lambda tmp: (
            (lambda p: (
                open(p, "w").write("#!/bin/sh\nexit 1\n"),
                os.chmod(p, 0o755),
            ))(os.path.join(tmp, "fish")),
            os.environ.__setitem__("_XELL_TEST_FISH", os.path.join(tmp, "fish")),
            open(os.path.join(tmp, "main.xel"), "w").write('name = "world"\nshell { echo @{name} }\n'),
            os.path.join(tmp, "main.xel"),
        )[-1],
        env_override={"SHELL": "USE_TMP_FISH"},
        expect_exit=0,
        expect_stdout="world\n",
    ),
    TestCase(
        name="b27_circular_module_import",
        setup=make_b27_circular_module,
        expect_exit=1,
        expect_stderr_contains=["Circular"],
    ),
    TestCase(
        name="b28_binary_octal_imaginary",
        code="print(0b101i)\nprint(0o77i)\n",
        expect_exit=0,
        expect_stdout="(0+5i)\n(0+63i)\n",
    ),
    TestCase(
        name="b29_shell_runner_path",
        setup=make_b29_shell_path,
        expect_exit=0,
        expect_stdout="hello\n\n",
    ),
    TestCase(
        name="b30_shell_runner_max_output_0",
        code='res = shell->capture(max_output: 0) {\n    echo "should exceed 0 bytes"\n}\nprint(res->stdout)\n',
        expect_exit=1,
        expect_stderr_contains=["output limit exceeded"],
    ),
    TestCase(
        name="b31a_lexer_trailing_dot",
        code="x = 1.\nprint(x)\n",
        expect_exit=1,
        expect_stderr_contains=["LexerError"],
    ),
    TestCase(
        name="b31b_lexer_unterminated_comment",
        code='--> unterminated comment\nprint("never runs")\n',
        expect_exit=1,
        expect_stderr_contains=["LexerError"],
    ),
    TestCase(
        name="b32_slow_path_export_module",
        setup=make_b32_export_module,
        expect_exit=0,
        expect_stdout="5\n",
    ),
    TestCase(
        name="b33_bytestring_escapes",
        code="b = b'a\\'b'\nprint(b == b\"a'b\")\n",
        expect_exit=0,
        expect_stdout="true\n",
    ),
    TestCase(
        name="b34_shell_interpolated_triple_quote",
        code='shell {\n    echo @{ """a } " b""" }\n}\n',
        expect_exit=0,
        expect_stdout='a } " b\n',
    ),
    # ---- Stress-test suite (Batch 1 + Batch 2 + Unverified fixes) ----
    TestCase(
        name="s1_1_closures_in_loop",
        code="""
fn make_counters():
    fns = []
    for i in [0, 1, 2]:
        x = i
        push(fns, () => :
            x = x + 1
            give x
        ;)
    ;
    give fns
;
cs = make_counters()
print(cs[0](), cs[0](), cs[1]())
""",
        expect_exit=0,
        expect_stdout="3 4 5\n",
    ),
    TestCase(
        name="s1_2_factory_destructuring",
        code="""
fn factory():
    fn inner():
        a, b = [10, 20]
        give a + b
    ;
    give inner
;
f = factory()
print(f())
""",
        expect_exit=0,
        expect_stdout="30\n",
    ),
    TestCase(
        name="s1_3_comp_try_catch",
        code="""
x = "outer"
try:
    res = [10 / i for i in [2, 0, 1]]
; catch e:
    print(e->type, x)
    y = 42
    print(y)
;
""",
        expect_exit=0,
        expect_stdout="DivisionByZero outer\n42\n",
    ),
    TestCase(
        name="s1_4_nested_break_expr_loop",
        code="""
found = for i in [1, 2, 3]:
    for j in [10, 20, 30]:
        if j == 20:
            break
        ;
        if i == 2:
            break i * 100 + j
        ;
    ;
    if i == 3:
        break 999
    ;
;
print(found)
""",
        expect_exit=1,
        expect_stderr_contains=["RuntimeError", "statement-mode for loop"],
    ),
    TestCase(
        name="s1_5_private_after_throw",
        code="""
class Vault:
    private:
        pin = 1234
    public:
        fn fail(self):
            throw "boom"
        ;
;
v = Vault()
try:
    v->fail()
; catch e:
    print("caught")
;
print(v->pin)
""",
        expect_exit=1,
        expect_stdout="caught\n",
        expect_stderr_contains=["AccessError"],
    ),
    TestCase(
        name="s1_6_numeric_edge_cases",
        code="""
print(1e5, 0x1E)
print(9007199254740992 == 9007199254740993)
try:
    print(1 << 64)
; catch e:
    print(e->type)
;
big = -9223372036854775807 - 1
try:
    print(big / -1)
; catch e:
    print(e->type)
;
""",
        expect_exit=0,
        expect_stdout="100000 30\nfalse\nValueError\nOverflowError\n",
    ),
    TestCase(
        name="s1_7_break_then_give",
        code="""
for x in [1, 2]:
    break
    print("unreachable")
;
give 123
""",
        expect_exit=1,
        expect_stdout="",
        expect_stderr_contains=["RuntimeError"],
    ),
    TestCase(
        name="s1_8_mutual_recursion_recovery",
        code="""
fn a(n):
    if n == 0: give 0 ;
    give b(n - 1)
;
fn b(n):
    if n == 0: give 0 ;
    give a(n - 1)
;
try:
    a(2000)
; catch e is RecursionError:
    print(e->type, len(e->traceback) > 0)
;
print(a(5))
""",
        expect_exit=0,
        expect_stdout="RecursionError true\n0\n",
        timeout=5.0,
    ),
    TestCase(
        name="s1_9_thread_and_hash",
        code="""
bring * of threading
fn noop(): give 1 ;
t = thread_spawn(noop)
thread_join(t)
class Pt:
    x = 1
    fn __hash__(self): give self->x ;
;
s = {~Pt()}
print(len(s))
""",
        expect_exit=0,
        expect_stdout="1\n",
        tsan=True,
    ),
    TestCase(
        name="s2_1_fstring_escapes",
        code='x = 10\nprint(f"a\\nb\\tc")\nprint(f"\\{x} = {x}")\nprint(f"""hello {x}""")\n',
        expect_exit=0,
        expect_stdout="a\nb\tc\n{x} = 10\nhello 10\n",
    ),
    TestCase(
        name="s2_2_imaginary_bases",
        code="print(2i, 3.5i, 0x10i, 0b101i, 0o10i)\n",
        expect_exit=0,
        expect_stdout="(0+2i) (0+3.5i) (0+16i) (0+5i) (0+8i)\n",
    ),
    TestCase(
        name="s2_3_underscores_and_sci",
        code="print(1_000_000, 0xFF_FF, 0b1010_0101, 1E-3)\n",
        expect_exit=0,
        expect_stdout="1000000 65535 165 0.001\n",
    ),
    TestCase(
        name="s2_4_multiline_comment",
        code='--> outer comment\nx = 1\nstill in comment <--\nprint("after comment")\n',
        expect_exit=0,
        expect_stdout="after comment\n",
    ),
    TestCase(
        name="s2_5_bytestring_parity",
        code='b1 = b\'it\\\'s\\r\\n\\x00\\xff\'\nb2 = b"it\'s\\r\\n\\x00\\xff"\nprint(b1 == b2)\n',
        expect_exit=0,
        expect_stdout="true\n",
    ),
    TestCase(
        name="s2_6_shell_nonposix_and_env",
        code='msg = "hello world"\nres = shell->capture(env: {CUSTOM_VAR: "ok"}) {\n    printf "%s %s" @{msg} "$CUSTOM_VAR"\n}\nprint(res->stdout)\n',
        env_override={"SHELL": "/bin/csh"},
        expect_exit=0,
        expect_stdout="hello world ok\n",
    ),
    TestCase(
        name="s2_7_shell_max_output_0",
        code='try:\n    shell->capture(max_output: 0) {\n        echo "x"\n    }\n; catch e is ProcessError:\n    print("caught limit:", e->type)\n;\n',
        expect_exit=0,
        expect_stdout="caught limit: ProcessError\n",
    ),
    TestCase(
        name="s2_8_shell_tricky_interp",
        code='items = ["a b", "c\\"d", "e$f"]\nm = {k: "val}"}\nres = shell->capture {\n    printf "[%s]" @{items} @{m["k"]}\n}\nprint(res->stdout)\n',
        expect_exit=0,
        expect_stdout='[a b][c"d][e$f][val}]\n',
    ),
    TestCase(
        name="s2_9_diamond_export_module",
        setup=make_s2_9_diamond,
        expect_exit=0,
        expect_stdout="1 1\n",
    ),
    TestCase(
        name="s2_10_cross_style_circular",
        setup=make_s2_10_cross_circular,
        expect_exit=1,
        expect_stderr_contains=["Circular"],
    ),
    TestCase(
        name="u1_int_float_hash_consistency",
        code='m = {[1]: "a"}\nprint(m[1.0])\ns = {1, 1.0}\nprint(len(s))\n',
        expect_exit=0,
        expect_stdout="a\n1\n",
    ),
    TestCase(
        name="u2_apply_format_spec",
        code='print(f"{42:05d}", f"{3.14159:.2f}", f"{\'hello\':.3s}")\n',
        expect_exit=0,
        expect_stdout="00042 3.14 hel\n",
    ),
]


def run_one(xell_bin: str, tc: TestCase) -> tuple[bool, str]:
    tmp = tempfile.mkdtemp(prefix=f"xell_repro_{tc.name}_")
    try:
        if tc.setup is not None:
            xel_path = tc.setup(tmp)
        else:
            xel_path = os.path.join(tmp, "test.xel")
            with open(xel_path, "w") as f:
                f.write(tc.code or "")
        env = os.environ.copy()
        if tc.env_override:
            for k, v in tc.env_override.items():
                env[k] = os.path.join(tmp, "fish") if v == "USE_TMP_FISH" else v
        try:
            proc = subprocess.run(
                [xell_bin, xel_path],
                capture_output=True,
                text=True,
                timeout=tc.timeout,
                env=env,
                cwd=tmp,
            )
        except subprocess.TimeoutExpired:
            return False, f"TIMEOUT after {tc.timeout}s"

        errs = []
        if tc.expect_exit is not None and proc.returncode != tc.expect_exit:
            errs.append(f"exit={proc.returncode} (expected {tc.expect_exit})")
        if tc.expect_stdout is not None and proc.stdout != tc.expect_stdout:
            errs.append(f"stdout={proc.stdout!r} (expected {tc.expect_stdout!r})")
        if tc.expect_stdout_contains:
            for s in tc.expect_stdout_contains:
                if s not in proc.stdout:
                    errs.append(f"stdout missing {s!r}; got {proc.stdout!r}")
        if tc.expect_stderr_contains:
            for s in tc.expect_stderr_contains:
                if s not in proc.stderr:
                    errs.append(f"stderr missing {s!r}; got {proc.stderr!r}")
        if tc.expect_stderr_not_contains:
            for s in tc.expect_stderr_not_contains:
                if s in proc.stderr:
                    errs.append(f"stderr unexpectedly had {s!r}")

        if errs:
            return False, "; ".join(errs) + (
                f" | stderr={proc.stderr.strip()[:200]!r}" if proc.stderr else ""
            )
        return True, "ok"
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def main():
    xell_bin = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "./build_asan/xell")
    tsan_bin = os.path.abspath(sys.argv[2]) if len(sys.argv) > 2 else None
    passed = 0
    failed = 0
    for tc in TESTS:
        ok, msg = run_one(xell_bin, tc)
        if ok and tc.tsan and tsan_bin:
            ok, msg = run_one(tsan_bin, tc)
        if ok:
            print(f"  PASS: {tc.name}")
            passed += 1
        else:
            print(f"  FAIL: {tc.name} -> {msg}")
            failed += 1
    print(f"\nRepro Summary: {passed} passed, {failed} failed (total {passed + failed})")
    sys.exit(0 if failed == 0 else 1)


if __name__ == "__main__":
    main()
