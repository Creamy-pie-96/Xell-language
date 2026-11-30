#!/usr/bin/env python3
"""
Repro and regression test suite for the Xell compiler/interpreter bug-hunting audit.
Tests every bug from the report + the 10 stress-test programs.
"""
import subprocess
import sys
import os
import tempfile
import json

XELL = sys.argv[1] if len(sys.argv) > 1 else "./build_asan/xell"
XELL_TSAN = sys.argv[2] if len(sys.argv) > 2 else None

passed = 0
failed = 0
results = []

def run_xell(code, bin_path=None, timeout=5, args=None, stdin_data=None):
    exe = bin_path or XELL
    cmd = [exe, "-e", code]
    if args:
        cmd = [exe] + args
    try:
        p = subprocess.run(
            cmd,
            input=stdin_data,
            capture_output=True,
            text=True,
            timeout=timeout,
        )
        return p.returncode, p.stdout, p.stderr, False
    except subprocess.TimeoutExpired:
        return -1, "", "TIMEOUT", True

def check(name, fn):
    global passed, failed
    ok, detail = fn()
    status = "PASS" if ok else "FAIL"
    if ok:
        passed += 1
    else:
        failed += 1
    results.append((name, status, detail))
    print(f"  [{status}] {name}" + (f" -- {detail}" if detail and not ok else ""))

# ---------------------------------------------------------------------------
# 1. Critical: Unchecked asNumber() / asString() type confusion
# ---------------------------------------------------------------------------
def test_bytes_slice_type_check():
    code = '''
try :
    bytes_slice(b"hello", "bad")
;
catch e :
    print("CAUGHT")
;
'''
    rc, out, err, to = run_xell(code)
    return (not to and rc == 0 and "CAUGHT" in out), f"rc={rc} out={out!r} err={err!r}"

def test_http_header_non_string():
    code = '''
bring * of net
m = {}
set(m, 1, 2)
try :
    http_get("http://127.0.0.1:1", m)
;
catch e :
    print("CAUGHT")
;
'''
    rc, out, err, to = run_xell(code)
    return (not to and rc == 0 and "CAUGHT" in out), f"rc={rc} out={out!r} err={err!r}"

def test_csv_write_non_string_key():
    with tempfile.TemporaryDirectory() as d:
        p = os.path.join(d, "out.csv")
        code = f'''
bring * of json
m = {{}}
set(m, 1, "a")
try :
    csv_write("{p}", [m])
;
catch e :
    print("CAUGHT")
;
'''
        rc, out, err, to = run_xell(code)
        return (not to and rc == 0 and "CAUGHT" in out), f"rc={rc} out={out!r} err={err!r}"

def test_avg_min_max_complex():
    code1 = '''
try :
    avg([complex(1, 2)])
;
catch e :
    print("CAUGHT")
;
'''
    rc, out, err, to = run_xell(code1)
    if to or rc != 0 or "CAUGHT" not in out:
        return False, f"avg rc={rc} out={out!r} err={err!r}"
    code2 = '''
try :
    min([complex(1, 2), complex(3, 4)])
;
catch e :
    print("CAUGHT")
;
'''
    rc2, out2, err2, to2 = run_xell(code2)
    return (not to2 and rc2 == 0 and "CAUGHT" in out2), f"min rc={rc2} out={out2!r} err={err2!r}"

# ---------------------------------------------------------------------------
# 2. Critical: Pipe deadlock in os::run_capture()
# ---------------------------------------------------------------------------
def test_run_capture_stderr_deadlock():
    code = 'res = run_capture("python3 -c \'import sys; sys.stderr.write(\\"E\\"*131072); sys.stdout.write(\\"O\\"*10)\'")\nprint(len(res["stderr"]), res["stdout"])'
    rc, out, err, to = run_xell(code, timeout=4)
    return (not to and rc == 0 and "131072 OOOOOOOOOO" in out), f"to={to} rc={rc} out={out!r} err={err!r}"

# ---------------------------------------------------------------------------
# 3. High: Infinite loop in cut() and awk() on empty delimiter
# ---------------------------------------------------------------------------
def test_cut_empty_delim():
    with tempfile.TemporaryDirectory() as d:
        f = os.path.join(d, "t.txt")
        with open(f, "w") as fp:
            fp.write("a,b,c\n")
        code = f'''
bring * of textproc
try :
    cut("{f}", "", [1])
;
catch e :
    print("CAUGHT")
;
'''
        rc, out, err, to = run_xell(code, timeout=3)
        return (not to and rc == 0 and "CAUGHT" in out), f"to={to} rc={rc} out={out!r} err={err!r}"

def test_awk_empty_delim():
    with tempfile.TemporaryDirectory() as d:
        f = os.path.join(d, "t.txt")
        with open(f, "w") as fp:
            fp.write("a b c\n")
        code = f'''
bring * of textproc
try :
    awk("$1", "{f}", "")
;
catch e :
    print("CAUGHT")
;
'''
        rc, out, err, to = run_xell(code, timeout=3)
        return (not to and rc == 0 and "CAUGHT" in out), f"to={to} rc={rc} out={out!r} err={err!r}"

# ---------------------------------------------------------------------------
# 4. High: Strict weak ordering violation in sort() / sort_desc()
# ---------------------------------------------------------------------------
def test_sort_mixed_types_swo():
    code = 'xs = [10, "2", 3, 10, "2", 3, 10, "2", 3, 10, "2", 3, 10, "2", 3, 10, "2", 3]\nsort(xs)\nprint(len(xs))'
    rc, out, err, to = run_xell(code)
    return (not to and rc == 0 and "18" in out), f"rc={rc} out={out!r} err={err!r}"

# ---------------------------------------------------------------------------
# 5. High: OOB vector iterator in patch()
# ---------------------------------------------------------------------------
def test_patch_nonpositive_line():
    with tempfile.TemporaryDirectory() as d:
        f = os.path.join(d, "a.txt")
        p = os.path.join(d, "p.diff")
        with open(f, "w") as fp: fp.write("line1\n")
        with open(p, "w") as fp: fp.write("+0: bad\n")
        rc, out, err, to = run_xell(f'bring * of textproc\npatch("{f}", "{p}")\nprint("OK")')
        return (not to and rc == 0 and "OK" in out), f"rc={rc} out={out!r} err={err!r}"

# ---------------------------------------------------------------------------
# 6. High: id() fabricates "root" groups from unused getgroups buffer
# ---------------------------------------------------------------------------
def test_id_groups_count():
    actual_groups = os.getgroups()
    code = 'bring * of process\ng = id()["groups"]\nprint(len(g))'
    rc, out, err, to = run_xell(code)
    if to or rc != 0:
        return False, f"rc={rc} err={err!r}"
    got_len = int(out.strip())
    return (got_len <= len(actual_groups) and got_len != 64), f"got_len={got_len}, os.getgroups() len={len(actual_groups)}"

# ---------------------------------------------------------------------------
# 7. High: Generator reference cycle leak (LSan / ASan)
# ---------------------------------------------------------------------------
def test_generator_cycle_leak():
    code = '''
fn mk() :
    g = none
    fn inner() :
        yield 1
        yield g
    ;
    g = inner()
    give g
;
x = mk()
x = none
print("DONE")
'''
    rc, out, err, to = run_xell(code)
    return (not to and rc == 0 and "DONE" in out and "LeakSanitizer" not in err), f"rc={rc} out={out!r} err={err!r}"

# ---------------------------------------------------------------------------
# 8. High: Uncaught std::regex_error in glob() and find()
# ---------------------------------------------------------------------------
def test_glob_regex_metachar():
    rc, out, err, to = run_xell('bring * of fs\nres = glob("[unclosed")\nprint(type(res))')
    return (not to and rc == 0 and "list" in out), f"rc={rc} out={out!r} err={err!r}"

# ---------------------------------------------------------------------------
# 9. High: Uncaught std::out_of_range in json_parse("1e99999")
# ---------------------------------------------------------------------------
def test_json_huge_exponent():
    code = '''
bring * of json
try :
    json_parse("1e99999")
;
catch e :
    print("CAUGHT")
;
'''
    rc, out, err, to = run_xell(code)
    return (not to and rc == 0 and "CAUGHT" in out), f"rc={rc} out={out!r} err={err!r}"

# ---------------------------------------------------------------------------
# 10. Medium: Math INT64_MIN UB, NaN/Inf to int64, int("123abc"), pow hang
# ---------------------------------------------------------------------------
def test_math_int64_min_and_int_str():
    code = '''
min_i = -9223372036854775807 - 1
_ = abs(min_i)
_ = gcd(min_i, 2)
_ = bin(min_i)
_ = hex(min_i)
try :
    _ = int("123abc")
    print("FAIL_STR")
;
catch e :
    print("CAUGHT_STR")
;
try :
    _ = int(1.0 / 0.0)
;
catch e :
    print("CAUGHT_INF")
;
'''
    rc, out, err, to = run_xell(code)
    return (not to and rc == 0 and "CAUGHT_STR" in out and "CAUGHT_INF" in out and "runtime error:" not in err), f"rc={rc} out={out!r} err={err!r}"

def test_pow_huge_exp_no_hang():
    rc, out, err, to = run_xell('print(pow(1, 10000000000))', timeout=2)
    return (not to and rc == 0 and out.strip() == "1"), f"to={to} rc={rc} out={out!r} err={err!r}"

# ---------------------------------------------------------------------------
# 11. Medium: replaceWords "\\" string bug
# ---------------------------------------------------------------------------
def test_dialect_escaped_backslash_quote():
    with tempfile.TemporaryDirectory() as d:
        xesy = os.path.join(d, "d.xesy")
        xel = os.path.join(d, "t.xel")
        with open(xesy, "w") as fp:
            json.dump({"print": "say"}, fp)
        with open(xel, "w") as fp:
            fp.write('@convert "d.xesy"\ns = "\\\\"\nsay("OK")\n')
        rc, out, err, to = run_xell("", args=[xel])
        return (not to and rc == 0 and "OK" in out), f"rc={rc} out={out!r} err={err!r}"

# ---------------------------------------------------------------------------
# 12. Medium: tr() infinite loop on \x7f
# ---------------------------------------------------------------------------
def test_tr_signed_char_127():
    with tempfile.TemporaryDirectory() as d:
        f = os.path.join(d, "tr_test.xel")
        with open(f, "wb") as fp:
            fp.write(b'bring * of textproc\nprint(tr("a-\x7f", "x", "abc"))\n')
        rc, out, err, to = run_xell("", args=[f], timeout=2)
        return (not to and rc == 0 and "xbc" in out), f"to={to} rc={rc} out={out!r} err={err!r}"

# ---------------------------------------------------------------------------
# 13. Medium: pad_start / pad_end truncating longer strings
# ---------------------------------------------------------------------------
def test_pad_start_end_no_truncate():
    rc, out, err, to = run_xell('print(pad_start("hello", 2, "0"), pad_end("hello", 2, "0"))')
    return (not to and rc == 0 and out.strip() == "hello hello"), f"rc={rc} out={out!r} err={err!r}"

# ---------------------------------------------------------------------------
# 14. Medium: hash_seed consistency & bytes support
# ---------------------------------------------------------------------------
def test_hash_seed_consistency_and_bytes():
    code = 'print(hash_seed(1, 42) == hash_seed(1.0, 42))\nprint(type(hash_seed(b"abc", 42)))'
    rc, out, err, to = run_xell(code)
    return (not to and rc == 0 and "true\nint" in out), f"rc={rc} out={out!r} err={err!r}"

# ---------------------------------------------------------------------------
# 15. Medium: runKernel() leaking previous cell stdout on error
# ---------------------------------------------------------------------------
def test_kernel_error_clears_stdout():
    reqs = (
        json.dumps({"action": "execute", "cell_id": "1", "code": 'print("stale"); 1 / 0'}) + "\n" +
        json.dumps({"action": "execute", "cell_id": "2", "code": 'x = 1'}) + "\n" +
        json.dumps({"action": "shutdown"}) + "\n"
    )
    rc, out, err, to = run_xell("", args=["--kernel"], stdin_data=reqs)
    if to or rc != 0:
        return False, f"rc={rc} err={err!r}"
    lines = [json.loads(l) for l in out.strip().splitlines() if l.strip()]
    cell2 = [m for m in lines if m.get("cell_id") == "2"]
    return (len(cell2) == 1 and cell2[0].get("stdout") == ""), f"cell2={cell2}"

# ---------------------------------------------------------------------------
# 16. Medium: TraceCollector JSON escaping for control chars (\b)
# ---------------------------------------------------------------------------
def test_trace_vars_control_char_json():
    with tempfile.TemporaryDirectory() as d:
        f = os.path.join(d, "tr.xel")
        with open(f, "w") as fp:
            fp.write('s = "\\b"\n')
        rc, out, err, to = run_xell("", args=["--trace-vars", f])
        if to or rc != 0:
            return False, f"rc={rc} err={err!r}"
        try:
            json.loads(out)
            return True, ""
        except Exception as e:
            return False, f"invalid JSON: {e} out={out!r}"

# ---------------------------------------------------------------------------
# 17. Low: TomlParser nested sibling tables [a.b.c] and [a.b.d]
# ---------------------------------------------------------------------------
def test_toml_nested_siblings():
    with tempfile.TemporaryDirectory() as d:
        f = os.path.join(d, "t.toml")
        with open(f, "w") as fp:
            fp.write("[a.b.c]\nx = 1\n[a.b.d]\ny = 2\n")
        rc, out, err, to = run_xell(f'bring * of json\nd = toml_read("{f}")\nprint(d["a"]["b"]["c"]["x"], d["a"]["b"]["d"]["y"])')
        return (not to and rc == 0 and out.strip() == "1 2"), f"rc={rc} out={out!r} err={err!r}"

# ---------------------------------------------------------------------------
# 18. Stress test: Concurrent thread_spawn calling now() and ls()
# ---------------------------------------------------------------------------
def test_concurrent_threads_now():
    code = '''
bring * of threading
bring * of datetime
fn worker() :
    for i in range(50) :
        _ = now()
        _ = ls(".")
    ;
;
t1 = thread_spawn(worker)
t2 = thread_spawn(worker)
thread_join(t1)
thread_join(t2)
print("OK")
'''
    exe = XELL_TSAN or XELL
    rc, out, err, to = run_xell(code, bin_path=exe, timeout=10)
    return (not to and rc == 0 and "OK" in out and "ThreadSanitizer" not in err), f"rc={rc} out={out!r} err={err!r}"


if __name__ == "__main__":
    print(f"Running audit repro suite with XELL={XELL}" + (f", TSan={XELL_TSAN}" if XELL_TSAN else ""))
    tests = [
        ("bytes_slice type check", test_bytes_slice_type_check),
        ("http_get header non-string key", test_http_header_non_string),
        ("csv_write non-string key", test_csv_write_non_string_key),
        ("avg/min complex type check", test_avg_min_max_complex),
        ("run_capture stderr pipe deadlock", test_run_capture_stderr_deadlock),
        ("cut empty delimiter infinite loop", test_cut_empty_delim),
        ("awk empty delimiter infinite loop", test_awk_empty_delim),
        ("sort mixed types SWO", test_sort_mixed_types_swo),
        ("patch non-positive line OOB", test_patch_nonpositive_line),
        ("id() getgroups count", test_id_groups_count),
        ("generator cycle leak", test_generator_cycle_leak),
        ("glob regex metachar", test_glob_regex_metachar),
        ("json_parse huge exponent", test_json_huge_exponent),
        ("math INT64_MIN & int('123abc')", test_math_int64_min_and_int_str),
        ("pow huge exponent no hang", test_pow_huge_exp_no_hang),
        ("dialect escaped backslash quote", test_dialect_escaped_backslash_quote),
        ("tr signed char 127", test_tr_signed_char_127),
        ("pad_start/pad_end no truncate", test_pad_start_end_no_truncate),
        ("hash_seed consistency & bytes", test_hash_seed_consistency_and_bytes),
        ("runKernel error clears stdout", test_kernel_error_clears_stdout),
        ("trace-vars control char JSON", test_trace_vars_control_char_json),
        ("toml nested sibling tables", test_toml_nested_siblings),
        ("concurrent thread_spawn now()", test_concurrent_threads_now),
    ]
    for name, fn in tests:
        check(name, fn)
    print(f"\nSummary: {passed} passed, {failed} failed out of {len(tests)}")
    sys.exit(0 if failed == 0 else 1)
