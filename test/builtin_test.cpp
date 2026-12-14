// =============================================================================
// Builtin Tests — Comprehensive coverage for all new builtins
// =============================================================================
// Tests string, list, map, math (trig/hyperbolic), and higher-order function
// builtins. Each test runs Xell source and checks the captured print() output.
// =============================================================================

#include <cstdlib>
#include "../src/interpreter/interpreter.hpp"
#include "../src/lexer/lexer.hpp"
#include "../src/parser/parser.hpp"
#include <iostream>
#include <sstream>
#include <functional>
#include <string>
#include <vector>
#include <cmath>

using namespace xell;

// ---- Minimal test framework ------------------------------------------------

static int g_passed = 0;
static int g_failed = 0;

static void runTest(const std::string &name, std::function<void()> fn)
{
    try
    {
        fn();
        std::cout << "  PASS: " << name << "\n";
        g_passed++;
    }
    catch (const std::exception &e)
    {
        std::cout << "  FAIL: " << name << "\n        " << e.what() << "\n";
        g_failed++;
    }
}

#define XASSERT(cond)                                                      \
    do                                                                     \
    {                                                                      \
        if (!(cond))                                                       \
        {                                                                  \
            std::ostringstream os;                                         \
            os << "Assertion failed: " #cond " (line " << __LINE__ << ")"; \
            throw std::runtime_error(os.str());                            \
        }                                                                  \
    } while (0)

#define XASSERT_EQ(a, b)                                 \
    do                                                   \
    {                                                    \
        if ((a) != (b))                                  \
        {                                                \
            std::ostringstream os;                       \
            os << "Expected [" << (a) << "] == [" << (b) \
               << "] (line " << __LINE__ << ")";         \
            throw std::runtime_error(os.str());          \
        }                                                \
    } while (0)

// Helper: run Xell source and return the output lines
static std::vector<std::string> runXell(const std::string &source)
{
    Lexer lexer(source);
    auto tokens = lexer.tokenize();
    Parser parser(tokens);
    auto program = parser.parse();
    Interpreter interp;
    interp.run(program);
    return interp.output();
}

// Helper: run and expect error
template <typename ExcType>
static bool expectError(const std::string &source)
{
    try
    {
        runXell(source);
        return false;
    }
    catch (const ExcType &)
    {
        return true;
    }
}

// ============================================================================
// Section 1: String Builtins
// ============================================================================

static void testStringBuiltins()
{
    std::cout << "\n===== String Builtins =====\n";

    // split
    runTest("split basic", []()
            {
        auto out = runXell("print(split(\"a,b,c\", \",\"))");
        XASSERT_EQ(out[0], std::string("[\"a\", \"b\", \"c\"]")); });

    runTest("split with space", []()
            {
        auto out = runXell("print(split(\"hello world\", \" \"))");
        XASSERT_EQ(out[0], std::string("[\"hello\", \"world\"]")); });

    // join
    runTest("join basic", []()
            {
        auto out = runXell("print(join([\"a\", \"b\", \"c\"], \"-\"))");
        XASSERT_EQ(out[0], std::string("a-b-c")); });

    runTest("join empty separator", []()
            {
        auto out = runXell("print(join([\"x\", \"y\"], \"\"))");
        XASSERT_EQ(out[0], std::string("xy")); });

    // trim
    runTest("trim whitespace", []()
            {
        auto out = runXell("print(trim(\"  hello  \"))");
        XASSERT_EQ(out[0], std::string("hello")); });

    runTest("trim_start", []()
            {
        auto out = runXell("print(trim_start(\"  hello  \"))");
        XASSERT_EQ(out[0], std::string("hello  ")); });

    runTest("trim_end", []()
            {
        auto out = runXell("print(trim_end(\"  hello  \"))");
        XASSERT_EQ(out[0], std::string("  hello")); });

    // upper / lower
    runTest("upper", []()
            {
        auto out = runXell("print(upper(\"hello\"))");
        XASSERT_EQ(out[0], std::string("HELLO")); });

    runTest("lower", []()
            {
        auto out = runXell("print(lower(\"HELLO\"))");
        XASSERT_EQ(out[0], std::string("hello")); });

    // replace / replace_first
    runTest("replace all", []()
            {
        auto out = runXell("print(replace(\"aabbcc\", \"b\", \"X\"))");
        XASSERT_EQ(out[0], std::string("aaXXcc")); });

    runTest("replace_first", []()
            {
        auto out = runXell("print(replace_first(\"aabbcc\", \"b\", \"X\"))");
        XASSERT_EQ(out[0], std::string("aaXbcc")); });

    // starts_with / ends_with
    runTest("starts_with true", []()
            {
        auto out = runXell("print(starts_with(\"hello world\", \"hello\"))");
        XASSERT_EQ(out[0], std::string("true")); });

    runTest("starts_with false", []()
            {
        auto out = runXell("print(starts_with(\"hello world\", \"world\"))");
        XASSERT_EQ(out[0], std::string("false")); });

    runTest("ends_with true", []()
            {
        auto out = runXell("print(ends_with(\"hello world\", \"world\"))");
        XASSERT_EQ(out[0], std::string("true")); });

    runTest("ends_with false", []()
            {
        auto out = runXell("print(ends_with(\"hello world\", \"hello\"))");
        XASSERT_EQ(out[0], std::string("false")); });

    // index_of (string)
    runTest("index_of string found", []()
            {
        auto out = runXell("print(index_of(\"hello\", \"ll\"))");
        XASSERT_EQ(out[0], std::string("2")); });

    runTest("index_of string not found", []()
            {
        auto out = runXell("print(index_of(\"hello\", \"xyz\"))");
        XASSERT_EQ(out[0], std::string("-1")); });

    // index_of (list — polymorphic)
    runTest("index_of list found", []()
            {
        auto out = runXell("print(index_of([10, 20, 30], 20))");
        XASSERT_EQ(out[0], std::string("1")); });

    runTest("index_of list not found", []()
            {
        auto out = runXell("print(index_of([10, 20, 30], 99))");
        XASSERT_EQ(out[0], std::string("-1")); });

    // substr
    runTest("substr", []()
            {
        auto out = runXell("print(substr(\"hello world\", 6, 5))");
        XASSERT_EQ(out[0], std::string("world")); });

    // char_at
    runTest("char_at", []()
            {
        auto out = runXell("print(char_at(\"hello\", 1))");
        XASSERT_EQ(out[0], std::string("e")); });

    // repeat
    runTest("repeat", []()
            {
        auto out = runXell("print(repeat(\"ab\", 3))");
        XASSERT_EQ(out[0], std::string("ababab")); });

    // pad_start / pad_end
    runTest("pad_start", []()
            {
        auto out = runXell("print(pad_start(\"5\", 3, \"0\"))");
        XASSERT_EQ(out[0], std::string("005")); });

    runTest("pad_end", []()
            {
        auto out = runXell("print(pad_end(\"5\", 3, \"0\"))");
        XASSERT_EQ(out[0], std::string("500")); });

    // reverse (string)
    runTest("reverse string", []()
            {
        auto out = runXell("print(reverse(\"hello\"))");
        XASSERT_EQ(out[0], std::string("olleh")); });

    // reverse (list — polymorphic)
    runTest("reverse list", []()
            {
        auto out = runXell("print(reverse([1, 2, 3]))");
        XASSERT_EQ(out[0], std::string("[3, 2, 1]")); });

    // count (string)
    runTest("count string", []()
            {
        auto out = runXell("print(count(\"banana\", \"a\"))");
        XASSERT_EQ(out[0], std::string("3")); });

    // count (list — polymorphic)
    runTest("count list", []()
            {
        auto out = runXell("print(count([1, 2, 2, 3, 2], 2))");
        XASSERT_EQ(out[0], std::string("3")); });

    // is_empty
    runTest("is_empty empty string", []()
            {
        auto out = runXell("print(is_empty(\"\"))");
        XASSERT_EQ(out[0], std::string("true")); });

    runTest("is_empty non-empty string", []()
            {
        auto out = runXell("print(is_empty(\"hi\"))");
        XASSERT_EQ(out[0], std::string("false")); });

    runTest("is_empty empty list", []()
            {
        auto out = runXell("print(is_empty([]))");
        XASSERT_EQ(out[0], std::string("true")); });

    runTest("is_empty non-empty list", []()
            {
        auto out = runXell("print(is_empty([1]))");
        XASSERT_EQ(out[0], std::string("false")); });

    // is_numeric / is_alpha
    runTest("is_numeric true", []()
            {
        auto out = runXell("print(is_numeric(\"12345\"))");
        XASSERT_EQ(out[0], std::string("true")); });

    runTest("is_numeric false", []()
            {
        auto out = runXell("print(is_numeric(\"12a45\"))");
        XASSERT_EQ(out[0], std::string("false")); });

    runTest("is_alpha true", []()
            {
        auto out = runXell("print(is_alpha(\"hello\"))");
        XASSERT_EQ(out[0], std::string("true")); });

    runTest("is_alpha false", []()
            {
        auto out = runXell("print(is_alpha(\"he1lo\"))");
        XASSERT_EQ(out[0], std::string("false")); });

    // lines
    runTest("lines", []()
            {
        auto out = runXell("print(len(lines(\"a\\nb\\nc\")))");
        XASSERT_EQ(out[0], std::string("3")); });

    // to_chars
    runTest("to_chars", []()
            {
        auto out = runXell("print(to_chars(\"abc\"))");
        XASSERT_EQ(out[0], std::string("[\"a\", \"b\", \"c\"]")); });
}

// ============================================================================
// Section 2: List Builtins
// ============================================================================

static void testListBuiltins()
{
    std::cout << "\n===== List Builtins =====\n";

    // shift / unshift
    runTest("shift removes first", []()
            {
        auto out = runXell(
            "lst = [1, 2, 3]\n"
            "v = shift(lst)\n"
            "print(v)\n"
            "print(lst)");
        XASSERT_EQ(out[0], std::string("1"));
        XASSERT_EQ(out[1], std::string("[2, 3]")); });

    runTest("unshift adds to front", []()
            {
        auto out = runXell(
            "lst = [2, 3]\n"
            "unshift(lst, 1)\n"
            "print(lst)");
        XASSERT_EQ(out[0], std::string("[1, 2, 3]")); });

    // insert
    runTest("insert at index", []()
            {
        auto out = runXell(
            "lst = [1, 3, 4]\n"
            "insert(lst, 1, 2)\n"
            "print(lst)");
        XASSERT_EQ(out[0], std::string("[1, 2, 3, 4]")); });

    // remove_val
    runTest("remove_val", []()
            {
        auto out = runXell(
            "lst = [1, 2, 3, 2]\n"
            "remove_val(lst, 2)\n"
            "print(lst)");
        XASSERT_EQ(out[0], std::string("[1, 3, 2]")); });

    // sort / sort_desc
    runTest("sort ascending", []()
            {
        auto out = runXell(
            "lst = [3, 1, 2]\n"
            "sort(lst)\n"
            "print(lst)");
        XASSERT_EQ(out[0], std::string("[1, 2, 3]")); });

    runTest("sort_desc descending", []()
            {
        auto out = runXell(
            "lst = [1, 3, 2]\n"
            "sort_desc(lst)\n"
            "print(lst)");
        XASSERT_EQ(out[0], std::string("[3, 2, 1]")); });

    // slice
    runTest("slice", []()
            {
        auto out = runXell("print(slice([10, 20, 30, 40, 50], 1, 4))");
        XASSERT_EQ(out[0], std::string("[20, 30, 40]")); });

    // flatten
    runTest("flatten nested", []()
            {
        auto out = runXell("print(flatten([[1, 2], [3, 4], [5]]))");
        XASSERT_EQ(out[0], std::string("[1, 2, 3, 4, 5]")); });

    // unique
    runTest("unique", []()
            {
        auto out = runXell(
            "lst = unique([1, 2, 2, 3, 1])\n"
            "print(len(lst))");
        XASSERT_EQ(out[0], std::string("3")); });

    // first / last
    runTest("first", []()
            {
        auto out = runXell("print(first([10, 20, 30]))");
        XASSERT_EQ(out[0], std::string("10")); });

    runTest("last", []()
            {
        auto out = runXell("print(last([10, 20, 30]))");
        XASSERT_EQ(out[0], std::string("30")); });

    // zip
    runTest("zip two lists", []()
            {
        auto out = runXell("print(zip([1, 2], [\"a\", \"b\"]))");
        XASSERT_EQ(out[0], std::string("[[1, \"a\"], [2, \"b\"]]")); });

    // sum
    runTest("sum", []()
            {
        auto out = runXell("print(sum([1, 2, 3, 4]))");
        XASSERT_EQ(out[0], std::string("10")); });

    // min / max (list mode)
    runTest("min of list", []()
            {
        auto out = runXell("print(min([5, 2, 8, 1]))");
        XASSERT_EQ(out[0], std::string("1")); });

    runTest("max of list", []()
            {
        auto out = runXell("print(max([5, 2, 8, 1]))");
        XASSERT_EQ(out[0], std::string("8")); });

    // min / max (pair mode)
    runTest("min of two", []()
            {
        auto out = runXell("print(min(3, 7))");
        XASSERT_EQ(out[0], std::string("3")); });

    runTest("max of two", []()
            {
        auto out = runXell("print(max(3, 7))");
        XASSERT_EQ(out[0], std::string("7")); });

    // avg
    runTest("avg", []()
            {
        auto out = runXell("print(avg([2, 4, 6]))");
        XASSERT_EQ(out[0], std::string("4")); });

    // size (polymorphic)
    runTest("size of list", []()
            {
        auto out = runXell("print(size([1, 2, 3]))");
        XASSERT_EQ(out[0], std::string("3")); });

    runTest("size of string", []()
            {
        auto out = runXell("print(size(\"hello\"))");
        XASSERT_EQ(out[0], std::string("5")); });
}

// ============================================================================
// Section 3: Map Builtins
// ============================================================================

static void testMapBuiltins()
{
    std::cout << "\n===== Map Builtins =====\n";

    // delete_key
    runTest("delete_key", []()
            {
        auto out = runXell(
            "m = {a: 1, b: 2, c: 3}\n"
            "delete_key(m, \"b\")\n"
            "print(has(m, \"b\"))");
        XASSERT_EQ(out[0], std::string("false")); });

    // get with default
    runTest("get existing key", []()
            {
        auto out = runXell("print(get({a: 1, b: 2}, \"a\", 0))");
        XASSERT_EQ(out[0], std::string("1")); });

    runTest("get missing key returns default", []()
            {
        auto out = runXell("print(get({a: 1}, \"z\", 99))");
        XASSERT_EQ(out[0], std::string("99")); });

    // merge
    runTest("merge two maps", []()
            {
        auto out = runXell(
            "m = merge({a: 1}, {b: 2})\n"
            "print(has(m, \"a\"))\n"
            "print(has(m, \"b\"))");
        XASSERT_EQ(out[0], std::string("true"));
        XASSERT_EQ(out[1], std::string("true")); });

    // entries
    runTest("entries", []()
            {
        auto out = runXell(
            "m = {x: 10}\n"
            "e = entries(m)\n"
            "print(len(e))\n"
            "print(e[0][0])\n"
            "print(e[0][1])");
        XASSERT_EQ(out[0], std::string("1"));
        XASSERT_EQ(out[1], std::string("x"));
        XASSERT_EQ(out[2], std::string("10")); });

    // from_entries
    runTest("from_entries", []()
            {
        auto out = runXell(
            "m = from_entries([[\"a\", 1], [\"b\", 2]])\n"
            "print(m[\"a\"])\n"
            "print(m[\"b\"])");
        XASSERT_EQ(out[0], std::string("1"));
        XASSERT_EQ(out[1], std::string("2")); });
}

// ============================================================================
// Section 4: Math Builtins — Basic
// ============================================================================

static void testMathBuiltinsBasic()
{
    std::cout << "\n===== Math Builtins (Basic) =====\n";

    // log / log10
    runTest("log(1) == 0", []()
            {
        auto out = runXell("print(log(1))");
        XASSERT_EQ(out[0], std::string("0")); });

    runTest("log10(100) == 2", []()
            {
        auto out = runXell("print(log10(100))");
        XASSERT_EQ(out[0], std::string("2")); });

    // clamp
    runTest("clamp within range", []()
            {
        auto out = runXell("print(clamp(5, 0, 10))");
        XASSERT_EQ(out[0], std::string("5")); });

    runTest("clamp below low", []()
            {
        auto out = runXell("print(clamp(-5, 0, 10))");
        XASSERT_EQ(out[0], std::string("0")); });

    runTest("clamp above high", []()
            {
        auto out = runXell("print(clamp(15, 0, 10))");
        XASSERT_EQ(out[0], std::string("10")); });

    // is_nan / is_inf
    runTest("is_nan false", []()
            {
        auto out = runXell("print(is_nan(42))");
        XASSERT_EQ(out[0], std::string("false")); });

    runTest("is_inf false", []()
            {
        auto out = runXell("print(is_inf(42))");
        XASSERT_EQ(out[0], std::string("false")); });

    // to_int / to_float
    runTest("to_int from float", []()
            {
        auto out = runXell("print(to_int(3.9))");
        XASSERT_EQ(out[0], std::string("3")); });

    runTest("to_int from string", []()
            {
        auto out = runXell("print(to_int(\"42\"))");
        XASSERT_EQ(out[0], std::string("42")); });

    runTest("to_float from int", []()
            {
        auto out = runXell("print(to_float(5) + 0.1)");
        XASSERT_EQ(out[0], std::string("5.1")); });

    // hex / bin
    runTest("hex", []()
            {
        auto out = runXell("print(hex(255))");
        XASSERT_EQ(out[0], std::string("ff")); });

    runTest("bin", []()
            {
        auto out = runXell("print(bin(10))");
        XASSERT_EQ(out[0], std::string("1010")); });

    // random (just check it doesn't crash)
    runTest("random returns number", []()
            {
        auto out = runXell(
            "r = random()\n"
            "print(r >= 0 and r < 1)");
        XASSERT_EQ(out[0], std::string("true")); });

    // random_int
    runTest("random_int in range", []()
            {
        auto out = runXell(
            "r = random_int(5, 5)\n"
            "print(r)");
        XASSERT_EQ(out[0], std::string("5")); });

    // Constants
    runTest("PI is defined", []()
            {
        auto out = runXell("print(PI > 3.14 and PI < 3.15)");
        XASSERT_EQ(out[0], std::string("true")); });

    runTest("E is defined", []()
            {
        auto out = runXell("print(E > 2.71 and E < 2.72)");
        XASSERT_EQ(out[0], std::string("true")); });
}

// ============================================================================
// Section 5: Math Builtins — Trigonometric
// ============================================================================

static void testMathTrig()
{
    std::cout << "\n===== Math Builtins (Trigonometric) =====\n";

    // sin / cos / tan at 0
    runTest("sin(0) == 0", []()
            {
        auto out = runXell("print(sin(0))");
        XASSERT_EQ(out[0], std::string("0")); });

    runTest("cos(0) == 1", []()
            {
        auto out = runXell("print(cos(0))");
        XASSERT_EQ(out[0], std::string("1")); });

    runTest("tan(0) == 0", []()
            {
        auto out = runXell("print(tan(0))");
        XASSERT_EQ(out[0], std::string("0")); });

    // sin(PI/2) ≈ 1
    runTest("sin(PI/2) approx 1", []()
            {
        auto out = runXell("print(abs(sin(PI / 2) - 1) < 0.0001)");
        XASSERT_EQ(out[0], std::string("true")); });

    // cos(PI) ≈ -1
    runTest("cos(PI) approx -1", []()
            {
        auto out = runXell("print(abs(cos(PI) + 1) < 0.0001)");
        XASSERT_EQ(out[0], std::string("true")); });

    // cot(PI/4) ≈ 1
    runTest("cot(PI/4) approx 1", []()
            {
        auto out = runXell("print(abs(cot(PI / 4) - 1) < 0.001)");
        XASSERT_EQ(out[0], std::string("true")); });

    // sec(0) == 1 (1/cos(0) = 1)
    runTest("sec(0) == 1", []()
            {
        auto out = runXell("print(sec(0))");
        XASSERT_EQ(out[0], std::string("1")); });

    // csc(PI/2) ≈ 1
    runTest("csc(PI/2) approx 1", []()
            {
        auto out = runXell("print(abs(csc(PI / 2) - 1) < 0.0001)");
        XASSERT_EQ(out[0], std::string("true")); });

    // ---- Inverse trig ----

    // asin(0) == 0
    runTest("asin(0) == 0", []()
            {
        auto out = runXell("print(asin(0))");
        XASSERT_EQ(out[0], std::string("0")); });

    // acos(1) == 0
    runTest("acos(1) == 0", []()
            {
        auto out = runXell("print(acos(1))");
        XASSERT_EQ(out[0], std::string("0")); });

    // atan(0) == 0
    runTest("atan(0) == 0", []()
            {
        auto out = runXell("print(atan(0))");
        XASSERT_EQ(out[0], std::string("0")); });

    // atan2(0, 1) == 0
    runTest("atan2(0, 1) == 0", []()
            {
        auto out = runXell("print(atan2(0, 1))");
        XASSERT_EQ(out[0], std::string("0")); });

    // atan2(1, 0) ≈ PI/2
    runTest("atan2(1, 0) approx PI/2", []()
            {
        auto out = runXell("print(abs(atan2(1, 0) - PI / 2) < 0.0001)");
        XASSERT_EQ(out[0], std::string("true")); });

    // asin(1) ≈ PI/2
    runTest("asin(1) approx PI/2", []()
            {
        auto out = runXell("print(abs(asin(1) - PI / 2) < 0.0001)");
        XASSERT_EQ(out[0], std::string("true")); });

    // acot(1) ≈ PI/4
    runTest("acot(1) approx PI/4", []()
            {
        auto out = runXell("print(abs(acot(1) - PI / 4) < 0.001)");
        XASSERT_EQ(out[0], std::string("true")); });

    // asec(1) == 0  (acos(1) = 0)
    runTest("asec(1) == 0", []()
            {
        auto out = runXell("print(asec(1))");
        XASSERT_EQ(out[0], std::string("0")); });

    // acsc(1) ≈ PI/2 (asin(1) = PI/2)
    runTest("acsc(1) approx PI/2", []()
            {
        auto out = runXell("print(abs(acsc(1) - PI / 2) < 0.0001)");
        XASSERT_EQ(out[0], std::string("true")); });

    // Domain errors
    runTest("asin domain error", []()
            { XASSERT(expectError<std::exception>("asin(2)")); });

    runTest("acos domain error", []()
            { XASSERT(expectError<std::exception>("acos(2)")); });

    runTest("asec domain error |x| < 1", []()
            { XASSERT(expectError<std::exception>("asec(0.5)")); });

    runTest("acsc domain error |x| < 1", []()
            { XASSERT(expectError<std::exception>("acsc(0.5)")); });
}

// ============================================================================
// Section 6: Math Builtins — Hyperbolic
// ============================================================================

static void testMathHyperbolic()
{
    std::cout << "\n===== Math Builtins (Hyperbolic) =====\n";

    // sinh(0) == 0
    runTest("sinh(0) == 0", []()
            {
        auto out = runXell("print(sinh(0))");
        XASSERT_EQ(out[0], std::string("0")); });

    // cosh(0) == 1
    runTest("cosh(0) == 1", []()
            {
        auto out = runXell("print(cosh(0))");
        XASSERT_EQ(out[0], std::string("1")); });

    // tanh(0) == 0
    runTest("tanh(0) == 0", []()
            {
        auto out = runXell("print(tanh(0))");
        XASSERT_EQ(out[0], std::string("0")); });

    // sinh(1) ≈ 1.1752
    runTest("sinh(1) approx 1.1752", []()
            {
        auto out = runXell("print(abs(sinh(1) - 1.1752) < 0.001)");
        XASSERT_EQ(out[0], std::string("true")); });

    // cosh(1) ≈ 1.5431
    runTest("cosh(1) approx 1.5431", []()
            {
        auto out = runXell("print(abs(cosh(1) - 1.5431) < 0.001)");
        XASSERT_EQ(out[0], std::string("true")); });

    // tanh(1) ≈ 0.7616
    runTest("tanh(1) approx 0.7616", []()
            {
        auto out = runXell("print(abs(tanh(1) - 0.7616) < 0.001)");
        XASSERT_EQ(out[0], std::string("true")); });

    // coth(1) ≈ 1.3130
    runTest("coth(1) approx 1.3130", []()
            {
        auto out = runXell("print(abs(coth(1) - 1.3130) < 0.001)");
        XASSERT_EQ(out[0], std::string("true")); });

    // sech(0) == 1  (1/cosh(0) = 1)
    runTest("sech(0) == 1", []()
            {
        auto out = runXell("print(sech(0))");
        XASSERT_EQ(out[0], std::string("1")); });

    // csch(1) ≈ 0.8509
    runTest("csch(1) approx 0.8509", []()
            {
        auto out = runXell("print(abs(csch(1) - 0.8509) < 0.001)");
        XASSERT_EQ(out[0], std::string("true")); });

    // csch(0) → division by zero
    runTest("csch(0) division by zero", []()
            { XASSERT(expectError<std::exception>("csch(0)")); });

    // coth(0) → division by zero
    runTest("coth(0) division by zero", []()
            { XASSERT(expectError<std::exception>("coth(0)")); });

    // ---- Inverse hyperbolic ----

    // asinh(0) == 0
    runTest("asinh(0) == 0", []()
            {
        auto out = runXell("print(asinh(0))");
        XASSERT_EQ(out[0], std::string("0")); });

    // acosh(1) == 0
    runTest("acosh(1) == 0", []()
            {
        auto out = runXell("print(acosh(1))");
        XASSERT_EQ(out[0], std::string("0")); });

    // atanh(0) == 0
    runTest("atanh(0) == 0", []()
            {
        auto out = runXell("print(atanh(0))");
        XASSERT_EQ(out[0], std::string("0")); });

    // asinh(1) ≈ 0.8814
    runTest("asinh(1) approx 0.8814", []()
            {
        auto out = runXell("print(abs(asinh(1) - 0.8814) < 0.001)");
        XASSERT_EQ(out[0], std::string("true")); });

    // acosh(2) ≈ 1.3170
    runTest("acosh(2) approx 1.3170", []()
            {
        auto out = runXell("print(abs(acosh(2) - 1.3170) < 0.001)");
        XASSERT_EQ(out[0], std::string("true")); });

    // acoth(2) ≈ 0.5493
    runTest("acoth(2) approx 0.5493", []()
            {
        auto out = runXell("print(abs(acoth(2) - 0.5493) < 0.001)");
        XASSERT_EQ(out[0], std::string("true")); });

    // asech(0.5) ≈ 1.3170
    runTest("asech(0.5) approx 1.3170", []()
            {
        auto out = runXell("print(abs(asech(0.5) - 1.3170) < 0.001)");
        XASSERT_EQ(out[0], std::string("true")); });

    // acsch(1) ≈ 0.8814
    runTest("acsch(1) approx 0.8814", []()
            {
        auto out = runXell("print(abs(acsch(1) - 0.8814) < 0.001)");
        XASSERT_EQ(out[0], std::string("true")); });

    // Domain errors
    runTest("acosh domain error x < 1", []()
            { XASSERT(expectError<std::exception>("acosh(0.5)")); });

    runTest("atanh domain error x == 1", []()
            { XASSERT(expectError<std::exception>("atanh(1)")); });

    runTest("acoth domain error |x| <= 1", []()
            { XASSERT(expectError<std::exception>("acoth(0.5)")); });

    runTest("asech domain error x > 1", []()
            { XASSERT(expectError<std::exception>("asech(1.5)")); });

    runTest("acsch domain error x == 0", []()
            { XASSERT(expectError<std::exception>("acsch(0)")); });
}

// ============================================================================
// Section 7: Higher-Order Function Builtins
// ============================================================================

static void testHOFBuiltins()
{
    std::cout << "\n===== Higher-Order Function Builtins =====\n";

    // map
    runTest("map with lambda", []()
            {
        auto out = runXell("print(map([1, 2, 3], x => x * 2))");
        XASSERT_EQ(out[0], std::string("[2, 4, 6]")); });

    runTest("map with named fn", []()
            {
        auto out = runXell(
            "fn square(x):\n"
            "  give x * x\n"
            ";\n"
            "print(map([1, 2, 3], square))");
        XASSERT_EQ(out[0], std::string("[1, 4, 9]")); });

    // filter
    runTest("filter with lambda", []()
            {
        auto out = runXell("print(filter([1, 2, 3, 4, 5], x => x > 3))");
        XASSERT_EQ(out[0], std::string("[4, 5]")); });

    runTest("filter even numbers", []()
            {
        auto out = runXell("print(filter([1, 2, 3, 4, 6], x => x % 2 == 0))");
        XASSERT_EQ(out[0], std::string("[2, 4, 6]")); });

    // reduce
    runTest("reduce sum", []()
            {
        auto out = runXell("print(reduce([1, 2, 3, 4], (acc, x) => acc + x, 0))");
        XASSERT_EQ(out[0], std::string("10")); });

    runTest("reduce product", []()
            {
        auto out = runXell("print(reduce([1, 2, 3, 4], (acc, x) => acc * x, 1))");
        XASSERT_EQ(out[0], std::string("24")); });

    // any
    runTest("any true", []()
            {
        auto out = runXell("print(any([1, 2, 3], x => x > 2))");
        XASSERT_EQ(out[0], std::string("true")); });

    runTest("any false", []()
            {
        auto out = runXell("print(any([1, 2, 3], x => x > 5))");
        XASSERT_EQ(out[0], std::string("false")); });

    // all
    runTest("all true", []()
            {
        auto out = runXell("print(all([2, 4, 6], x => x % 2 == 0))");
        XASSERT_EQ(out[0], std::string("true")); });

    runTest("all false", []()
            {
        auto out = runXell("print(all([2, 3, 6], x => x % 2 == 0))");
        XASSERT_EQ(out[0], std::string("false")); });
}

// ============================================================================
// Section 8: Collection Builtins — polymorphic contains
// ============================================================================

static void testContainsPolymorphic()
{
    std::cout << "\n===== Contains Polymorphic =====\n";

    runTest("contains in string", []()
            {
        auto out = runXell("print(contains(\"hello world\", \"world\"))");
        XASSERT_EQ(out[0], std::string("true")); });

    runTest("contains not in string", []()
            {
        auto out = runXell("print(contains(\"hello\", \"xyz\"))");
        XASSERT_EQ(out[0], std::string("false")); });

    runTest("contains in list", []()
            {
        auto out = runXell("print(contains([1, 2, 3], 2))");
        XASSERT_EQ(out[0], std::string("true")); });

    runTest("contains not in list", []()
            {
        auto out = runXell("print(contains([1, 2, 3], 9))");
        XASSERT_EQ(out[0], std::string("false")); });
}

// ============================================================================
// Section 9: Math & Hash Edge Cases (Audit Fixes)
// ============================================================================

static void testMathAndHashAuditFixes()
{
    std::cout << "\n===== Math & Hash Audit Fixes =====\n";

    runTest("mod INT64_MIN and -1 returns 0", []()
            {
        auto out = runXell("print(mod(-9223372036854775807 - 1, -1))");
        XASSERT_EQ(out[0], std::string("0")); });

    runTest("mod float and zero", []()
            {
        auto out = runXell("print(mod(5.5, 2.0))");
        XASSERT_EQ(out[0], std::string("1.5"));
        XASSERT(expectError<DivisionByZeroError>("mod(5, 0)")); });

    runTest("to_int strict parsing and INF rejection", []()
            {
        XASSERT(expectError<ConversionError>("to_int(INF)"));
        XASSERT(expectError<ConversionError>("to_int(\"0x10\")"));
        XASSERT(expectError<ConversionError>("to_int(\"42abc\")"));
        XASSERT(expectError<ConversionError>("to_int(\" 42\")"));
        auto out = runXell("print(to_int(\"-42\"))");
        XASSERT_EQ(out[0], std::string("-42")); });

    runTest("to_float strict parsing", []()
            {
        XASSERT(expectError<ConversionError>("to_float(\"0x10\")"));
        XASSERT(expectError<ConversionError>("to_float(\"3.14abc\")"));
        XASSERT(expectError<ConversionError>("to_float(\"inf\")"));
        XASSERT(expectError<ConversionError>("to_float(\"nan\")"));
        auto out = runXell("print(to_float(\"1e5\"))");
        XASSERT_EQ(out[0], std::string("100000")); });

    runTest("floor/ceil/round preserve 64-bit int", []()
            {
        auto out = runXell("print(floor(9223372036854775807), ceil(9223372036854775807), round(9223372036854775807))");
        XASSERT_EQ(out[0], std::string("9223372036854775807 9223372036854775807 9223372036854775807")); });

    runTest("round 2 args and precision validation", []()
            {
        auto out = runXell("print(round(2.5), round(3.14159, 2), round(3.14, 400))");
        XASSERT_EQ(out[0], std::string("3 3.14 3.14"));
        XASSERT(expectError<TypeError>("round(3.14, 1.5)")); });

    runTest("random_int 64-bit bounds", []()
            {
        auto out = runXell("r = random_int(0, 9223372036854775807)\nprint(type(r), r >= 0 and r <= 9223372036854775807)");
        XASSERT_EQ(out[0], std::string("int true")); });

    runTest("random_choice", []()
            {
        auto out = runXell("r = random_choice([10, 20, 30])\nprint(r == 10 or r == 20 or r == 30)");
        XASSERT_EQ(out[0], std::string("true"));
        XASSERT(expectError<IndexError>("random_choice([])")); });

    runTest("factorial, hex, bin require int", []()
            {
        auto out = runXell("print(factorial(5))");
        XASSERT_EQ(out[0], std::string("120"));
        XASSERT(expectError<TypeError>("factorial(3.9)"));
        XASSERT(expectError<ValueError>("factorial(-1)"));
        XASSERT(expectError<TypeError>("hex(3.14)"));
        XASSERT(expectError<TypeError>("bin(3.14)")); });

    runTest("gcd and lcm normal and overflow", []()
            {
        auto out = runXell("print(gcd(12, 18), lcm(4, 6))");
        XASSERT_EQ(out[0], std::string("6 12"));
        XASSERT(expectError<ValueError>("gcd(-9223372036854775807 - 1, 0)"));
        XASSERT(expectError<ValueError>("lcm(10000000000, 10000000001)")); });

    runTest("clamp int preservation and lo > hi", []()
            {
        auto out = runXell("print(clamp(9007199254740993, 9007199254740992, 9007199254740995))");
        XASSERT_EQ(out[0], std::string("9007199254740993"));
        XASSERT(expectError<ValueError>("clamp(5, 10, 0)")); });

    runTest("pow complex", []()
            {
        auto out = runXell("print(pow(2 + 3i, 2))");
        XASSERT_EQ(out[0], std::string("(-5+12i)")); });

    runTest("log2 and math ValueError on NaN", []()
            {
        auto out = runXell("print(log2(8))");
        XASSERT_EQ(out[0], std::string("3"));
        XASSERT(expectError<ValueError>("log2(0)"));
        XASSERT(expectError<ValueError>("log(INF - INF)"));
        XASSERT(expectError<ValueError>("asin(INF - INF)"));
        XASSERT(expectError<ValueError>("asin(2)")); });

    runTest("is_nan and is_inf true cases", []()
            {
        auto out = runXell("print(is_inf(INF), is_inf(-INF), is_nan(INF - INF))");
        XASSERT_EQ(out[0], std::string("true true true")); });

    runTest("hash algorithms and hash_seed frozen instance & iSet", []()
            {
        auto out = runXell(
            "class Point:\n"
            "    x = 7\n"
            "    fn __hash__(self):\n"
            "        give self->x\n"
            "    ;\n"
            ";\n"
            "p = ~Point()\n"
            "print(type(hash(p, \"murmur3\")), type(hash(p, \"siphash\")))\n"
            "print(type(hash_seed(p, 42)), type(hash_seed(p, 42, \"djb2\")))\n"
            "print(hash_seed(iSet([]), 123) != hash_seed(iSet([]), 456))\n"
            "print(hash_seed(iSet([42]), 123) != hash_seed(42, 123))");
        XASSERT_EQ(out[0], std::string("int int"));
        XASSERT_EQ(out[1], std::string("int int"));
        XASSERT_EQ(out[2], std::string("true"));
        XASSERT_EQ(out[3], std::string("true"));
        XASSERT(expectError<ValueError>("hash(1, \"unknown\")"));
        XASSERT(expectError<ValueError>("hash_seed(1, INF)")); });
}

// ============================================================================
// Section 10: String & Bytes Audit Fixes
// ============================================================================

static void testStringAndBytesAuditFixes()
{
    std::cout << "\n===== String & Bytes Audit Fixes =====\n";

    runTest("UTF-8 len, reverse, char_at, substr, split, to_chars", []()
            {
        auto out = runXell(
            "s = \"héllo\"\n"
            "print(len(s), size(s))\n"
            "print(reverse(s))\n"
            "print(char_at(s, 1))\n"
            "print(substr(s, 1, 2))\n"
            "print(split(\"éa\", \"\"), to_chars(\"éa\"))");
        XASSERT_EQ(out[0], std::string("5 5"));
        XASSERT_EQ(out[1], std::string("olléh"));
        XASSERT_EQ(out[2], std::string("é"));
        XASSERT_EQ(out[3], std::string("él"));
        XASSERT_EQ(out[4], std::string("[\"é\", \"a\"] [\"é\", \"a\"]")); });

    runTest("center/ljust/rjust/zfill/pad multi-char fill and 64-bit bounds", []()
            {
        auto out = runXell(
            "print(center(\"a\", 5, \"xy\"), len(center(\"a\", 5, \"xy\")))\n"
            "print(ljust(\"a\", 5, \"xy\"), len(ljust(\"a\", 5, \"xy\")))\n"
            "print(rjust(\"a\", 5, \"xy\"), len(rjust(\"a\", 5, \"xy\")))\n"
            "print(zfill(\"-42\", 5))\n"
            "print(pad_start(\"a\", 4, \"xy\"), pad_end(\"a\", 4, \"xy\"))");
        XASSERT_EQ(out[0], std::string("xyaxy 5"));
        XASSERT_EQ(out[1], std::string("axyxy 5"));
        XASSERT_EQ(out[2], std::string("xyxya 5"));
        XASSERT_EQ(out[3], std::string("-0042"));
        XASSERT_EQ(out[4], std::string("xyxa axyx"));
        XASSERT_EQ(runXell("print(substr(\"hello\", 0, 4294967296))")[0], std::string("hello"));
        XASSERT(expectError<IndexError>("char_at(\"hello\", 4294967296)"));
        XASSERT(expectError<TypeError>("char_at(\"hello\", 1.5)")); });

    runTest("replace_first, lines, is_numeric edge cases", []()
            {
        auto out = runXell(
            "print(replace_first(\"hello\", \"\", \"x\"))\n"
            "print(lines(\"\"), len(lines(\"\")))\n"
            "print(is_numeric(\" 42\"), is_numeric(\"inf\"), is_numeric(\"0x10\"), is_numeric(\"-3.5\"))");
        XASSERT_EQ(out[0], std::string("hello"));
        XASSERT_EQ(out[1], std::string("[] 0"));
        XASSERT_EQ(out[2], std::string("false false false true")); });

    runTest("all 8 bytes builtins and validation", []()
            {
        auto out = runXell(
            "b1 = bytes(\"hi\")\n"
            "b2 = bytes([65, 66])\n"
            "b3 = to_bytes(\"!\")\n"
            "print(byte_len(b1), byte_at(b1, 0), byte_at(b1, -1))\n"
            "print(decode(bytes_concat(b1, b3)))\n"
            "print(decode(bytes_slice(encode(\"hello\", \"utf-8\"), 1, 4)))\n"
            "print(decode(b2, \"UTF-8\"))");
        XASSERT_EQ(out[0], std::string("2 104 105"));
        XASSERT_EQ(out[1], std::string("hi!"));
        XASSERT_EQ(out[2], std::string("ell"));
        XASSERT_EQ(out[3], std::string("AB"));
        XASSERT(expectError<ValueError>("bytes([256])"));
        XASSERT(expectError<TypeError>("encode(\"hi\", 123)"));
        XASSERT(expectError<ValueError>("decode(bytes(\"hi\"), \"latin1\")"));
        XASSERT(expectError<TypeError>("byte_at(bytes(\"hi\"), 1.5)"));
        XASSERT(expectError<IndexError>("byte_at(bytes(\"hi\"), -5)")); });
}

// ============================================================================
// Section 11: Collections, Lists, Maps & HOFs Audit Fixes
// ============================================================================

static void testCollectionsAuditFixes()
{
    std::cout << "\n===== Collections & HOFs Audit Fixes =====\n";

    runTest("len(bytes) matches size(bytes)", []()
            {
        auto out = runXell("b = bytes(\"abc\")\nprint(len(b), size(b))");
        XASSERT_EQ(out[0], std::string("3 3")); });

    runTest("HOFs accept builtins", []()
            {
        auto out = runXell(
            "print(map([10, 20], str))\n"
            "print(filter([\"\", \"a\", \"b\"], len))\n"
            "print(any([\"\", \"x\"], len), all([\"a\", \"b\"], len))");
        XASSERT_EQ(out[0], std::string("[\"10\", \"20\"]"));
        XASSERT_EQ(out[1], std::string("[\"a\", \"b\"]"));
        XASSERT_EQ(out[2], std::string("true true")); });

    runTest("64-bit integer precision in range, sort, min, max", []()
            {
        auto out = runXell(
            "print(range(9007199254740992, 9007199254740995))\n"
            "xs = [9007199254740993, 9007199254740992]\n"
            "sort(xs)\n"
            "print(xs)\n"
            "print(min([9007199254740993, 9007199254740992]), max([9007199254740992, 9007199254740993]))");
        XASSERT_EQ(out[0], std::string("[9007199254740992, 9007199254740993, 9007199254740994]"));
        XASSERT_EQ(out[1], std::string("[9007199254740992, 9007199254740993]"));
        XASSERT_EQ(out[2], std::string("9007199254740992 9007199254740993")); });

    runTest("float index rejection and slice bad 3rd arg", []()
            {
        XASSERT(expectError<TypeError>("set([1, 2, 3], 1.9, 88)"));
        XASSERT(expectError<TypeError>("remove([1, 2, 3], 1.9)"));
        XASSERT(expectError<TypeError>("insert([1, 2, 3], 1.9, 88)"));
        XASSERT(expectError<TypeError>("slice([1, 2, 3], 0, \"abc\")"));
        XASSERT(expectError<TypeError>("enumerate([1, 2], 1.5)")); });

    runTest("clone, enumerate, zip_longest, from_entries tuples, unhashable line numbers", []()
            {
        auto out = runXell(
            "a = [1, [2]]\n"
            "b = clone(a)\n"
            "push(b[1], 3)\n"
            "print(a, b)\n"
            "print(enumerate([\"x\", \"y\"], 1))\n"
            "print(zip_longest([1], [10, 20], 0))\n"
            "print(from_entries([(\"k\", 42)]))");
        XASSERT_EQ(out[0], std::string("[1, [2]] [1, [2, 3]]"));
        XASSERT_EQ(out[1], std::string("[[1, \"x\"], [2, \"y\"]]"));
        XASSERT_EQ(out[2], std::string("[[1, 10], [0, 20]]"));
        XASSERT_EQ(out[3], std::string("{k: 42}"));
        XASSERT(expectError<HashError>("delete_key({a: 1}, [1, 2])"));
        XASSERT(expectError<ImmutabilityError>("push((1, 2), 3)")); });
}

// ============================================================================
// Section 12: Core, Type, Format & Generator Audit Fixes
// ============================================================================

static void testCoreUtilGenAuditFixes()
{
    std::cout << "\n===== Core, Type, Format & Generator Audit Fixes =====\n";

    runTest("num, int, float strict parsing", []()
            {
        auto out = runXell("print(type(num(\"1e5\")), num(\"1e5\"))");
        XASSERT_EQ(out[0], std::string("float 100000"));
        XASSERT(expectError<ConversionError>("num(\"42abc\")"));
        XASSERT(expectError<ConversionError>("float(\"0x10\")"));
        XASSERT(expectError<ConversionError>("int(\" 42\")")); });

    runTest("str and String honor __str__ and magnitude uses hypot", []()
            {
        auto out = runXell(
            "class Box:\n"
            "    fn __str__(self):\n"
            "        give \"BoxItem\"\n"
            "    ;\n"
            ";\n"
            "b = Box()\n"
            "print(str(b), String(b))\n"
            "print(is_inf(magnitude(complex(1e200, 1e200))))");
        XASSERT_EQ(out[0], std::string("BoxItem BoxItem"));
        XASSERT_EQ(out[1], std::string("false")); });

    runTest("format index and :d validation", []()
            {
        XASSERT(expectError<ValueError>("format(r\"{-1}\", \"a\")"));
        XASSERT(expectError<ValueError>("format(r\"{0foo}\", \"a\")"));
        XASSERT(expectError<ValueError>("format(r\"{} {}\", 1)"));
        XASSERT(expectError<ValueError>("format(r\"{:d}\", 1e30)")); });

    runTest("generator is_exhausted, gen_collect, and print inside generator", []()
            {
        auto out = runXell(
            "fn gen():\n"
            "    print(\"inside\")\n"
            "    yield 1\n"
            "    yield 2\n"
            ";\n"
            "g = gen()\n"
            "print(is_exhausted(g))\n"
            "print(gen_collect(g))\n"
            "print(is_exhausted(g))");
        XASSERT_EQ(out[0], std::string("false"));
        XASSERT_EQ(out[1], std::string("inside"));
        XASSERT_EQ(out[2], std::string("[1, 2]"));
        XASSERT_EQ(out[3], std::string("true"));
        XASSERT(expectError<RuntimeError>(
            "fn g1():\n    yield 1\n;\nx = g1()\nnext(x)\nnext(x)")); });
}

static void testPhase2MissingBuiltins()
{
    std::cout << "\n[Phase 2 Missing Builtins]\n";

    runTest("string phase 2 builtins", []()
            {
        auto out = runXell(
            "print(last_index_of(\"ababa\", \"ba\"))\n"
            "print(last_index_of(\"ababa\", \"zz\"))\n"
            "print(title(\"hello world_foo\"))\n"
            "print(capitalize(\"hELLO\"))\n"
            "print(is_digit(\"123\"), is_digit(\"12a\"), is_digit(\"\"))\n"
            "print(is_alnum(\"abc123\"), is_alnum(\"abc!\"))\n"
            "print(is_space(\" \\t\\n\"), is_space(\" a \"))\n"
            "print(is_upper(\"ABC1\"), is_upper(\"123\"), is_lower(\"abc1\"), is_lower(\"123\"))\n"
            "print(ord(\"A\"), chr(65), ord(\"€\"))\n"
            "print(remove_prefix(\"foobar\", \"foo\"), remove_suffix(\"foobar\", \"bar\"))");
        XASSERT_EQ(out[0], std::string("3"));
        XASSERT_EQ(out[1], std::string("-1"));
        XASSERT_EQ(out[2], std::string("Hello World_Foo"));
        XASSERT_EQ(out[3], std::string("Hello"));
        XASSERT_EQ(out[4], std::string("true false false"));
        XASSERT_EQ(out[5], std::string("true false"));
        XASSERT_EQ(out[6], std::string("true false"));
        XASSERT_EQ(out[7], std::string("true false true false"));
        XASSERT_EQ(out[8], std::string("65 A 8364"));
        XASSERT_EQ(out[9], std::string("bar foo"));
        XASSERT(expectError<ValueError>("ord(\"ab\")"));
        XASSERT(expectError<ValueError>("chr(-1)"));
        XASSERT(expectError<ValueError>("chr(0x110000)")); });

    runTest("bytes phase 2 builtins", []()
            {
        auto out = runXell(
            "b = bytes([0, 15, 255])\n"
            "h = bytes_to_hex(b)\n"
            "b2 = hex_to_bytes(\"000fff\")\n"
            "print(h, b == b2)\n"
            "print(bytes_to_list(b))\n"
            "print(bytes_find(b, bytes([15, 255])), bytes_contains(b, bytes([255])), bytes_contains(b, bytes([42])))");
        XASSERT_EQ(out[0], std::string("000fff true"));
        XASSERT_EQ(out[1], std::string("[0, 15, 255]"));
        XASSERT_EQ(out[2], std::string("1 true false"));
        XASSERT(expectError<ValueError>("hex_to_bytes(\"abc\")"));
        XASSERT(expectError<ValueError>("hex_to_bytes(\"zz\")")); });

    runTest("collections, lists, maps, and HOF phase 2 builtins", []()
            {
        auto out = runXell(
            "orig = [3, 1, 2]\n"
            "s = sorted(orig)\n"
            "print(orig, s)\n"
            "extend(orig, [4, 5])\n"
            "print(orig)\n"
            "wipe(orig)\n"
            "print(orig)\n"
            "a = {1, 2, 3}\n"
            "b = {2, 3, 4}\n"
            "print(len(sym_diff(a, b)), is_subset({1, 2}, a), is_superset(a, {1}), is_disjoint({1}, {2}))\n"
            "discard(a, 99)\n"
            "discard(a, 2)\n"
            "print(has(a, 2))\n"
            "m = {\"a\": 1}\n"
            "update(m, {\"b\": 2})\n"
            "print(set_default(m, \"a\", 99), set_default(m, \"c\", 3), m[\"c\"])\n"
            "print(map((1, 2, 3), x => x * 2))\n"
            "print(filter(\"ab1c2\", c => is_digit(c)))\n"
            "print(reduce([1, 2, 3, 4], (acc, x) => acc + x))\n"
            "print(any({false, true}, x => x), all((2, 4), x => x % 2 == 0))");
        XASSERT_EQ(out[0], std::string("[3, 1, 2] [1, 2, 3]"));
        XASSERT_EQ(out[1], std::string("[3, 1, 2, 4, 5]"));
        XASSERT_EQ(out[2], std::string("[]"));
        XASSERT_EQ(out[3], std::string("2 true true true"));
        XASSERT_EQ(out[4], std::string("false"));
        XASSERT_EQ(out[5], std::string("1 3 3"));
        XASSERT_EQ(out[6], std::string("[2, 4, 6]"));
        XASSERT_EQ(out[7], std::string("[\"1\", \"2\"]"));
        XASSERT_EQ(out[8], std::string("10"));
        XASSERT_EQ(out[9], std::string("true true"));
        XASSERT(expectError<TypeError>("wipe(1)"));
        XASSERT(expectError<ImmutabilityError>("wipe((1, 2))"));
        XASSERT(expectError<ImmutabilityError>("wipe(~{1, 2})"));
        XASSERT(expectError<ArityError>("wipe()"));
        XASSERT(expectError<TypeError>("clear(1)"));
        XASSERT(expectError<TypeError>("clear([1, 2])"));
        XASSERT(expectError<ValueError>("reduce([], (a, b) => a + b)")); });

    runTest("math, hash, and util phase 2 builtins", []()
            {
        auto out = runXell(
            "print(is_nan(NAN), is_finite(1.5), is_finite(INF), is_finite(NAN))\n"
            "print(round(exp(0), 4), round(radians(180), 4), round(degrees(PI), 4))\n"
            "print(sign(-5), sign(0), sign(3.5), trunc(-3.9), hypot(3, 4), oct(255), oct(-8))\n"
            "random_seed(42)\n"
            "xs = [1, 2, 3, 4]\n"
            "shuffle(xs)\n"
            "sp = sample(xs, 2)\n"
            "print(len(xs), len(sp))\n"
            "print(sha256(\"abc\"))\n"
            "print(repr(\"hi\\n\"), repr(42))");
        XASSERT_EQ(out[0], std::string("true true false false"));
        XASSERT_EQ(out[1], std::string("1 3.1416 180"));
        XASSERT_EQ(out[2], std::string("-1 0 1 -3 5 377 -10"));
        XASSERT_EQ(out[3], std::string("4 2"));
        XASSERT_EQ(out[4], std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
        XASSERT_EQ(out[5], std::string("\"hi\\n\" 42"));
        XASSERT(expectError<ValueError>("sample([1, 2], 5)"));
        XASSERT(expectError<TypeError>("oct(1.5)")); });
}

static void testStage1AuditFixes()
{
    std::cout << "\n===== Stage 1 Audit Fixes =====\n";

    runTest("Stage 1 math/hash: round extreme, random_seed 64-bit, oct INT64_MIN, Int 0o round-trip", []()
            {
        auto out = runXell(
            "print(round(INF, -500), is_nan(round(NAN, -500)), round(1e100, 250) == 1e100)\n"
            "random_seed(pow(2, 40))\n"
            "a = random_int(0, 1000000)\n"
            "random_seed(0)\n"
            "b = random_int(0, 1000000)\n"
            "print(a != b)\n"
            "print(oct(-9223372036854775807 - 1))\n"
            "print(Int(\"0o\" + oct(255)))");
        XASSERT_EQ(out[0], std::string("inf true true"));
        XASSERT_EQ(out[1], std::string("true"));
        XASSERT_EQ(out[2], std::string("-1000000000000000000000"));
        XASSERT_EQ(out[3], std::string("255")); });

    runTest("Stage 1 strings: UTF-8 index_of and title", []()
            {
        auto out = runXell(
            "print(index_of(\"héllo\", \"l\"))\n"
            "print(title(\"caféb\"))");
        XASSERT_EQ(out[0], std::string("2"));
        XASSERT_EQ(out[1], std::string("Caféb")); });

    runTest("Stage 1 format, repr, wipe, and clear", []()
            {
        XASSERT(expectError<ValueError>("format(r\"{18446744073709551615}\", \"hi\")"));
        auto out = runXell(
            "print(repr(format(r\"{:<05d}\", 42)))\n"
            "print(repr(\"a\" + chr(0) + \"b\"))\n"
            "print(repr([\"a\\nb\"]))\n"
            "xs = [1, 2]\n"
            "st = {10, 20}\n"
            "mp = {\"k\": 1}\n"
            "r1 = wipe(xs)\n"
            "r2 = wipe(st)\n"
            "r3 = wipe(mp)\n"
            "print(len(xs), len(st), len(mp), r1, r2, r3)\n"
            "try :\n"
            "    clear([1, 2])\n"
            "\n"
        "catch e :\n"
            "    print(e->type, contains(e->message, \"wipe(x)\"))\n"
            ";\n"
            "clear()\n"
            "bring * of json\n"
            "clear()");
        XASSERT_EQ(out[0], std::string("\"42   \""));
        XASSERT_EQ(out[1], std::string("\"a\\x00b\""));
        XASSERT_EQ(out[2], std::string("[\"a\\nb\"]"));
        XASSERT_EQ(out[3], std::string("0 0 0 none none none"));
        XASSERT_EQ(out[4], std::string("TypeError true")); });

    runTest("Stage 1 interpreter/XObject: NAN != NAN, map(gen), builtin eq, exit(42) REPL & finally", []()
            {
        auto out = runXell(
            "print(NAN == NAN)\n"
            "fn gen():\n"
            "    yield 1\n"
            "    yield 2\n"
            ";\n"
            "print(map(gen(), x => x * 10))\n"
            "print(len == len)");
        XASSERT_EQ(out[0], std::string("false"));
        XASSERT_EQ(out[1], std::string("[10, 20]"));
        XASSERT_EQ(out[2], std::string("true"));

#ifdef XELL_BINARY_PATH
        std::string xellBin = XELL_BINARY_PATH; // set by CMake: the xell built alongside
#else
        std::string xellBin = std::filesystem::exists("./build/xell") ? "./build/xell" : "./xell";
#endif
        if (std::filesystem::exists(xellBin))
        {
            // Both run through run_capture (the POSIX shell on every OS).
            // xell's path is single-quoted for the shell; its forward
            // slashes (CMake) keep it valid on Windows too.
            const std::string qbin = "'" + xellBin + "'";
            auto rout = runXell(
                "r = run_capture(\"echo 'exit(42)' | " + qbin + " > /dev/null 2>&1\")\n"
                "print(r[\"exit_code\"])");
            XASSERT_EQ(rout[0], std::string("42"));

            auto sout = runXell(
                "r = run_capture(\"f=/tmp/xell_exit_test_$$.xel; printf 'try:\\n    exit(42)\\n;\\nfinally:\\n    print(\\\"FINALLY_OK\\\")\\n;\\n' > $f && " +
                qbin + " $f; rc=$?; rm -f $f; exit $rc\")\n"
                "print(r[\"exit_code\"], trim(r[\"stdout\"]))");
            XASSERT_EQ(sout[0], std::string("42 FINALLY_OK"));
        } });
}

// ============================================================================
// Main
// ============================================================================

int main()
{
#ifdef _WIN32
    // These tests are written in POSIX sh. The default shell on Windows is
    // cmd.exe, so run them in Git for Windows' sh (the same lookup as
    // shell(sh)); the cmd default has its own tests.
    _putenv_s("XELL_SHELL", "sh");
#endif
    std::cout << "=======================================\n";
    std::cout << "   Xell Builtin Tests\n";
    std::cout << "=======================================\n";

    testStringBuiltins();
    testListBuiltins();
    testMapBuiltins();
    testMathBuiltinsBasic();
    testMathTrig();
    testMathHyperbolic();
    testHOFBuiltins();
    testContainsPolymorphic();
    testMathAndHashAuditFixes();
    testStringAndBytesAuditFixes();
    testCollectionsAuditFixes();
    testCoreUtilGenAuditFixes();
    testPhase2MissingBuiltins();
    testStage1AuditFixes();

    std::cout << "\n=======================================\n";
    std::cout << "  Results: " << g_passed << " passed, " << g_failed << " failed\n";
    std::cout << "=======================================\n";

    return g_failed == 0 ? 0 : 1;
}
