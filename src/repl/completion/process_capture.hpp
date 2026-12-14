#pragma once

// =============================================================================
// process_capture.hpp — Run a program (no shell) and read its stdout lines
// =============================================================================
// Used by completion spec generators ("git branch --format=..."). Bounded by
// a timeout and an output cap so a slow program can never hang the prompt.
// =============================================================================

#include <string>
#include <vector>

#ifdef _WIN32
#include <cstdio>
#else
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>
#include <chrono>
#endif

namespace xell
{
namespace completion
{

    inline std::vector<std::string> splitLines(const std::string &out)
    {
        std::vector<std::string> lines;
        size_t start = 0;
        while (start < out.size())
        {
            size_t end = out.find('\n', start);
            if (end == std::string::npos)
                end = out.size();
            std::string l = out.substr(start, end - start);
            while (!l.empty() && (l.back() == '\r' || l.back() == ' ' || l.back() == '\t'))
                l.pop_back();
            size_t b = l.find_first_not_of(" \t");
            if (b != std::string::npos)
                lines.push_back(l.substr(b));
            start = end + 1;
        }
        return lines;
    }

    /// stdout of `argv` (argv[0] looked up on PATH). Empty on any failure.
    inline std::vector<std::string> captureLines(const std::vector<std::string> &argv, int timeoutMs = 1500,
                                                 size_t maxBytes = 1 << 20)
    {
        if (argv.empty())
            return {};
#ifdef _WIN32
        std::string cmd;
        for (const auto &a : argv)
        {
            if (!cmd.empty())
                cmd += ' ';
            if (a.find_first_of(" \t\"") == std::string::npos)
                cmd += a;
            else
            {
                cmd += '"';
                for (char c : a)
                {
                    if (c == '"')
                        cmd += '\\';
                    cmd += c;
                }
                cmd += '"';
            }
        }
        cmd += " 2>NUL";
        (void)timeoutMs;
        std::string out;
        if (FILE *f = _popen(cmd.c_str(), "r"))
        {
            char buf[4096];
            size_t n;
            while ((n = fread(buf, 1, sizeof(buf), f)) > 0 && out.size() < maxBytes)
                out.append(buf, n);
            _pclose(f);
        }
        return splitLines(out);
#else
        int fds[2];
        if (pipe(fds) != 0)
            return {};
        pid_t pid = fork();
        if (pid < 0)
        {
            close(fds[0]);
            close(fds[1]);
            return {};
        }
        if (pid == 0)
        {
            dup2(fds[1], STDOUT_FILENO);
            int devnull = open("/dev/null", O_RDWR);
            if (devnull >= 0)
            {
                dup2(devnull, STDIN_FILENO);
                dup2(devnull, STDERR_FILENO);
            }
            close(fds[0]);
            close(fds[1]);
            std::vector<char *> args;
            for (const auto &a : argv)
                args.push_back(const_cast<char *>(a.c_str()));
            args.push_back(nullptr);
            execvp(args[0], args.data());
            _exit(127);
        }
        close(fds[1]);
        std::string out;
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        bool timedOut = false;
        while (true)
        {
            auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
            if (left <= 0)
            {
                timedOut = true;
                break;
            }
            pollfd p{fds[0], POLLIN, 0};
            int r = poll(&p, 1, static_cast<int>(left));
            if (r <= 0)
            {
                timedOut = (r == 0);
                break;
            }
            char buf[4096];
            ssize_t n = read(fds[0], buf, sizeof(buf));
            if (n <= 0)
                break;
            out.append(buf, static_cast<size_t>(n));
            if (out.size() >= maxBytes)
                break;
        }
        close(fds[0]);
        if (timedOut)
            kill(pid, SIGKILL);
        int status = 0;
        waitpid(pid, &status, 0);
        if (timedOut || !WIFEXITED(status) || WEXITSTATUS(status) != 0)
            return {};
        return splitLines(out);
#endif
    }

} // namespace completion
} // namespace xell
