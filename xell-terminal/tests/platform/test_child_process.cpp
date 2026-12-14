// ChildProcess: capture, stdin, separate stderr, exit codes, missing
// program, killing a process tree, and an exited program whose background
// child still holds the output pipe. Runs on every OS (Windows: Git sh).
#include "platform/child_process.hpp"
#include <chrono>
#include <cstdio>
#include <iostream>
#include <thread>
using namespace xterm;
int fails = 0;
#define CHECK(c) do { if (!(c)) { ++fails; std::cout << "FAIL " #c " line " << __LINE__ << "\n"; } else std::cout << "ok   " #c "\n"; } while (0)
int main()
{
    std::string out, err;
    CHECK(ChildProcess::runShell("printf 'a\\nb'; echo E >&2; exit 3", "", out) == 3);
    CHECK(out == "a\nbE\n" || out == "E\na\nb");
    CHECK(ChildProcess::runShell("cat; echo x >&2", "hello", out, &err) == 0);
    CHECK(out == "hello" && err == "x\n");
    { std::string pwd; CHECK(ChildProcess::runShell("cd / && pwd", "", pwd) == 0 && pwd == "/\n"); }
    {
        ChildProcess p; ChildProcess::Options o; o.argv = {"definitely-not-a-program-xyz"};
        CHECK(!p.start(o));
    }
    {   // kill a tree: sh starts a sleeper child; killTree ends both
        ChildProcess p; ChildProcess::Options o; o.argv = ChildProcess::shellArgv("sleep 30 & echo started; wait");
        CHECK(p.start(o));
        char b[64]; auto n = p.readOut(b, sizeof b, 2000);
        CHECK(n > 0);
        auto t0 = std::chrono::steady_clock::now();
        p.killTree();
        while (p.readOut(b, sizeof b, 2000) > 0) {}
        int code = p.wait();
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        CHECK(ms < 1500);
        (void)code;
    }
    {   // streaming with exited parent but background child holding pipe
        ChildProcess p; ChildProcess::Options o; o.argv = ChildProcess::shellArgv("echo hi; (sleep 3 &) ; exit 7");
        CHECK(p.start(o));
        char b[64]; std::string got; int code = -2;
        auto t0 = std::chrono::steady_clock::now();
        while (true) {
            auto n = p.readOut(b, sizeof b, 50);
            if (n > 0) { got.append(b, n); continue; }
            if (n < 0) break;
            if (p.tryWait(code)) break;
        }
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        CHECK(got == "hi\n");
        CHECK(p.wait() == 7);
        CHECK(ms < 1500);
    }
    {   // stdin interaction
        ChildProcess p; ChildProcess::Options o; o.argv = ChildProcess::shellArgv("read x; echo got:$x");
        CHECK(p.start(o));
        CHECK(p.writeIn("abc\n"));
        std::string got; char b[64]; std::ptrdiff_t n;
        while ((n = p.readOut(b, sizeof b, 2000)) > 0) got.append(b, n);
        CHECK(got == "got:abc\n");
        CHECK(p.wait() == 0);
    }
    std::cout << (fails ? "FAILED\n" : "ALL OK\n");
    return fails != 0;
}
