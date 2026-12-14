#pragma once

#include <string>
#include <vector>
#include <unordered_map>
#include <chrono>
#include <cstring>
#include <cerrno>
#include <cstdlib>
#include <cstdio>
#include "../lib/errors/error.hpp"

#ifdef _WIN32
#include <windows.h>
#include <atomic>
#include <algorithm>
#include <filesystem>
#include <mutex>
#include <thread>
#else
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <time.h>
#include <pthread.h>
#ifdef __linux__
#include <sys/syscall.h>
#endif

extern char **environ;
#endif

namespace xell
{
    // UTF-8 lossy decoder replacing invalid byte sequences with U+FFFD
    inline std::string decodeUtf8Lossy(const std::string &bytes)
    {
        std::string out;
        out.reserve(bytes.size());
        size_t i = 0;
        const size_t n = bytes.size();

        while (i < n)
        {
            unsigned char c = static_cast<unsigned char>(bytes[i]);
            if (c < 0x80)
            {
                out += static_cast<char>(c);
                i++;
            }
            else if ((c >> 5) == 0x06) // 110xxxxx: 2 bytes
            {
                if (i + 1 < n &&
                    (static_cast<unsigned char>(bytes[i + 1]) >> 6) == 0x02 &&
                    c >= 0xC2)
                {
                    out += bytes[i];
                    out += bytes[i + 1];
                    i += 2;
                }
                else
                {
                    out += "\xEF\xBF\xBD";
                    i++;
                }
            }
            else if ((c >> 4) == 0x0E) // 1110xxxx: 3 bytes
            {
                if (i + 2 < n &&
                    (static_cast<unsigned char>(bytes[i + 1]) >> 6) == 0x02 &&
                    (static_cast<unsigned char>(bytes[i + 2]) >> 6) == 0x02)
                {
                    unsigned char c2 = static_cast<unsigned char>(bytes[i + 1]);
                    bool valid = true;
                    if (c == 0xE0 && c2 < 0xA0) valid = false; // overlong
                    if (c == 0xED && c2 >= 0xA0) valid = false; // surrogate (0xD800..0xDFFF)
                    if (valid)
                    {
                        out += bytes[i];
                        out += bytes[i + 1];
                        out += bytes[i + 2];
                        i += 3;
                    }
                    else
                    {
                        out += "\xEF\xBF\xBD";
                        i++;
                    }
                }
                else
                {
                    out += "\xEF\xBF\xBD";
                    i++;
                }
            }
            else if ((c >> 3) == 0x1E) // 11110xxx: 4 bytes
            {
                if (i + 3 < n &&
                    (static_cast<unsigned char>(bytes[i + 1]) >> 6) == 0x02 &&
                    (static_cast<unsigned char>(bytes[i + 2]) >> 6) == 0x02 &&
                    (static_cast<unsigned char>(bytes[i + 3]) >> 6) == 0x02)
                {
                    unsigned char c2 = static_cast<unsigned char>(bytes[i + 1]);
                    bool valid = true;
                    if (c == 0xF0 && c2 < 0x90) valid = false; // overlong
                    if (c == 0xF4 && c2 > 0x8F) valid = false; // > 0x10FFFF
                    if (c > 0xF4) valid = false;
                    if (valid)
                    {
                        out += bytes[i];
                        out += bytes[i + 1];
                        out += bytes[i + 2];
                        out += bytes[i + 3];
                        i += 4;
                    }
                    else
                    {
                        out += "\xEF\xBF\xBD";
                        i++;
                    }
                }
                else
                {
                    out += "\xEF\xBF\xBD";
                    i++;
                }
            }
            else
            {
                out += "\xEF\xBF\xBD";
                i++;
            }
        }
        return out;
    }

    struct ProcessOptions
    {
        std::string stdinMode = "closed"; // "inherit" or "closed" (ignored when hasInput)
        bool hasInput = false;            // feed `input` to stdin, then close it
        std::string input;
        bool captureStdout = true;
        bool captureStderr = true;
        bool mergeStderr = false;   // stderr goes wherever stdout goes (2>&1)
        bool discardStdout = false; // stdout -> null device (when not captured)
        bool discardStderr = false; // stderr -> null device (when not captured/merged)
        bool rawOutput = false;     // keep output bytes as-is (no UTF-8 repair)
        double timeoutSeconds = 0.0;     // 0 = no timeout
        bool hasMaxOutputLimit = true;
        size_t maxOutputBytes = 16 * 1024 * 1024; // default 16 MiB
        std::string cwd = "";
        std::unordered_map<std::string, std::string> env;
    };

    struct ProcessExecutionResult
    {
        std::string stdoutStr;
        std::string stderrStr;
        int exitCode = 0;
        int signalNum = 0;
        bool timedOut = false;
        bool outputLimitExceeded = false;
        bool success = false;
    };

#ifndef _WIN32
    // The POSIX shell used for command strings ("sh -c ...").
    inline std::string findPosixShell() { return "/bin/sh"; }

    class ShellRunner
    {
    private:
        static void killProcessGroup(pid_t pid, int &status, bool ownGroup = true)
        {
            // SIGTERM to the whole process group (or just the child, when it
            // shares ours), 2 s grace, then SIGKILL.
            const pid_t target = ownGroup ? -pid : pid;
            kill(target, SIGTERM);
            auto graceStart = std::chrono::steady_clock::now();
            bool reaped = false;
            while (std::chrono::duration<double>(std::chrono::steady_clock::now() - graceStart).count() < 2.0)
            {
                pid_t r = waitpid(pid, &status, WNOHANG);
                if (r > 0 || (r < 0 && errno != EINTR))
                {
                    reaped = true;
                    break;
                }
                struct timespec ts = {0, 10000000}; // 10ms
                nanosleep(&ts, nullptr);
            }
            if (!reaped)
            {
                kill(target, SIGKILL);
                waitpid(pid, &status, 0);
            }
        }

        // Child side, after the std fds are set up: close every other
        // inherited descriptor (sockets, files, other children's pipes) so
        // nothing of the interpreter leaks into the program. Only `keep`
        // (the close-on-exec error pipe) survives until exec.
        static void closeInheritedFds(int keep, long maxFd)
        {
#if defined(__linux__) && defined(SYS_close_range)
            bool ok = true;
            if (keep > 3)
                ok = syscall(SYS_close_range, 3u, static_cast<unsigned>(keep - 1), 0u) == 0;
            if (ok && syscall(SYS_close_range, static_cast<unsigned>(keep + 1), ~0u, 0u) == 0)
                return;
#endif
            for (int fd = 3; fd < maxFd; ++fd)
                if (fd != keep)
                    close(fd);
        }

        static void closePair(int p[2])
        {
            if (p[0] >= 0)
                close(p[0]);
            if (p[1] >= 0)
                close(p[1]);
            p[0] = p[1] = -1;
        }

    public:
        static ProcessExecutionResult run(const std::vector<std::string> &argv,
                                          const ProcessOptions &opts,
                                          int line = 0)
        {
            if (argv.empty())
                throw ProcessError("Cannot execute empty command", line);

            if (!opts.cwd.empty() && access(opts.cwd.c_str(), F_OK) != 0)
                throw ProcessError("cwd directory does not exist: " + opts.cwd, line);

            const bool wantOut = opts.captureStdout;
            const bool wantErr = opts.captureStderr && !opts.mergeStderr;

            int stdinPipe[2] = {-1, -1};
            int stdoutPipe[2] = {-1, -1};
            int stderrPipe[2] = {-1, -1};
            int errPipe[2] = {-1, -1};
            auto closeAll = [&]()
            {
                closePair(stdinPipe);
                closePair(stdoutPipe);
                closePair(stderrPipe);
                closePair(errPipe);
            };

            if (opts.hasInput && pipe(stdinPipe) != 0)
                throw ProcessError("Failed to create stdin pipe: " + std::string(strerror(errno)), line);
            if (wantOut && pipe(stdoutPipe) != 0)
            {
                closeAll();
                throw ProcessError("Failed to create stdout pipe: " + std::string(strerror(errno)), line);
            }
            if (wantErr && pipe(stderrPipe) != 0)
            {
                closeAll();
                throw ProcessError("Failed to create stderr pipe: " + std::string(strerror(errno)), line);
            }
            if (pipe(errPipe) != 0)
            {
                closeAll();
                throw ProcessError("Failed to create error pipe: " + std::string(strerror(errno)), line);
            }
            fcntl(errPipe[1], F_SETFD, FD_CLOEXEC);

            // Environment: current env + overrides
            std::unordered_map<std::string, std::string> mergedEnv;
            if (environ)
            {
                for (char **e = environ; *e != nullptr; ++e)
                {
                    std::string entry(*e);
                    size_t eq = entry.find('=');
                    if (eq != std::string::npos)
                        mergedEnv[entry.substr(0, eq)] = entry.substr(eq + 1);
                }
            }
            for (const auto &[k, v] : opts.env)
                mergedEnv[k] = v;

            std::vector<std::string> envStrings;
            std::vector<char *> envp;
            envStrings.reserve(mergedEnv.size());
            envp.reserve(mergedEnv.size() + 1);
            for (const auto &[k, v] : mergedEnv)
            {
                envStrings.push_back(k + "=" + v);
                envp.push_back(const_cast<char *>(envStrings.back().c_str()));
            }
            envp.push_back(nullptr);

            // Resolve the program through PATH (the child's PATH first)
            std::string executablePath = argv[0];
            if (executablePath.find('/') == std::string::npos)
            {
                std::string pathStr;
                auto pathIt = mergedEnv.find("PATH");
                if (pathIt != mergedEnv.end())
                    pathStr = pathIt->second;
                else if (const char *pathEnv = std::getenv("PATH"))
                    pathStr = pathEnv;
                size_t pos = 0;
                while (!pathStr.empty() && pos <= pathStr.size())
                {
                    size_t sep = pathStr.find(':', pos);
                    if (sep == std::string::npos)
                        sep = pathStr.size();
                    std::string dir = pathStr.substr(pos, sep - pos);
                    if (dir.empty())
                        dir = ".";
                    std::string full = dir + "/" + executablePath;
                    struct stat st;
                    if (stat(full.c_str(), &st) == 0 && S_ISREG(st.st_mode) && access(full.c_str(), X_OK) == 0)
                    {
                        executablePath = full;
                        break;
                    }
                    if (sep == pathStr.size())
                        break;
                    pos = sep + 1;
                }
            }

            std::vector<char *> childArgv;
            childArgv.reserve(argv.size() + 1);
            for (const auto &arg : argv)
                childArgv.push_back(const_cast<char *>(arg.c_str()));
            childArgv.push_back(nullptr);

            // Everything the child needs is computed before fork().
            long maxFd = sysconf(_SC_OPEN_MAX);
            if (maxFd < 0 || maxFd > 65536)
                maxFd = 65536;
            const bool stdinNull = !opts.hasInput && opts.stdinMode == "closed";
            const bool stdoutNull = !wantOut && opts.discardStdout;
            const bool stderrNull = !wantErr && !opts.mergeStderr && opts.discardStderr;

            // A child that reads the terminal and has no timeout stays in our
            // process group, like a shell's foreground job: Ctrl-C reaches
            // it, and /dev/tty (less, sudo, ssh, an editor) works. Anything
            // else gets its own session, so a timeout or output limit can
            // kill the whole tree and it can't grab the terminal.
            const bool ownSession = !(opts.stdinMode == "inherit" && !opts.hasInput && opts.timeoutSeconds <= 0);

            pid_t pid = fork();
            if (pid < 0)
            {
                int e = errno;
                closeAll();
                throw ProcessError("fork() failed: " + std::string(strerror(e)), line);
            }

            if (pid == 0)
            {
                // ---- child
                if (ownSession)
                    setsid();
                signal(SIGPIPE, SIG_DFL);
                if (opts.hasInput)
                    dup2(stdinPipe[0], STDIN_FILENO);
                if (wantOut)
                    dup2(stdoutPipe[1], STDOUT_FILENO);
                if (wantErr)
                    dup2(stderrPipe[1], STDERR_FILENO);
                if (stdinNull || stdoutNull || stderrNull)
                {
                    int nullFd = open("/dev/null", O_RDWR);
                    if (nullFd >= 0)
                    {
                        if (stdinNull)
                            dup2(nullFd, STDIN_FILENO);
                        if (stdoutNull)
                            dup2(nullFd, STDOUT_FILENO);
                        if (stderrNull)
                            dup2(nullFd, STDERR_FILENO);
                        if (nullFd > 2)
                            close(nullFd);
                    }
                }
                if (opts.mergeStderr)
                    dup2(STDOUT_FILENO, STDERR_FILENO);
                closeInheritedFds(errPipe[1], maxFd);

                if (!opts.cwd.empty() && chdir(opts.cwd.c_str()) != 0)
                {
                    int err = errno;
                    ssize_t w = write(errPipe[1], &err, sizeof(err));
                    (void)w;
                    _exit(127);
                }
                execve(executablePath.c_str(), childArgv.data(), envp.data());
                int err = errno;
                ssize_t w = write(errPipe[1], &err, sizeof(err));
                (void)w;
                _exit(127);
            }

            // ---- parent
            close(errPipe[1]);
            errPipe[1] = -1;
            if (stdinPipe[0] >= 0) { close(stdinPipe[0]); stdinPipe[0] = -1; }
            if (stdoutPipe[1] >= 0) { close(stdoutPipe[1]); stdoutPipe[1] = -1; }
            if (stderrPipe[1] >= 0) { close(stderrPipe[1]); stderrPipe[1] = -1; }

            int childErr = 0;
            ssize_t nErr;
            do
                nErr = read(errPipe[0], &childErr, sizeof(childErr));
            while (nErr < 0 && errno == EINTR);
            close(errPipe[0]);
            errPipe[0] = -1;
            if (nErr == sizeof(childErr))
            {
                int st = 0;
                waitpid(pid, &st, 0);
                closeAll();
                throw ProcessError("Failed to execute '" + argv[0] + "': " + std::string(strerror(childErr)), line);
            }

            std::string rawStdout, rawStderr;
            bool timedOut = false;
            bool outputLimitExceeded = false;
            int status = 0;
            const bool hasTimeout = opts.timeoutSeconds > 0.0;
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::duration<double>(opts.timeoutSeconds);

            int inFd = stdinPipe[1], outFd = stdoutPipe[0], errFd = stderrPipe[0];
            stdinPipe[1] = stdoutPipe[0] = stderrPipe[0] = -1; // owned below
            size_t inOff = 0;
            if (inFd >= 0)
            {
                if (opts.input.empty())
                {
                    close(inFd);
                    inFd = -1;
                }
                else
                    fcntl(inFd, F_SETFL, O_NONBLOCK);
            }
            if (outFd >= 0)
                fcntl(outFd, F_SETFL, O_NONBLOCK);
            if (errFd >= 0)
                fcntl(errFd, F_SETFL, O_NONBLOCK);

            // A program that exits without reading its input makes write()
            // raise SIGPIPE: keep it blocked here and swallow it afterwards.
            sigset_t pipeSet, oldMask;
            sigemptyset(&pipeSet);
            sigaddset(&pipeSet, SIGPIPE);
            const bool maskPipe = inFd >= 0;
            if (maskPipe)
                pthread_sigmask(SIG_BLOCK, &pipeSet, &oldMask);

            size_t totalBytes = 0;
            auto drain = [&](int &fd, std::string &dst)
            {
                char buf[4096];
                while (true)
                {
                    ssize_t n = read(fd, buf, sizeof(buf));
                    if (n > 0)
                    {
                        totalBytes += static_cast<size_t>(n);
                        dst.append(buf, static_cast<size_t>(n));
                        if (opts.hasMaxOutputLimit && totalBytes > opts.maxOutputBytes)
                        {
                            outputLimitExceeded = true;
                            return;
                        }
                        continue;
                    }
                    if (n < 0 && errno == EINTR)
                        continue;
                    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
                        return;
                    close(fd); // EOF or error
                    fd = -1;
                    return;
                }
            };

            while ((inFd >= 0 || outFd >= 0 || errFd >= 0) && !outputLimitExceeded)
            {
                int waitMs = -1;
                if (hasTimeout)
                {
                    auto now = std::chrono::steady_clock::now();
                    if (now >= deadline)
                    {
                        timedOut = true;
                        break;
                    }
                    waitMs = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count());
                }
                pollfd pfds[3];
                int n = 0, iIn = -1, iOut = -1, iErr = -1;
                if (inFd >= 0) { iIn = n; pfds[n++] = {inFd, POLLOUT, 0}; }
                if (outFd >= 0) { iOut = n; pfds[n++] = {outFd, POLLIN, 0}; }
                if (errFd >= 0) { iErr = n; pfds[n++] = {errFd, POLLIN, 0}; }
                int ret = poll(pfds, n, waitMs);
                if (ret < 0)
                {
                    if (errno == EINTR)
                        continue;
                    break;
                }
                if (ret == 0)
                {
                    timedOut = hasTimeout;
                    if (hasTimeout)
                        break;
                    continue;
                }
                if (iIn >= 0 && pfds[iIn].revents)
                {
                    if (pfds[iIn].revents & POLLOUT)
                    {
                        ssize_t w = write(inFd, opts.input.data() + inOff, opts.input.size() - inOff);
                        if (w > 0)
                            inOff += static_cast<size_t>(w);
                        if ((w < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) ||
                            inOff >= opts.input.size())
                        {
                            close(inFd); // done, or the program stopped reading
                            inFd = -1;
                        }
                    }
                    else
                    {
                        close(inFd);
                        inFd = -1;
                    }
                }
                if (iOut >= 0 && pfds[iOut].revents)
                    drain(outFd, rawStdout);
                if (iErr >= 0 && pfds[iErr].revents && !outputLimitExceeded)
                    drain(errFd, rawStderr);
            }
            for (int *fd : {&inFd, &outFd, &errFd})
                if (*fd >= 0)
                {
                    close(*fd);
                    *fd = -1;
                }
            if (maskPipe)
            {
                sigset_t pending;
                sigpending(&pending);
                if (sigismember(&pending, SIGPIPE))
                {
                    int sig = 0;
                    sigwait(&pipeSet, &sig);
                }
                pthread_sigmask(SIG_SETMASK, &oldMask, nullptr);
            }

            // Wait for the exit (pipes may close earlier than the process).
            if (timedOut || outputLimitExceeded)
                killProcessGroup(pid, status, ownSession);
            else if (hasTimeout)
            {
                while (true)
                {
                    pid_t r = waitpid(pid, &status, WNOHANG);
                    if (r > 0)
                        break;
                    if (r < 0)
                    {
                        if (errno == EINTR)
                            continue;
                        break;
                    }
                    if (std::chrono::steady_clock::now() >= deadline)
                    {
                        timedOut = true;
                        killProcessGroup(pid, status, ownSession);
                        break;
                    }
                    struct timespec ts = {0, 10000000}; // 10ms
                    nanosleep(&ts, nullptr);
                }
            }
            else
            {
                while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
                {
                }
            }

            ProcessExecutionResult result;
            result.stdoutStr = opts.rawOutput ? std::move(rawStdout) : decodeUtf8Lossy(rawStdout);
            result.stderrStr = opts.rawOutput ? std::move(rawStderr) : decodeUtf8Lossy(rawStderr);
            result.timedOut = timedOut;
            result.outputLimitExceeded = outputLimitExceeded;
            if (WIFEXITED(status))
            {
                result.exitCode = WEXITSTATUS(status);
                result.success = result.exitCode == 0 && !timedOut && !outputLimitExceeded;
            }
            else if (WIFSIGNALED(status))
            {
                result.signalNum = WTERMSIG(status);
                result.exitCode = 128 + result.signalNum;
            }
            else
                result.exitCode = -1;
            return result;
        }
    };
#endif // !_WIN32
} // namespace xell

#ifdef _WIN32
#include "shell_runner_win.hpp"
#endif
