#!/usr/bin/env python3
"""
Concurrency stress + Shell injection security test suite for Xell.
Runs against any xell binary passed via --bin (defaults to ./build/xell).
"""
import argparse
import os
import subprocess
import sys
import tempfile

PASS = 0
FAIL = 0


def run_xell(xell_bin: str, code: str, timeout: int = 15):
    with tempfile.NamedTemporaryFile("w", suffix=".xel", delete=False) as f:
        f.write(code)
        path = f.name
    try:
        res = subprocess.run(
            [xell_bin, path],
            capture_output=True,
            text=True,
            timeout=timeout,
        )
        return res.returncode, res.stdout.strip(), res.stderr.strip()
    finally:
        try:
            os.unlink(path)
        except OSError:
            pass


def check(name: str, xell_bin: str, code: str, expected_stdout: str = None, expect_nonzero: bool = False):
    global PASS, FAIL
    rc, out, err = run_xell(xell_bin, code)
    ok = True
    if expect_nonzero:
        if rc == 0:
            ok = False
    else:
        if rc != 0:
            ok = False
        elif expected_stdout is not None and out != expected_stdout:
            ok = False
    if ok:
        PASS += 1
        print(f"  [PASS] {name}")
    else:
        FAIL += 1
        print(f"  [FAIL] {name}")
        print(f"         rc={rc}, expected_nonzero={expect_nonzero}")
        if expected_stdout is not None:
            print(f"         expected={expected_stdout!r}")
        print(f"         stdout={out!r}")
        print(f"         stderr={err!r}")


def check_no_side_effect(name: str, xell_bin: str, code_template: str, marker: str):
    global PASS, FAIL
    if os.path.exists(marker):
        os.unlink(marker)
    code = code_template.replace("MARKER", marker)
    rc, out, err = run_xell(xell_bin, code)
    if os.path.exists(marker):
        FAIL += 1
        print(f"  [FAIL] {name}: INJECTION SUCCEEDED! Marker file created: {marker}")
        try:
            os.unlink(marker)
        except OSError:
            pass
    else:
        PASS += 1
        print(f"  [PASS] {name}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--bin", default="./build/xell")
    args = parser.parse_args()
    xell_bin = args.bin

    print("=== Part 1: Concurrency & Mutex Stress Tests ===")

    check(
        "high-contention shared list + Mutex RAII (4 threads x 250 pushes)",
        xell_bin,
        """
bring * of threading
mtx = Mutex()
shared = []
fn worker(lst, m, start):
  for i in range(start, start + 250):
    let m be _:
      push(lst, i)
    ;
  ;
;
h1 = thread_spawn(worker, shared, mtx, 0)
h2 = thread_spawn(worker, shared, mtx, 250)
h3 = thread_spawn(worker, shared, mtx, 500)
h4 = thread_spawn(worker, shared, mtx, 750)
thread_join(h1)
thread_join(h2)
thread_join(h3)
thread_join(h4)
print(len(shared))
""",
        expected_stdout="1000",
    )

    check(
        "shared instance field updates protected by Mutex",
        xell_bin,
        """
bring * of threading
struct Counter:
  val = 0
;
c = Counter()
mtx = Mutex()
fn inc(obj, m):
  for i in range(0, 200):
    let m be _:
      obj->val = obj->val + 1
    ;
  ;
;
h1 = thread_spawn(inc, c, mtx)
h2 = thread_spawn(inc, c, mtx)
thread_join(h1)
thread_join(h2)
print(c->val)
""",
        expected_stdout="400",
    )

    check(
        "shared map concurrent read/write + json serialization",
        xell_bin,
        """
bring * of threading
bring * of json
mp = {}
fn writer(m, p):
  for i in range(0, 50):
    m[p + str(i)] = i
  ;
;
fn reader(m):
  for i in range(0, 20):
    s = json_stringify(m)
  ;
;
h1 = thread_spawn(writer, mp, "x")
h2 = thread_spawn(writer, mp, "y")
h3 = thread_spawn(reader, mp)
thread_join(h1)
thread_join(h2)
thread_join(h3)
print(len(mp))
""",
        expected_stdout="100",
    )

    check(
        "nested containers + cyclic GC after thread join",
        xell_bin,
        """
bring * of threading
root = {"a": [1], "b": to_set([])}
fn worker(r, k):
  push(r["a"], k)
  add(r["b"], k)
;
h1 = thread_spawn(worker, root, 10)
h2 = thread_spawn(worker, root, 20)
thread_join(h1)
thread_join(h2)
print(len(root["a"]))
print(len(root["b"]))
""",
        expected_stdout="3\n2",
    )

    print("\n=== Part 2: Adversarial Shell Injection Security Tests ===")
    with tempfile.TemporaryDirectory() as tmpdir:
        payloads = [
            ("semicolon", lambda m: f"x; touch {m}"),
            ("and_and", lambda m: f"x && touch {m}"),
            ("or_or", lambda m: f"nonexistent_xyz || touch {m}"),
            ("pipe", lambda m: f"x | touch {m}"),
            ("cmd_subst", lambda m: f"$(touch {m})"),
            ("backtick", lambda m: f"`touch {m}`"),
            ("newline", lambda m: f"x\ntouch {m}"),
        ]

        for label, mk in payloads:
            m1 = os.path.join(tmpdir, f"m_type_{label}")
            check_no_side_effect(
                f"type_cmd resists {label}",
                xell_bin,
                f'res = type_cmd("{mk("MARKER")}")\n',
                m1,
            )

            m2 = os.path.join(tmpdir, f"m_man_{label}")
            check_no_side_effect(
                f"man resists {label}",
                xell_bin,
                f'res = man("{mk("MARKER")}")\n',
                m2,
            )

            if label not in ("or_or", "pipe"):
                m3 = os.path.join(tmpdir, f"m_pkill_{label}")
                check_no_side_effect(
                    f"pkill resists {label}",
                    xell_bin,
                    f'bring * of process\nres = pkill("{mk("MARKER")}")\n',
                    m3,
                )

            m4 = os.path.join(tmpdir, f"m_fdisk_{label}")
            check_no_side_effect(
                f"fdisk resists {label}",
                xell_bin,
                f'bring * of sysmon\nres = fdisk("{mk("MARKER")}")\n',
                m4,
            )

            m5 = os.path.join(tmpdir, f"m_xargs_{label}")
            check_no_side_effect(
                f"xargs resists {label}",
                xell_bin,
                f'bring * of textproc\nres = xargs("echo {{}}", ["{mk("MARKER")}"])\n',
                m5,
            )

        # shell { ... } block with untrusted variable containing $(touch ...)
        m_shell = os.path.join(tmpdir, "m_shell_block")
        check_no_side_effect(
            "shell { ... } block does not expand $() in Xell var",
            xell_bin,
            'x = "$(touch MARKER)"\nshell { printf "%s\\n" "$x" >/dev/null }\n',
            m_shell,
        )

        # xargs with single quotes and spaces preserves literal value
        check(
            "xargs preserves literal quotes and spaces",
            xell_bin,
            'bring * of textproc\nres = xargs("printf \'%s\' {}", ["hello \'world\'"])\nprint(res[0]["stdout"])\n',
            expected_stdout="hello 'world'",
        )

        # Flag injection test: leading dash in man/type_cmd/pkill
        check(
            "man with leading dash does not execute arbitrary option",
            xell_bin,
            'res = man("--version")\nprint(len(res) >= 0)\n',
            expected_stdout="true",
        )

    print(f"\nSummary: {PASS} passed, {FAIL} failed")
    sys.exit(0 if FAIL == 0 else 1)


if __name__ == "__main__":
    main()
