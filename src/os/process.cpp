// =============================================================================
// process.cpp — Subprocess execution for Xell
// =============================================================================
//
// Two modes:
//   run()         — inherits stdin/stdout/stderr, returns exit code
//   run_capture() — captures stdout + stderr into strings
//
// Unix:    pipe() + fork() + dup2() + execl("/bin/sh", ...)
// Windows: CreateProcess with STARTUPINFO pipe redirection
//
// =============================================================================

#include "os.hpp"
#include "../lib/errors/error.hpp"

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <array>
#include <thread>

#ifdef _WIN32
// ======================= WINDOWS IMPLEMENTATION =============================
#include <windows.h>
#include "../shell/shell_runner.hpp"

namespace xell
{
    namespace os
    {

        // MSVC argv quoting (CommandLineToArgvW rules).
        static std::string quoteWinArg(const std::string &a)
        {
            if (!a.empty() && a.find_first_of(" \t\"") == std::string::npos)
                return a;
            std::string out = "\"";
            size_t backslashes = 0;
            for (char c : a)
            {
                if (c == '\\')
                {
                    ++backslashes;
                    continue;
                }
                if (c == '"')
                    out.append(backslashes * 2 + 1, '\\');
                else
                    out.append(backslashes, '\\');
                backslashes = 0;
                out += c;
            }
            out.append(backslashes * 2, '\\');
            out += '"';
            return out;
        }

        int run_argv(const std::vector<std::string> &argv)
        {
            if (argv.empty())
                return 127;
            std::string line;
            std::string base = argv[0];
            size_t slash = base.find_last_of("/\\");
            if (slash != std::string::npos)
                base = base.substr(slash + 1);
            for (char &c : base)
                c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
            if ((base == "cmd" || base == "cmd.exe") && argv.size() >= 2)
            {
                // cmd.exe parses its own command line: "/s /c "<line>"".
                line = quoteWinArg(argv[0]);
                for (size_t i = 1; i + 1 < argv.size(); ++i)
                    line += " " + argv[i];
                line += " \"" + argv.back() + "\"";
            }
            else
            {
                for (size_t i = 0; i < argv.size(); ++i)
                    line += (i ? " " : "") + quoteWinArg(argv[i]);
            }
            std::vector<char> buf(line.begin(), line.end());
            buf.push_back('\0');
            STARTUPINFOA si;
            PROCESS_INFORMATION pi;
            ZeroMemory(&si, sizeof(si));
            si.cb = sizeof(si);
            ZeroMemory(&pi, sizeof(pi));
            if (!CreateProcessA(NULL, buf.data(), NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
                return 127;
            WaitForSingleObject(pi.hProcess, INFINITE);
            DWORD exitCode = 0;
            GetExitCodeProcess(pi.hProcess, &exitCode);
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
            return static_cast<int>(exitCode);
        }

        // Command strings are POSIX sh on every OS (Git for Windows' sh, see
        // findPosixShell); without one installed, fall back to cmd.exe.
        static std::vector<std::string> shellArgv(const std::string &command)
        {
            if (!findPosixShell().empty())
                return {"/bin/sh", "-c", command};
            const char *comspec = std::getenv("COMSPEC");
            return {comspec && *comspec ? comspec : "cmd.exe", "/d", "/c", command};
        }

        int run(const std::string &command)
        {
            ProcessOptions o;
            o.stdinMode = "inherit";
            o.captureStdout = false;
            o.captureStderr = false;
            o.hasMaxOutputLimit = false;
            return ShellRunner::run(shellArgv(command), o).exitCode;
        }

        ProcessResult run_capture(const std::string &command)
        {
            ProcessOptions o;
            o.stdinMode = "inherit";
            o.hasMaxOutputLimit = false;
            auto r = ShellRunner::run(shellArgv(command), o);
            return {r.exitCode, std::move(r.stdoutStr), std::move(r.stderrStr)};
        }

        int get_pid()
        {
            return static_cast<int>(GetCurrentProcessId());
        }

        std::string executable_path()
        {
            wchar_t buf[32768];
            DWORD n = GetModuleFileNameW(nullptr, buf, 32768);
            if (n == 0 || n >= 32768)
                return {};
            int len = WideCharToMultiByte(CP_UTF8, 0, buf, (int)n, nullptr, 0, nullptr, nullptr);
            std::string out(len, '\0');
            WideCharToMultiByte(CP_UTF8, 0, buf, (int)n, &out[0], len, nullptr, nullptr);
            return out;
        }

    } // namespace os
} // namespace xell

#else
// ======================== UNIX IMPLEMENTATION ===============================
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <signal.h>
#include <poll.h>

namespace xell
{
    namespace os
    {

        int run_argv(const std::vector<std::string> &argv)
        {
            if (argv.empty())
                return 127;
            pid_t pid = fork();
            if (pid < 0)
                throw ProcessError("fork() failed for: " + argv[0], 0);
            if (pid == 0)
            {
                std::vector<char *> args;
                for (const auto &a : argv)
                    args.push_back(const_cast<char *>(a.c_str()));
                args.push_back(nullptr);
                execvp(args[0], args.data());
                _exit(127);
            }
            int status = 0;
            if (waitpid(pid, &status, 0) < 0)
                throw ProcessError("waitpid() failed for: " + argv[0], 0);
            if (WIFEXITED(status))
                return WEXITSTATUS(status);
            if (WIFSIGNALED(status))
                return -WTERMSIG(status);
            return -1;
        }

        int run(const std::string &command)
        {
            pid_t pid = fork();
            if (pid < 0)
                throw ProcessError("fork() failed for command: " + command, 0);

            if (pid == 0)
            {
                // Child process — execute via /bin/sh
                execl("/bin/sh", "sh", "-c", command.c_str(), nullptr);
                // If execl returns, it failed
                _exit(127);
            }

            // Parent — wait for child
            int status = 0;
            if (waitpid(pid, &status, 0) < 0)
                throw ProcessError("waitpid() failed for command: " + command, 0);

            if (WIFEXITED(status))
                return WEXITSTATUS(status);
            if (WIFSIGNALED(status))
                return -WTERMSIG(status); // negative = killed by signal

            return -1;
        }

        ProcessResult run_capture(const std::string &command)
        {
            // Create pipes: stdout and stderr
            int stdoutPipe[2], stderrPipe[2];

            if (pipe(stdoutPipe) != 0)
                throw ProcessError("pipe() failed for stdout", 0);
            if (pipe(stderrPipe) != 0)
            {
                close(stdoutPipe[0]);
                close(stdoutPipe[1]);
                throw ProcessError("pipe() failed for stderr", 0);
            }

            pid_t pid = fork();
            if (pid < 0)
            {
                close(stdoutPipe[0]);
                close(stdoutPipe[1]);
                close(stderrPipe[0]);
                close(stderrPipe[1]);
                throw ProcessError("fork() failed for command: " + command, 0);
            }

            if (pid == 0)
            {
                // ---- Child process ----
                // Redirect stdout to pipe
                close(stdoutPipe[0]); // close read end
                dup2(stdoutPipe[1], STDOUT_FILENO);
                close(stdoutPipe[1]);

                // Redirect stderr to pipe
                close(stderrPipe[0]); // close read end
                dup2(stderrPipe[1], STDERR_FILENO);
                close(stderrPipe[1]);

                execl("/bin/sh", "sh", "-c", command.c_str(), nullptr);
                _exit(127);
            }

            // ---- Parent process ----
            // Close write ends
            close(stdoutPipe[1]);
            close(stderrPipe[1]);

            // Read stdout and stderr concurrently using poll() to prevent pipe deadlock
            std::string stdoutStr, stderrStr;
            char buffer[4096];
            struct pollfd fds[2];
            fds[0].fd = stdoutPipe[0];
            fds[0].events = POLLIN;
            fds[1].fd = stderrPipe[0];
            fds[1].events = POLLIN;
            int openCount = 2;

            while (openCount > 0)
            {
                int ret = poll(fds, 2, -1);
                if (ret < 0)
                {
                    if (errno == EINTR)
                        continue;
                    break;
                }
                for (int i = 0; i < 2; i++)
                {
                    if (fds[i].fd < 0)
                        continue;
                    if (fds[i].revents & (POLLIN | POLLHUP | POLLERR))
                    {
                        ssize_t n = read(fds[i].fd, buffer, sizeof(buffer));
                        if (n > 0)
                        {
                            if (i == 0)
                                stdoutStr.append(buffer, static_cast<size_t>(n));
                            else
                                stderrStr.append(buffer, static_cast<size_t>(n));
                        }
                        else if (n == 0 || (n < 0 && errno != EINTR))
                        {
                            close(fds[i].fd);
                            fds[i].fd = -1;
                            openCount--;
                        }
                    }
                }
            }
            if (fds[0].fd >= 0)
                close(fds[0].fd);
            if (fds[1].fd >= 0)
                close(fds[1].fd);

            // Wait for child
            int status = 0;
            waitpid(pid, &status, 0);

            int exitCode = 0;
            if (WIFEXITED(status))
                exitCode = WEXITSTATUS(status);
            else if (WIFSIGNALED(status))
                exitCode = -WTERMSIG(status);
            else
                exitCode = -1;

            return {exitCode, std::move(stdoutStr), std::move(stderrStr)};
        }

        int get_pid()
        {
            return static_cast<int>(getpid());
        }

        std::string executable_path()
        {
#if defined(__APPLE__)
            char buf[4096];
            uint32_t size = sizeof(buf);
            if (_NSGetExecutablePath(buf, &size) != 0)
                return {};
            char *real = ::realpath(buf, nullptr);
            std::string out = real ? real : buf;
            free(real);
            return out;
#else
            char buf[4096];
            ssize_t n = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
            return n > 0 ? std::string(buf, static_cast<size_t>(n)) : std::string();
#endif
        }

    } // namespace os
} // namespace xell

#endif // _WIN32
