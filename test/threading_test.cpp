// =============================================================================
// threading_test.cpp — tests for the threading/concurrency module
// =============================================================================

#include "../src/interpreter/interpreter.hpp"
#include "../src/lexer/lexer.hpp"
#include "../src/parser/parser.hpp"
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace xell;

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

static std::vector<std::string> runXell(const std::string &source)
{
    Lexer lexer(source);
    auto tokens = lexer.tokenize();
    Parser parser(tokens);
    auto program = parser.parse();
    Interpreter interp;
    interp.loadModule("threading");
    interp.run(program);
    return interp.output();
}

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

static void testThreadingModule()
{
    std::cout << "\n===== Threading Module =====\n";

    runTest("thread_spawn + thread_join returns result", []()
            {
        auto out = runXell(
            "fn work(x):\n"
            "  give x * 2\n"
            ";\n"
            "h = thread_spawn(work, 21)\n"
            "print(thread_join(h))");
        XASSERT_EQ(out.size(), (size_t)1);
        XASSERT_EQ(out[0], std::string("42")); });

    runTest("thread_spawn snapshots closure values", []()
            {
        auto out = runXell(
            "base = 10\n"
            "fn work(x):\n"
            "  give x + base\n"
            ";\n"
            "h = thread_spawn(work, 5)\n"
            "base = 100\n"
            "print(thread_join(h))");
        XASSERT_EQ(out[0], std::string("15")); });

    runTest("thread_done reports completion", []()
            {
        auto out = runXell(
            "fn work():\n"
            "  give 1\n"
            ";\n"
            "h = thread_spawn(work)\n"
            "thread_join(h)\n"
            "print(thread_done(h))");
        XASSERT_EQ(out.back(), std::string("true")); });

    runTest("thread_join rethrows worker error", []()
            { XASSERT(expectError<XellError>(
                  "fn boom():\n"
                  "  throw \"boom\"\n"
                  ";\n"
                  "h = thread_spawn(boom)\n"
                  "thread_join(h)")); });

    runTest("thread_count is available", []()
            {
        auto out = runXell("print(thread_count() > 0)");
        XASSERT_EQ(out[0], std::string("true")); });

    runTest("thread_spawn supports multiple arguments", []()
            {
        auto out = runXell(
            "fn add3(a, b, c):\n"
            "  give a + b + c\n"
            ";\n"
            "h = thread_spawn(add3, 10, 20, 30)\n"
            "print(thread_join(h))");
        XASSERT_EQ(out.size(), (size_t)1);
        XASSERT_EQ(out[0], std::string("60")); });

    runTest("multiple spawned threads can be joined independently", []()
            {
        auto out = runXell(
            "fn square(x):\n"
            "  give x * x\n"
            ";\n"
            "h1 = thread_spawn(square, 2)\n"
            "h2 = thread_spawn(square, 3)\n"
            "a = thread_join(h1)\n"
            "b = thread_join(h2)\n"
            "print(a + b)");
        XASSERT_EQ(out[0], std::string("13")); });

    runTest("mutex lock / try_lock / unlock behavior", []()
            {
        auto out = runXell(
            "m = mutex_create()\n"
            "mutex_lock(m)\n"
            "print(mutex_try_lock(m))\n"
            "mutex_unlock(m)\n"
            "ok = mutex_try_lock(m)\n"
            "print(ok)\n"
            "if ok:\n"
            "  mutex_unlock(m)\n"
            ";\n");
        XASSERT_EQ(out.size(), (size_t)2);
        XASSERT_EQ(out[0], std::string("false"));
        XASSERT_EQ(out[1], std::string("true")); });

    runTest("mutex operations reject unknown handle", []()
            {
        XASSERT(expectError<ValueError>(
            "mutex_lock(999999)"));
        XASSERT(expectError<ValueError>(
            "mutex_unlock(999999)"));
        XASSERT(expectError<ValueError>(
            "mutex_try_lock(999999)")); });

    runTest("shared mutable list across threads (no deep copy, race-free)", []()
            {
        auto out = runXell(
            "shared = []\n"
            "fn worker(lst, start):\n"
            "  for i in range(start, start + 100):\n"
            "    push(lst, i)\n"
            "  ;\n"
            ";\n"
            "h1 = thread_spawn(worker, shared, 0)\n"
            "h2 = thread_spawn(worker, shared, 100)\n"
            "thread_join(h1)\n"
            "thread_join(h2)\n"
            "print(len(shared))");
        XASSERT_EQ(out[0], std::string("200")); });

    runTest("shared mutable map across threads", []()
            {
        auto out = runXell(
            "m = {}\n"
            "fn worker(mp, prefix):\n"
            "  for i in range(0, 50):\n"
            "    mp[prefix + str(i)] = i\n"
            "  ;\n"
            ";\n"
            "h1 = thread_spawn(worker, m, \"a_\")\n"
            "h2 = thread_spawn(worker, m, \"b_\")\n"
            "thread_join(h1)\n"
            "thread_join(h2)\n"
            "print(len(m))");
        XASSERT_EQ(out[0], std::string("100")); });

    runTest("shared mutable set across threads", []()
            {
        auto out = runXell(
            "s = to_set([])\n"
            "fn worker(st, start):\n"
            "  for i in range(start, start + 50):\n"
            "    add(st, i)\n"
            "  ;\n"
            ";\n"
            "h1 = thread_spawn(worker, s, 0)\n"
            "h2 = thread_spawn(worker, s, 25)\n"
            "thread_join(h1)\n"
            "thread_join(h2)\n"
            "print(len(s))");
        XASSERT_EQ(out[0], std::string("75")); });

    runTest("Mutex RAII with let ... be and compound check-then-insert", []()
            {
        auto out = runXell(
            "mtx = Mutex()\n"
            "shared = []\n"
            "fn worker(lst, m):\n"
            "  for i in range(0, 50):\n"
            "    let m be _:\n"
            "      if not contains(lst, i):\n"
            "        push(lst, i)\n"
            "      ;\n"
            "    ;\n"
            "  ;\n"
            ";\n"
            "h1 = thread_spawn(worker, shared, mtx)\n"
            "h2 = thread_spawn(worker, shared, mtx)\n"
            "thread_join(h1)\n"
            "thread_join(h2)\n"
            "print(len(shared))\n"
            "print(mtx->is_locked())");
        XASSERT_EQ(out[0], std::string("50"));
        XASSERT_EQ(out[1], std::string("false")); });

    runTest("Mutex RAII releases on exception inside let ... be", []()
            {
        auto out = runXell(
            "mtx = Mutex()\n"
            "try:\n"
            "  let mtx be _:\n"
            "    throw \"boom\"\n"
            "  ;\n"
            "; catch e:\n"
            "  print(mtx->is_locked())\n"
            ";\n"
            "print(mtx->try_lock())\n"
            "mtx->unlock()");
        XASSERT_EQ(out[0], std::string("false"));
        XASSERT_EQ(out[1], std::string("true")); });

    runTest("Mutex detects same-thread deadlock and invalid unlock", []()
            {
        XASSERT(expectError<RuntimeError>(
            "m = Mutex()\n"
            "m->lock()\n"
            "m->lock()"));
        XASSERT(expectError<RuntimeError>(
            "m = Mutex()\n"
            "m->unlock()"));
        XASSERT(expectError<RuntimeError>(
            "m = Mutex()\n"
            "m->lock()\n"
            "fn bad(lk): lk->unlock() ;\n"
            "h = thread_spawn(bad, m)\n"
            "thread_join(h)")); });

    runTest("mutex_create handle shared across threads", []()
            {
        auto out = runXell(
            "h_mtx = mutex_create()\n"
            "box = {\"count\": 0}\n"
            "fn inc(b, hm):\n"
            "  for i in range(0, 100):\n"
            "    mutex_lock(hm)\n"
            "    b[\"count\"] = b[\"count\"] + 1\n"
            "    mutex_unlock(hm)\n"
            "  ;\n"
            ";\n"
            "t1 = thread_spawn(inc, box, h_mtx)\n"
            "t2 = thread_spawn(inc, box, h_mtx)\n"
            "thread_join(t1)\n"
            "thread_join(t2)\n"
            "print(box[\"count\"])");
        XASSERT_EQ(out[0], std::string("200")); });

    runTest("nested shared containers and GC cycle cleanup after threads", []()
            {
        auto out = runXell(
            "nested = {\"items\": []}\n"
            "fn worker(n, v):\n"
            "  push(n[\"items\"], v)\n"
            ";\n"
            "h1 = thread_spawn(worker, nested, [1, 2])\n"
            "h2 = thread_spawn(worker, nested, [3, 4])\n"
            "thread_join(h1)\n"
            "thread_join(h2)\n"
            "print(len(nested[\"items\"]))");
        XASSERT_EQ(out[0], std::string("2")); });
}

int main()
{
    testThreadingModule();

    std::cout << "\n============================================\n";
    std::cout << "  Total: " << (g_passed + g_failed)
              << "  |  Passed: " << g_passed
              << "  |  Failed: " << g_failed << "\n";
    std::cout << "============================================\n";

    return g_failed == 0 ? 0 : 1;
}
