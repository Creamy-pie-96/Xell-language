#pragma once

// =============================================================================
// repl_panel.hpp — REPL Integration Panel for the Xell Terminal IDE
// =============================================================================
// Phase 4: Run selection in REPL, run file, variable inspector, inline eval.
//
// Three sub-panels:
//   1. TERMINAL — interactive REPL with command input + scrollback output
//   2. OUTPUT   — file execution output (Ctrl+Shift+B)
//   3. VARIABLES — live variable inspector from REPL session
//
// Integration with editor:
//   - Ctrl+Enter      → run selected code in REPL
//   - Ctrl+Shift+B    → run current file
//   - Ctrl+Shift+E    → inline evaluate line → ghost text
// =============================================================================

#include <string>
#include <vector>
#include <deque>
#include <functional>
#include <filesystem>
#include <cstdio>
#include <array>
#include "ui_button.hpp"
#include <memory>
#include <sstream>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include "../settings/keymap_manager.hpp"
#include <fstream>
#include <atomic>
#include <thread>
#include <mutex>
#include "../terminal/types.hpp"
#include "../theme/theme_loader.hpp"
#include "../renderer/ui_renderer.hpp"
#include "panel.hpp"
#include "terminal_view.hpp"
#include "terminal_manager.hpp"

#ifdef _WIN32
#define popen _popen
#define pclose _pclose
#include <sys/types.h>
#else
#include <sys/wait.h>
#include <sys/select.h>
#include <unistd.h>
#include <signal.h>
#include <fcntl.h>
#include <poll.h>
#endif

namespace xterm
{

    // ─── REPL Output line ────────────────────────────────────────────────

    struct REPLLine
    {
        std::string text;
        enum Kind
        {
            INPUT,
            OUTPUT,
            ERROR,
            INFO,
            PROMPT
        } kind = OUTPUT;
    };

    // ─── Variable entry (for inspector) ──────────────────────────────────

    struct VarEntry
    {
        std::string name;
        std::string type;
        std::string value;      // preview string (runtime)
        std::string scope;      // "global", "fn:greet", "class:Dog", etc.
        std::string lines;      // "5" or "5-12" (line range)
        std::string kind;       // "variable", "function", "class", "module", etc.
        std::string sourceFile; // originating file for imported symbols (empty = current file)
        bool expanded = false;
        std::vector<std::string> lifecycleCache; // cached lifecycle events for this variable
    };

    // ─── Active bottom tab ───────────────────────────────────────────────

    enum class BottomTab
    {
        TERMINAL,
        OUTPUT,
        DIAGNOSTICS,
        VARIABLES,
        OBJECTS,
        LIFECYCLE,
        TIMELINE,
        CALLSTACK,
        HELP,
    };

    // ─── Shell output capture utility ────────────────────────────────────

    // Atomic PID of the currently running child process (0 if none).
    // Used by killRunningProcess() to send SIGKILL for emergency stop.
    static inline std::atomic<pid_t> runningChildPid_{0};

    // Stdin write fd for the running child process (for interactive input).
    // -1 when no process is running. Set during runCommandStreaming, used by sendInput().
    static inline std::atomic<int> childStdinFd_{-1};
    static inline std::mutex stdinMutex_;

    static inline std::string captureCommand(const std::string &cmd, int &exitCode)
    {
        std::string result;
        int pipeOut[2];
        int pipeIn[2]; // stdin pipe: parent closes write end immediately
        if (pipe(pipeOut) != 0)
        {
            exitCode = -1;
            return "[failed to create pipe]";
        }
        if (pipe(pipeIn) != 0)
        {
            close(pipeOut[0]);
            close(pipeOut[1]);
            exitCode = -1;
            return "[failed to create stdin pipe]";
        }
        pid_t pid = fork();
        if (pid < 0)
        {
            close(pipeOut[0]);
            close(pipeOut[1]);
            close(pipeIn[0]);
            close(pipeIn[1]);
            exitCode = -1;
            return "[failed to fork]";
        }
        if (pid == 0)
        {
            // Child — create new process group so we can kill all descendants
            setsid();
            close(pipeOut[0]);
            close(pipeIn[1]);              // close write end of stdin pipe
            dup2(pipeIn[0], STDIN_FILENO); // child reads from stdin pipe
            dup2(pipeOut[1], STDOUT_FILENO);
            dup2(pipeOut[1], STDERR_FILENO);
            close(pipeIn[0]);
            close(pipeOut[1]);
            execl("/bin/sh", "sh", "-c", cmd.c_str(), nullptr);
            _exit(127);
        }
        // Parent (non-interactive helper: do not touch global runningChildPid_ / childStdinFd_)
        close(pipeOut[1]);
        close(pipeIn[0]);
        close(pipeIn[1]);

        char buf[4096];
        ssize_t n;
        while ((n = read(pipeOut[0], buf, sizeof(buf))) > 0)
            result.append(buf, n);
        close(pipeOut[0]);

        int status = 0;
        waitpid(pid, &status, 0);
        exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : -1;

        // Strip trailing newline
        while (!result.empty() && (result.back() == '\n' || result.back() == '\r'))
            result.pop_back();
        return result;
    }

    /// Send input to the running child process's stdin.
    /// Returns true if input was sent, false if no process is running.
    static inline bool sendInput(const std::string &input)
    {
        std::lock_guard<std::mutex> lock(stdinMutex_);
        int fd = childStdinFd_.load();
        if (fd < 0)
            return false;
        std::string data = input + "\n";
        ssize_t written = write(fd, data.c_str(), data.size());
        return written > 0;
    }

    /// Kill the running child process (emergency stop)
    /// Returns true if a process was actually killed.
    static inline bool killRunningProcess()
    {
        pid_t pid = runningChildPid_.load();
        if (pid > 0)
        {
            // Kill the entire session group (setsid was called in child)
            // -pid kills the process group led by pid
            kill(-pid, SIGTERM); // Try graceful first
            kill(pid, SIGTERM);
            // Give a tiny moment, then SIGKILL
            usleep(50000); // 50ms
            kill(-pid, SIGKILL);
            int ret = kill(pid, SIGKILL);
            // Reap to prevent zombie
            int status = 0;
            waitpid(pid, &status, WNOHANG);
            runningChildPid_.store(0);
            return true; // we attempted kill on a real PID
        }
        return false; // nothing was running
    }

    // Pipe a string to a command's stdin and capture its stdout+stderr.
    // No temp files, no shell escaping — pure pipe I/O.
    static inline std::string captureCommandWithStdin(
        const std::string &cmd, const std::string &input, int &exitCode)
    {
        std::string result;
        int pipeIn[2], pipeOut[2];
        if (pipe(pipeIn) != 0)
        {
            exitCode = -1;
            return "[failed to create pipes]";
        }
        if (pipe(pipeOut) != 0)
        {
            close(pipeIn[0]);
            close(pipeIn[1]);
            exitCode = -1;
            return "[failed to create pipes]";
        }
        pid_t pid = fork();
        if (pid < 0)
        {
            close(pipeIn[0]);
            close(pipeIn[1]);
            close(pipeOut[0]);
            close(pipeOut[1]);
            exitCode = -1;
            return "[failed to fork]";
        }
        if (pid == 0)
        {
            // Child: wire up stdin/stdout/stderr
            close(pipeIn[1]);
            close(pipeOut[0]);
            dup2(pipeIn[0], STDIN_FILENO);
            dup2(pipeOut[1], STDOUT_FILENO);
            dup2(pipeOut[1], STDERR_FILENO);
            close(pipeIn[0]);
            close(pipeOut[1]);
            execl("/bin/sh", "sh", "-c", cmd.c_str(), nullptr);
            _exit(127);
        }
        // Parent: multiplex writing input and reading output via poll() to avoid pipe deadlock
        close(pipeIn[0]);
        close(pipeOut[1]);

        int inFlags = fcntl(pipeIn[1], F_GETFL, 0);
        if (inFlags >= 0)
            fcntl(pipeIn[1], F_SETFL, inFlags | O_NONBLOCK);
        int outFlags = fcntl(pipeOut[0], F_GETFL, 0);
        if (outFlags >= 0)
            fcntl(pipeOut[0], F_SETFL, outFlags | O_NONBLOCK);

        size_t sent = 0;
        bool inOpen = !input.empty();
        if (!inOpen)
            close(pipeIn[1]);
        bool outOpen = true;
        char buf[4096];

        while (inOpen || outOpen)
        {
            struct pollfd pfds[2]{};
            nfds_t nfds = 0;
            if (inOpen)
            {
                pfds[nfds].fd = pipeIn[1];
                pfds[nfds].events = POLLOUT;
                nfds++;
            }
            if (outOpen)
            {
                pfds[nfds].fd = pipeOut[0];
                pfds[nfds].events = POLLIN;
                nfds++;
            }
            int ret = ::poll(pfds, nfds, -1);
            if (ret < 0)
            {
                if (errno == EINTR)
                    continue;
                break;
            }
            for (nfds_t i = 0; i < nfds; i++)
            {
                if (inOpen && pfds[i].fd == pipeIn[1])
                {
                    if (pfds[i].revents & (POLLERR | POLLHUP | POLLNVAL))
                    {
                        close(pipeIn[1]);
                        inOpen = false;
                    }
                    else if (pfds[i].revents & POLLOUT)
                    {
                        ssize_t n = write(pipeIn[1], input.data() + sent, input.size() - sent);
                        if (n > 0)
                        {
                            sent += (size_t)n;
                            if (sent >= input.size())
                            {
                                close(pipeIn[1]);
                                inOpen = false;
                            }
                        }
                        else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
                        {
                            // try again on next poll
                        }
                        else
                        {
                            close(pipeIn[1]);
                            inOpen = false;
                        }
                    }
                }
                else if (outOpen && pfds[i].fd == pipeOut[0])
                {
                    if (pfds[i].revents & (POLLIN | POLLHUP))
                    {
                        while (true)
                        {
                            ssize_t n = read(pipeOut[0], buf, sizeof(buf));
                            if (n > 0)
                                result.append(buf, n);
                            else if (n == 0)
                            {
                                close(pipeOut[0]);
                                outOpen = false;
                                break;
                            }
                            else if (errno == EAGAIN || errno == EWOULDBLOCK)
                                break;
                            else if (errno == EINTR)
                                continue;
                            else
                            {
                                close(pipeOut[0]);
                                outOpen = false;
                                break;
                            }
                        }
                    }
                    else if (pfds[i].revents & (POLLERR | POLLNVAL))
                    {
                        close(pipeOut[0]);
                        outOpen = false;
                    }
                }
            }
        }
        if (inOpen)
            close(pipeIn[1]);
        if (outOpen)
            close(pipeOut[0]);

        int status = 0;
        waitpid(pid, &status, 0);
        exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : -1;

        while (!result.empty() && (result.back() == '\n' || result.back() == '\r'))
            result.pop_back();
        return result;
    }

    // ─── captureCommandSplitOutput ──────────────────────────────────────
    // Like captureCommandWithStdin, but captures stdout and stderr separately.
    // Used by --check-symbols: symbols on stdout, diagnostics on stderr.
    static inline std::string captureCommandSplitOutput(
        const std::string &cmd, const std::string &input, int &exitCode,
        std::string &stdoutStr, std::string &stderrStr)
    {
        stdoutStr.clear();
        stderrStr.clear();
        int pipeIn[2], pipeOut[2], pipeErr[2];
        if (pipe(pipeIn) != 0)
        {
            exitCode = -1;
            return "[failed to create pipes]";
        }
        if (pipe(pipeOut) != 0)
        {
            close(pipeIn[0]);
            close(pipeIn[1]);
            exitCode = -1;
            return "[failed to create pipes]";
        }
        if (pipe(pipeErr) != 0)
        {
            close(pipeIn[0]);
            close(pipeIn[1]);
            close(pipeOut[0]);
            close(pipeOut[1]);
            exitCode = -1;
            return "[failed to create pipes]";
        }
        pid_t pid = fork();
        if (pid < 0)
        {
            close(pipeIn[0]);
            close(pipeIn[1]);
            close(pipeOut[0]);
            close(pipeOut[1]);
            close(pipeErr[0]);
            close(pipeErr[1]);
            exitCode = -1;
            return "[failed to fork]";
        }
        if (pid == 0)
        {
            // Child
            close(pipeIn[1]);
            close(pipeOut[0]);
            close(pipeErr[0]);
            dup2(pipeIn[0], STDIN_FILENO);
            dup2(pipeOut[1], STDOUT_FILENO);
            dup2(pipeErr[1], STDERR_FILENO);
            close(pipeIn[0]);
            close(pipeOut[1]);
            close(pipeErr[1]);
            execl("/bin/sh", "sh", "-c", cmd.c_str(), nullptr);
            _exit(127);
        }
        // Parent: multiplex stdin write with stdout/stderr reads via poll()
        close(pipeIn[0]);
        close(pipeOut[1]);
        close(pipeErr[1]);

        int inFlags = fcntl(pipeIn[1], F_GETFL, 0);
        if (inFlags >= 0)
            fcntl(pipeIn[1], F_SETFL, inFlags | O_NONBLOCK);
        int outFlags = fcntl(pipeOut[0], F_GETFL, 0);
        if (outFlags >= 0)
            fcntl(pipeOut[0], F_SETFL, outFlags | O_NONBLOCK);
        int errFlags = fcntl(pipeErr[0], F_GETFL, 0);
        if (errFlags >= 0)
            fcntl(pipeErr[0], F_SETFL, errFlags | O_NONBLOCK);

        size_t sent = 0;
        bool inOpen = !input.empty();
        if (!inOpen)
            close(pipeIn[1]);
        bool outOpen = true, errOpen = true;
        char buf[4096];

        auto drainFd = [&](int fd, std::string &dst, bool &isOpen)
        {
            while (true)
            {
                ssize_t n = read(fd, buf, sizeof(buf));
                if (n > 0)
                    dst.append(buf, n);
                else if (n == 0)
                {
                    close(fd);
                    isOpen = false;
                    break;
                }
                else if (errno == EAGAIN || errno == EWOULDBLOCK)
                    break;
                else if (errno == EINTR)
                    continue;
                else
                {
                    close(fd);
                    isOpen = false;
                    break;
                }
            }
        };

        while (inOpen || outOpen || errOpen)
        {
            struct pollfd pfds[3]{};
            nfds_t nfds = 0;
            if (inOpen)
            {
                pfds[nfds].fd = pipeIn[1];
                pfds[nfds].events = POLLOUT;
                nfds++;
            }
            if (outOpen)
            {
                pfds[nfds].fd = pipeOut[0];
                pfds[nfds].events = POLLIN;
                nfds++;
            }
            if (errOpen)
            {
                pfds[nfds].fd = pipeErr[0];
                pfds[nfds].events = POLLIN;
                nfds++;
            }
            int ret = ::poll(pfds, nfds, -1);
            if (ret < 0)
            {
                if (errno == EINTR)
                    continue;
                break;
            }
            for (nfds_t i = 0; i < nfds; i++)
            {
                if (inOpen && pfds[i].fd == pipeIn[1])
                {
                    if (pfds[i].revents & (POLLERR | POLLHUP | POLLNVAL))
                    {
                        close(pipeIn[1]);
                        inOpen = false;
                    }
                    else if (pfds[i].revents & POLLOUT)
                    {
                        ssize_t n = write(pipeIn[1], input.data() + sent, input.size() - sent);
                        if (n > 0)
                        {
                            sent += (size_t)n;
                            if (sent >= input.size())
                            {
                                close(pipeIn[1]);
                                inOpen = false;
                            }
                        }
                        else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
                        {
                        }
                        else
                        {
                            close(pipeIn[1]);
                            inOpen = false;
                        }
                    }
                }
                else if (outOpen && pfds[i].fd == pipeOut[0])
                {
                    if (pfds[i].revents & (POLLIN | POLLHUP))
                        drainFd(pipeOut[0], stdoutStr, outOpen);
                    else if (pfds[i].revents & (POLLERR | POLLNVAL))
                    {
                        close(pipeOut[0]);
                        outOpen = false;
                    }
                }
                else if (errOpen && pfds[i].fd == pipeErr[0])
                {
                    if (pfds[i].revents & (POLLIN | POLLHUP))
                        drainFd(pipeErr[0], stderrStr, errOpen);
                    else if (pfds[i].revents & (POLLERR | POLLNVAL))
                    {
                        close(pipeErr[0]);
                        errOpen = false;
                    }
                }
            }
        }
        if (inOpen)
            close(pipeIn[1]);
        if (outOpen)
            close(pipeOut[0]);
        if (errOpen)
            close(pipeErr[0]);

        int status = 0;
        waitpid(pid, &status, 0);
        exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : -1;

        // Strip trailing newlines
        while (!stdoutStr.empty() && (stdoutStr.back() == '\n' || stdoutStr.back() == '\r'))
            stdoutStr.pop_back();
        while (!stderrStr.empty() && (stderrStr.back() == '\n' || stderrStr.back() == '\r'))
            stderrStr.pop_back();

        return stderrStr; // return stderr for backward compat (diagnostics)
    }

    // ─── Find xell binary ───────────────────────────────────────────────

    static inline std::string findXellBinary()
    {
        auto toAbsolute = [](const std::filesystem::path &p) -> std::string
        {
            std::error_code ec;
            if (std::filesystem::exists(p, ec) && !std::filesystem::is_directory(p, ec))
            {
                auto abs = std::filesystem::weakly_canonical(p, ec);
                if (!ec && !abs.empty())
                    return abs.string();
                return p.string();
            }
            return {};
        };

        // 1. Explicit XELL_PATH environment variable
        if (const char *envPath = std::getenv("XELL_PATH"))
        {
            if (envPath[0] != '\0')
            {
                std::string resolved = toAbsolute(envPath);
                if (!resolved.empty())
                    return resolved;
            }
        }

        std::vector<std::string> candidates;

        // 2. Siblings of the running executable & relative build dir
        if (const char *base = SDL_GetBasePath())
        {
            std::string baseDir(base);
            candidates.push_back(baseDir + "xell");
            candidates.push_back(baseDir + "../xell");
            candidates.push_back(baseDir + "../../build/xell");
            candidates.push_back(baseDir + "../../build_release/xell");
#ifdef _WIN32
            candidates.push_back(baseDir + "xell.exe");
            candidates.push_back(baseDir + "..\\xell.exe");
            candidates.push_back(baseDir + "..\\..\\build\\xell.exe");
#endif
        }

        // 3. Common relative build paths
        candidates.push_back("./build/xell");
        candidates.push_back("../build/xell");
        candidates.push_back("./xell");
        candidates.push_back("./build_release/xell");
        candidates.push_back("../build_release/xell");

        // 4. User and system install paths
        if (const char *home = std::getenv("HOME"))
        {
            if (home[0] != '\0')
                candidates.push_back(std::string(home) + "/.local/bin/xell");
        }
        candidates.push_back("/usr/local/bin/xell");
        candidates.push_back("/usr/bin/xell");

#ifdef _WIN32
        candidates.push_back(".\\build\\xell.exe");
        candidates.push_back("..\\build\\xell.exe");
        candidates.push_back(".\\xell.exe");
        candidates.push_back(".\\build_release\\xell.exe");
        candidates.push_back("..\\build_release\\xell.exe");
#endif

        for (const auto &c : candidates)
        {
            std::string resolved = toAbsolute(c);
            if (!resolved.empty())
                return resolved;
        }
#ifdef _WIN32
        return "xell.exe"; // fallback to PATH
#else
        return "xell"; // fallback to PATH
#endif
    }

    // ─── Platform temp directory ─────────────────────────────────────────

    static inline std::string xellTempDir()
    {
        static std::string dir;
        if (dir.empty())
        {
            try
            {
                dir = std::filesystem::temp_directory_path().string();
            }
            catch (...)
            {
#ifdef _WIN32
                dir = ".";
#else
                dir = "/tmp";
#endif
            }
        }
        return dir;
    }

    // =====================================================================
    // REPLSession — manages a REPL-like session via the xell binary
    // =====================================================================

    class REPLSession
    {
    public:
        REPLSession()
        {
            xellBin_ = findXellBinary();
        }

        // Execute a code snippet and return the output
        struct ExecResult
        {
            std::string output;
            std::string errors;
            int exitCode = 0;
            std::vector<VarEntry> variables; // updated after each run
        };

        ExecResult executeCode(const std::string &code)
        {
            ExecResult result;

            // Write code to a temp file
            std::string tmpFile = xellTempDir() + "/xell_repl_" + std::to_string(sessionId_) + ".xel";
            {
                FILE *f = fopen(tmpFile.c_str(), "w");
                if (!f)
                {
                    result.errors = "Failed to create temp file";
                    result.exitCode = -1;
                    return result;
                }
                // Prepend session history for continuity
                for (auto &h : history_)
                    fprintf(f, "%s\n", h.c_str());
                fprintf(f, "%s\n", code.c_str());
                fclose(f);
            }

            // Execute
            std::string cmd = xellBin_ + " " + tmpFile;
            result.output = captureCommand(cmd, result.exitCode);

            // Parse for errors vs output
            if (result.exitCode != 0)
            {
                result.errors = result.output;
                result.output.clear();
            }

            // Add to history (split multiline code into individual lines)
            {
                std::istringstream lineStream(code);
                std::string singleLine;
                while (std::getline(lineStream, singleLine))
                    history_.push_back(singleLine);
            }

            // Parse variables (ask xell to dump vars)
            result.variables = inspectVariables();

            return result;
        }

        // Run a file and return output
        ExecResult runFile(const std::string &filePath)
        {
            ExecResult result;
            std::string cmd = xellBin_ + " \"" + filePath + "\"";
            result.output = captureCommand(cmd, result.exitCode);

            if (result.exitCode != 0)
            {
                result.errors = result.output;
                result.output.clear();
            }

            // Read the file into history so inspectVariables can extract vars
            history_.clear();
            {
                std::ifstream fin(filePath);
                if (fin.is_open())
                {
                    std::string line;
                    while (std::getline(fin, line))
                        history_.push_back(line);
                }
            }

            result.variables = inspectVariables();

            return result;
        }

        // Evaluate a single expression (for inline eval)
        std::string evalExpression(const std::string &expr)
        {
            std::string tmpFile = xellTempDir() + "/xell_eval_" + std::to_string(sessionId_) + ".xel";
            {
                FILE *f = fopen(tmpFile.c_str(), "w");
                if (!f)
                    return "?";
                // Wrap expression in print for capture
                fprintf(f, "print(%s)\n", expr.c_str());
                fclose(f);
            }

            int exitCode;
            std::string out = captureCommand(xellBin_ + " " + tmpFile, exitCode);
            if (exitCode != 0)
                return ""; // evaluation failed silently
            return out;
        }

        // Inspect variables in the current session
        std::vector<VarEntry> inspectVariables()
        {
            std::vector<VarEntry> vars;

            if (history_.empty())
                return vars;

            // First pass: extract variable names from assignment history
            std::vector<std::string> varNames;
            for (auto &h : history_)
            {
                std::string line = h;
                size_t eqPos = line.find('=');
                if (eqPos == std::string::npos || eqPos == 0)
                    continue;
                if (eqPos > 0 && (line[eqPos - 1] == '!' || line[eqPos - 1] == '<' || line[eqPos - 1] == '>'))
                    continue;
                if (eqPos + 1 < line.size() && line[eqPos + 1] == '=')
                    continue; // ==

                std::string lhs = line.substr(0, eqPos);
                while (!lhs.empty() && lhs.back() == ' ')
                    lhs.pop_back();

                if (lhs.substr(0, 4) == "let ")
                    lhs = lhs.substr(4);
                if (lhs.substr(0, 3) == "be ")
                    lhs = lhs.substr(3);
                while (!lhs.empty() && lhs.front() == ' ')
                    lhs.erase(lhs.begin());

                bool valid = !lhs.empty();
                for (char c : lhs)
                    if (!isalnum(c) && c != '_')
                        valid = false;

                if (valid)
                {
                    // Avoid duplicates — keep latest
                    auto it = std::find(varNames.begin(), varNames.end(), lhs);
                    if (it != varNames.end())
                        varNames.erase(it);
                    varNames.push_back(lhs);
                }
            }

            if (varNames.empty())
                return vars;

            // Build a script that prints type and value of each variable
            // Each __VAR__ print is wrapped in try/catch so one failure doesn't
            // prevent others from being collected.
            std::string tmpFile = xellTempDir() + "/xell_vars_" + std::to_string(sessionId_) + ".xel";
            {
                FILE *f = fopen(tmpFile.c_str(), "w");
                if (!f)
                    return vars;
                for (auto &h : history_)
                    fprintf(f, "%s\n", h.c_str());
                // Print type and value for each variable, wrapped in try/catch
                for (auto &name : varNames)
                {
                    fprintf(f, "try:\n");
                    fprintf(f, "    print(\"__VAR__:%s:\" + str(type(%s)) + \":\" + str(%s))\n",
                            name.c_str(), name.c_str(), name.c_str());
                    fprintf(f, "catch e:\n");
                    fprintf(f, "    print(\"__VAR__:%s:?:unknown\")\n", name.c_str());
                    fprintf(f, ";\n");
                }
                fclose(f);
            }

            int exitCode = 0;
            // Suppress stderr so error messages don't pollute __VAR__ output
            std::string output = captureCommand(xellBin_ + " " + tmpFile + " 2>/dev/null", exitCode);

            // Parse __VAR__ lines
            std::istringstream ss(output);
            std::string line;
            while (std::getline(ss, line))
            {
                if (line.substr(0, 8) == "__VAR__:")
                {
                    // Format: __VAR__:name:type:value
                    std::string rest = line.substr(8);
                    size_t p1 = rest.find(':');
                    if (p1 == std::string::npos)
                        continue;
                    std::string name = rest.substr(0, p1);
                    std::string rest2 = rest.substr(p1 + 1);
                    size_t p2 = rest2.find(':');
                    if (p2 == std::string::npos)
                        continue;
                    std::string type = rest2.substr(0, p2);
                    std::string value = rest2.substr(p2 + 1);

                    VarEntry ve;
                    ve.name = name;
                    ve.type = type;
                    ve.value = value;
                    vars.push_back(ve);
                }
            }

            // If parsing failed, fall back to simple extraction
            if (vars.empty())
            {
                for (auto &name : varNames)
                {
                    VarEntry ve;
                    ve.name = name;
                    ve.type = "?";
                    // Get value from last assignment
                    for (auto it = history_.rbegin(); it != history_.rend(); ++it)
                    {
                        size_t eq = it->find('=');
                        if (eq == std::string::npos)
                            continue;
                        std::string lhsTmp = it->substr(0, eq);
                        while (!lhsTmp.empty() && lhsTmp.back() == ' ')
                            lhsTmp.pop_back();
                        if (lhsTmp.substr(0, 4) == "let ")
                            lhsTmp = lhsTmp.substr(4);
                        if (lhsTmp.substr(0, 3) == "be ")
                            lhsTmp = lhsTmp.substr(3);
                        while (!lhsTmp.empty() && lhsTmp.front() == ' ')
                            lhsTmp.erase(lhsTmp.begin());
                        if (lhsTmp == name)
                        {
                            ve.value = it->substr(eq + 1);
                            while (!ve.value.empty() && ve.value.front() == ' ')
                                ve.value.erase(ve.value.begin());
                            break;
                        }
                    }
                    vars.push_back(ve);
                }
            }

            return vars;
        }

        void clearHistory()
        {
            history_.clear();
        }

        // Inspect variables from a specific file (for streaming execution path)
        std::vector<VarEntry> inspectVariablesFromFile(const std::string &filePath)
        {
            // Load the file as history and call inspectVariables
            history_.clear();
            std::ifstream fin(filePath);
            if (fin.is_open())
            {
                std::string line;
                while (std::getline(fin, line))
                    history_.push_back(line);
            }
            return inspectVariables();
        }

        const std::vector<std::string> &history() const { return history_; }

        const std::string &getXellBin() const { return xellBin_; }

    private:
        std::string xellBin_;
        std::vector<std::string> history_;
        int sessionId_ = 1;
    };

    // =====================================================================
    // REPLPanel — Bottom panel for REPL / Output / Variables
    // =====================================================================

    class REPLPanel : public Panel
    {
    public:
        explicit REPLPanel(const ThemeData &theme)
            : theme_(theme)
        {
            loadColors();
        }

        ~REPLPanel()
        {
            while (termMgr_.sessionCount() > 0)
                termMgr_.killSession(termMgr_.activeSessionId());
            killRunningProcess();
            if (execThread_.joinable())
                execThread_.join();
        }

        PanelType type() const override { return PanelType::REPL; }
        std::string title() const override { return "REPL"; }

        void applyUITheme(const UITheme &t)
        {
            tabBarBg_ = t.surfaces.titleBarBg.withAlpha(255);
            tabActiveFg_ = t.text.primary;
            tabInactiveFg_ = t.text.muted;
            contentBg_ = t.surfaces.terminalBg.withAlpha(255);
            contentFg_ = t.terminal.fg;
            inputBg_ = t.controls.inputBg.withAlpha(255);
            promptColor_ = t.text.accent;
            outputColor_ = t.terminal.fg;
            errorColor_ = t.status.error;
            infoColor_ = t.status.info;
            borderColor_ = t.surfaces.borderSubtle;
            termMgr_.applyTheme(t);
        }

        bool usesPixelContent() const { return activeTab_ != BottomTab::TERMINAL; }

        void scrollPixelTabBar(int deltaPx)
        {
            int maxScroll = std::max(0, totalPixelTabsW_ - std::max(1, lastPixelTabBarW_ - 40));
            pixelTabScrollX_ = std::clamp(pixelTabScrollX_ + deltaPx, 0, maxScroll);
        }

        void setOnRequestConfirmKill(std::function<void(int, std::string)> cb)
        {
            onRequestConfirmKill_ = std::move(cb);
        }

        /// The project root changed: new terminals start there. Running
        /// terminals are not touched (no commands are typed into them).
        void cdIdleTerminals(const std::string &dir)
        {
            termMgr_.setDefaultCwd(dir);
        }

        /// Drain terminal engine events; true if something needs a redraw.
        bool pumpTerminalEvents() { return termMgr_.processEvents(); }

        void resetTerminalsForDirectory(const std::string &dir)
        {
            termMgr_.killAll();
            userKilledAllTerminals_ = false;
            if (!dir.empty())
            {
                std::error_code ec;
                std::filesystem::current_path(dir, ec);
            }
            int rows = std::max(2, rect_.h - 1);
            int cols = std::max(4, rect_.w);
            termMgr_.createSession(rows, cols);
        }

        void runShellInTerminal(const std::string &cmd, const std::string &cwd = "")
        {
            if (cmd.empty())
                return;
            setActiveTab(BottomTab::TERMINAL);
            TerminalView *t = activeTerm();
            if (!t)
            {
                int rows = std::max(2, rect_.h - 1);
                int cols = std::max(4, rect_.w);
                termMgr_.createSession(rows, cols);
                t = activeTerm();
            }
            if (!t)
                return;
            // An explicit user action (Run): typed exactly as if the user
            // typed it, ending with Enter (CR, like a real key press).
            if (!cwd.empty())
                t->write("cd \"" + cwd + "\" && " + cmd + "\r");
            else
                t->write(cmd + "\r");
        }

        void forceKillTerminal(int sessionId)
        {
            termMgr_.killSession(sessionId);
            if (termMgr_.sessionCount() == 0)
                userKilledAllTerminals_ = true;
        }

        void requestKillTerminal(int sessionId)
        {
            TerminalView *t = termMgr_.terminalById(sessionId);
            if (!t)
                return;
            if (t->hasForegroundChild() && onRequestConfirmKill_)
            {
                onRequestConfirmKill_(sessionId, t->foregroundProcessName());
                return;
            }
            forceKillTerminal(sessionId);
        }

        int terminalSessionCount() const { return termMgr_.sessionCount(); }
        bool isDraggingTerminalSession() const { return termDragActive_ && termDragStarted_; }
        bool isResizingTerminal() const { return draggingTermDivider_ != nullptr || draggingTermSidebarEdge_; }
        int terminalResizeCursor() const { return hoverTermResizeCursor_; }
        bool isRenamingTerminal() const { return renamingTermSessionId_ >= 0; }

        void renderPixelTerminalScrollbar(UIRenderer &ui, const PixelRect &contentRect, const UITheme &theme) const
        {
            TerminalView *t = activeTerm();
            if (!t || contentRect.empty())
            {
                termScrollRect_ = {};
                return;
            }
            int totalScrollback = t->scrollbackSize();
            if (totalScrollback <= 0)
            {
                termScrollRect_ = {};
                return;
            }

            PixelRect panePx = termMgr_.activePxRect();
            PixelRect target = panePx.empty()
                                   ? contentRect
                                   : PixelRect{contentRect.x + panePx.x, contentRect.y + panePx.y, panePx.w, panePx.h};
            int visRows = std::max(1, t->rows());
            float visibleRatio = static_cast<float>(visRows) / static_cast<float>(visRows + totalScrollback);
            float scrollRatio = 1.0f - (static_cast<float>(t->scrollOffset()) / static_cast<float>(totalScrollback));
            PixelRect track{target.x + target.w - 8, target.y, 8, target.h};
            termScrollRect_ = {track.x - contentRect.x, track.y - contentRect.y, track.w, track.h};
            ui.drawScrollbar(track, visibleRatio, scrollRatio, theme, termScrollHovered_ || draggingTermScrollbar_);
        }

        void renderPixelTerminalChrome(UIRenderer &ui, const PixelRect &bodyRect,
                                       const UITheme &theme, int cellW, int cellH) const
        {
            if (bodyRect.empty())
                return;
            lastTermBodyRect_ = bodyRect;
            lastTermCellW_ = std::max(1, cellW);
            lastTermCellH_ = std::max(1, cellH);

            ensureTerminalStarted();
            const int count = termMgr_.sessionCount();
            const int sbW = (count >= 2) ? std::clamp(customSidebarW_, 110, std::max(110, bodyRect.w / 2)) : 0;
            lastTermSidebarW_ = sbW;

            // 1. Session Tree Sidebar (only when 2+ terminals exist)
            if (sbW > 0)
            {
                PixelRect sbRect{bodyRect.x, bodyRect.y, sbW, bodyRect.h};
                ui.pushClip(sbRect);
                ui.fillSurface(sbRect, theme.surfaces.sidebarBg);
                ui.drawHairlineV(sbRect.x + sbRect.w - 1, sbRect.y, sbRect.h, theme.surfaces.borderSubtle);

                auto rows = termMgr_.sidebarRows();
                lastTermSidebarRows_ = rows;
                const int rowH = 26;
                const int smallH = ui.lineHeight(UIFontRole::UISmall);
                termRowSplitRects_.assign(rows.size(), {});
                termRowSplitHRects_.assign(rows.size(), {});
                termRowTrashRects_.assign(rows.size(), {});

                for (size_t i = 0; i < rows.size(); ++i)
                {
                    int ry = sbRect.y + 4 + static_cast<int>(i) * rowH;
                    if (ry >= sbRect.y + sbRect.h)
                        break;
                    const auto &row = rows[i];
                    const bool isAct = row.isActive;
                    const bool isHov = (hoverTermRow_ == static_cast<int>(i));
                    const bool isDropTarget = (termDragActive_ && termDragStarted_ &&
                                               termSidebarDropRow_ == static_cast<int>(i));

                    if (isDropTarget)
                    {
                        PixelRect dr{sbRect.x + 4, ry + 1, sbRect.w - 8, rowH - 2};
                        ui.fillRoundedRect(dr, 4.0f, theme.text.accent.withAlpha(45));
                        ui.strokeRoundedRect(dr, 4.0f, theme.text.accent, 1.5f);
                    }
                    else if (isAct)
                    {
                        Color selTop = Color::lerp(theme.surfaces.sidebarBg, theme.text.accent, 0.18f).withAlpha(220);
                        Color selBot = Color::lerp(theme.surfaces.sidebarBg, theme.text.accent, 0.06f).withAlpha(195);
                        ui.fillRoundedRectGradient({sbRect.x + 4, ry + 1, sbRect.w - 8, rowH - 2}, 4.0f, selTop, selBot);
                        ui.fillRect({sbRect.x + 4, ry + 4, 2, rowH - 8}, theme.text.accent);
                    }
                    else if (isHov)
                    {
                        ui.fillRoundedRect({sbRect.x + 4, ry + 1, sbRect.w - 8, rowH - 2}, 4.0f, theme.controls.itemHover);
                    }

                    // Vector tree connectors for grouped split terminals
                    int iconX = sbRect.x + 10;
                    if (row.isGrouped)
                    {
                        float tx = static_cast<float>(sbRect.x + 11);
                        float midY = static_cast<float>(ry) + rowH * 0.5f;
                        Color treeCol = theme.surfaces.borderStrong;
                        float topY = row.isFirstInGroup ? midY : static_cast<float>(ry);
                        float botY = row.isLastInGroup ? midY : static_cast<float>(ry + rowH);
                        ui.drawLineThick(tx, topY, tx, botY, 1.2f, treeCol);
                        ui.drawLineThick(tx, midY, tx + 6.0f, midY, 1.2f, treeCol);
                        iconX = sbRect.x + 20;
                    }

                    // Vector terminal glyph [>_]
                    Color fg = isAct ? theme.text.primary : (isHov ? theme.text.secondary : theme.text.muted);
                    drawTerminalGlyph(ui, {iconX, ry + (rowH - 13) / 2, 15, 13}, isAct ? theme.text.accent : fg);

                    int labelX = iconX + 20;
                    if (renamingTermSessionId_ == row.sessionId)
                    {
                        PixelRect inp{labelX - 2, ry + 3, std::max(36, sbRect.x + sbRect.w - labelX - 6), rowH - 6};
                        ui.fillRoundedRect(inp, 4.0f, theme.controls.inputBg);
                        ui.strokeRoundedRect(inp, 4.0f, theme.controls.inputFocusBorder, 1.0f);
                        ui.drawText(inp.x + 4, ry + (rowH - smallH) / 2, termRenameText_, UIFontRole::UISmall,
                                    theme.text.primary, std::max(10, inp.w - 8));
                        if ((SDL_GetTicks() / 530) % 2 == 0)
                        {
                            std::string before = termRenameText_.substr(0, std::clamp(termRenameCursor_, 0, static_cast<int>(termRenameText_.size())));
                            int cx = inp.x + 4 + ui.measureText(before, UIFontRole::UISmall).first;
                            if (cx < inp.x + inp.w - 3)
                                ui.fillRect({cx, inp.y + 3, 2, std::max(6, inp.h - 6)}, theme.editor.cursor);
                        }
                        continue;
                    }

                    const bool showBtns = (isAct || isHov);
                    int textRightPad = showBtns ? 66 : 8;
                    ui.drawText(labelX, ry + (rowH - smallH) / 2, row.label, UIFontRole::UISmall,
                                fg, std::max(24, sbRect.x + sbRect.w - labelX - textRightPad));

                    if (showBtns)
                    {
                        PixelRect sBtn{sbRect.x + sbRect.w - 64, ry + (rowH - 18) / 2, 18, 18};
                        PixelRect shBtn{sbRect.x + sbRect.w - 44, ry + (rowH - 18) / 2, 18, 18};
                        PixelRect tBtn{sbRect.x + sbRect.w - 24, ry + (rowH - 18) / 2, 18, 18};
                        termRowSplitRects_[i] = {sBtn.x - bodyRect.x, sBtn.y - bodyRect.y, sBtn.w, sBtn.h};
                        termRowSplitHRects_[i] = {shBtn.x - bodyRect.x, shBtn.y - bodyRect.y, shBtn.w, shBtn.h};
                        termRowTrashRects_[i] = {tBtn.x - bodyRect.x, tBtn.y - bodyRect.y, tBtn.w, tBtn.h};

                        ButtonSpec iconSpec;
                        iconSpec.variant = ButtonVariant::Icon;
                        iconSpec.size = ButtonSize::Compact;
                        iconSpec.radius = 4.0f;
                        UIButton::draw(ui, sBtn, iconSpec, {hoverTermRowBtn_ == 1 && isHov}, theme);
                        drawSplitGlyph(ui, sBtn.inset(2, 2), (hoverTermRowBtn_ == 1 && isHov) ? theme.text.primary : theme.text.secondary);

                        UIButton::draw(ui, shBtn, iconSpec, {hoverTermRowBtn_ == 3 && isHov}, theme);
                        drawSplitHorizontalGlyph(ui, shBtn.inset(2, 2), (hoverTermRowBtn_ == 3 && isHov) ? theme.text.primary : theme.text.secondary);

                        ButtonSpec trashSpec = iconSpec;
                        trashSpec.variant = (hoverTermRowBtn_ == 2 && isHov) ? ButtonVariant::Danger : ButtonVariant::Icon;
                        UIButton::draw(ui, tBtn, trashSpec, {hoverTermRowBtn_ == 2 && isHov}, theme);
                        drawTrashGlyph(ui, tBtn.inset(2, 2), (hoverTermRowBtn_ == 2 && isHov) ? theme.text.primary : theme.text.secondary);
                    }
                }

                // Undock drop indicator below all rows
                if (termDragActive_ && termDragStarted_ && termSidebarDropRow_ == -2)
                {
                    int uy = std::min(sbRect.y + sbRect.h - 4, sbRect.y + 4 + static_cast<int>(rows.size()) * rowH + 2);
                    ui.fillRect({sbRect.x + 8, uy, sbRect.w - 16, 2}, theme.text.accent);
                }

                ui.popClip();
            }
            else
            {
                lastTermSidebarRows_.clear();
                termRowSplitRects_.clear();
                termRowSplitHRects_.clear();
                termRowTrashRects_.clear();
            }

            // 2. Recursive split dividers + active pane accent
            termMgr_.renderPixelDividers(ui, bodyRect, theme);

            // 3. Active pane scrollbar
            renderPixelTerminalScrollbar(ui, bodyRect, theme);

            // 4. Drag-to-dock live preview overlay
            if (termDragActive_ && termDragStarted_ && !termDropPreview_.empty())
            {
                PixelRect dp{bodyRect.x + termDropPreview_.x + 2, bodyRect.y + termDropPreview_.y + 2,
                             std::max(12, termDropPreview_.w - 4), std::max(12, termDropPreview_.h - 4)};
                ui.fillRoundedRect(dp, 8.0f, theme.text.accent.withAlpha(38));
                ui.strokeRoundedRect(dp, 8.0f, theme.text.accent.withAlpha(180), 1.5f);
            }
        }

        bool handlePixelTerminalClick(int localX, int localY, int clicks = 1)
        {
            pendingTermClicks_ = clicks;
            // 1. Check sidebar right-edge resize handle
            if (lastTermSidebarW_ > 0 && std::abs(localX - lastTermSidebarW_) <= 4)
            {
                draggingTermSidebarEdge_ = true;
                return true;
            }

            // 2. Check split-pane divider resize handle
            {
                TermSplitNode::SplitDir divDir = TermSplitNode::SplitDir::None;
                if (TermSplitNode *divNode = termMgr_.hitTestDivider(localX, localY, divDir))
                {
                    draggingTermDivider_ = divNode;
                    return true;
                }
            }

            // 3. Sidebar clicks (inline buttons, double-click rename, focus + drag-to-pair)
            if (lastTermSidebarW_ > 0 && localX >= 0 && localX < lastTermSidebarW_)
            {
                const int rowH = 26;
                int idx = (localY - 4) / rowH;
                if (idx >= 0 && idx < static_cast<int>(lastTermSidebarRows_.size()))
                {
                    int sid = lastTermSidebarRows_[static_cast<size_t>(idx)].sessionId;
                    if (idx < static_cast<int>(termRowSplitRects_.size()) &&
                        !termRowSplitRects_[static_cast<size_t>(idx)].empty() &&
                        termRowSplitRects_[static_cast<size_t>(idx)].contains(localX, localY))
                    {
                        renamingTermSessionId_ = -1;
                        termMgr_.splitSession(sid, TermSplitNode::SplitDir::Vertical);
                        return true;
                    }
                    if (idx < static_cast<int>(termRowSplitHRects_.size()) &&
                        !termRowSplitHRects_[static_cast<size_t>(idx)].empty() &&
                        termRowSplitHRects_[static_cast<size_t>(idx)].contains(localX, localY))
                    {
                        renamingTermSessionId_ = -1;
                        termMgr_.splitSession(sid, TermSplitNode::SplitDir::Horizontal);
                        return true;
                    }
                    if (idx < static_cast<int>(termRowTrashRects_.size()) &&
                        !termRowTrashRects_[static_cast<size_t>(idx)].empty() &&
                        termRowTrashRects_[static_cast<size_t>(idx)].contains(localX, localY))
                    {
                        renamingTermSessionId_ = -1;
                        requestKillTerminal(sid);
                        return true;
                    }

                    termMgr_.focusSession(sid);
                    if (clicks >= 2)
                    {
                        renamingTermSessionId_ = sid;
                        termRenameText_ = termMgr_.sessionName(sid);
                        termRenameCursor_ = static_cast<int>(termRenameText_.size());
                        termDragActive_ = false;
                        return true;
                    }
                    if (renamingTermSessionId_ >= 0 && renamingTermSessionId_ != sid)
                        renamingTermSessionId_ = -1;

                    termDragActive_ = true;
                    termDragStarted_ = false;
                    termDragSessionId_ = sid;
                    termDragStartX_ = localX;
                    termDragStartY_ = localY;
                    termSidebarDropRow_ = -1;
                    termDropTargetId_ = -1;
                    termDropZone_ = TermDropZone::None;
                    termDropPreview_ = {};
                    return true;
                }
                renamingTermSessionId_ = -1;
                return true;
            }

            renamingTermSessionId_ = -1;
            // Click inside a split terminal pane focuses it
            int hitSid = termMgr_.hitTestSessionPx(localX, localY);
            if (hitSid >= 0)
                termMgr_.focusSession(hitSid);
            return false;
        }

        void handlePixelTerminalMotion(int localX, int localY)
        {
            if (draggingTermSidebarEdge_)
            {
                int maxW = lastTermBodyRect_.w > 0 ? std::max(140, lastTermBodyRect_.w / 2) : 280;
                customSidebarW_ = std::clamp(localX, 110, maxW);
                hoverTermResizeCursor_ = 1;
                return;
            }
            if (draggingTermDivider_)
            {
                termMgr_.resizeDivider(draggingTermDivider_, localX, localY);
                hoverTermResizeCursor_ = (draggingTermDivider_->dir == TermSplitNode::SplitDir::Vertical) ? 1 : 2;
                return;
            }

            if (localX < 0 || localY < 0)
            {
                hoverTermRow_ = -1;
                hoverTermRowBtn_ = 0;
                hoverTermResizeCursor_ = 0;
                return;
            }

            if (termDragActive_)
            {
                if (std::abs(localX - termDragStartX_) + std::abs(localY - termDragStartY_) >= 6)
                    termDragStarted_ = true;
                if (termDragStarted_)
                {
                    if (lastTermSidebarW_ > 0 && localX < lastTermSidebarW_)
                    {
                        termDropPreview_ = {};
                        const int rowH = 26;
                        int idx = (localY - 4) / rowH;
                        if (idx >= 0 && idx < static_cast<int>(lastTermSidebarRows_.size()))
                        {
                            int tid = lastTermSidebarRows_[static_cast<size_t>(idx)].sessionId;
                            if (tid != termDragSessionId_)
                            {
                                termSidebarDropRow_ = idx;
                                termDropTargetId_ = tid;
                                termDropZone_ = TermDropZone::Right;
                            }
                            else
                            {
                                termSidebarDropRow_ = -1;
                                termDropTargetId_ = -1;
                                termDropZone_ = TermDropZone::None;
                            }
                        }
                        else
                        {
                            // Below all rows -> undock into standalone group
                            termSidebarDropRow_ = -2;
                            termDropTargetId_ = -1;
                            termDropZone_ = TermDropZone::None;
                        }
                    }
                    else
                    {
                        termSidebarDropRow_ = -1;
                        auto [tid, zone] = termMgr_.hitTestDropZone(localX, localY, termDropPreview_);
                        if (tid >= 0 && tid != termDragSessionId_)
                        {
                            termDropTargetId_ = tid;
                            termDropZone_ = zone;
                        }
                        else
                        {
                            termDropTargetId_ = -1;
                            termDropZone_ = TermDropZone::None;
                            termDropPreview_ = {};
                        }
                    }
                }
                return;
            }

            // Check resize handles for cursor feedback
            if (lastTermSidebarW_ > 0 && std::abs(localX - lastTermSidebarW_) <= 4)
            {
                hoverTermResizeCursor_ = 1;
                hoverTermRow_ = -1;
                hoverTermRowBtn_ = 0;
                return;
            }
            {
                TermSplitNode::SplitDir divDir = TermSplitNode::SplitDir::None;
                if (termMgr_.hitTestDivider(localX, localY, divDir))
                {
                    hoverTermResizeCursor_ = (divDir == TermSplitNode::SplitDir::Vertical) ? 1 : 2;
                    hoverTermRow_ = -1;
                    hoverTermRowBtn_ = 0;
                    return;
                }
            }
            hoverTermResizeCursor_ = 0;

            if (lastTermSidebarW_ > 0 && localX < lastTermSidebarW_)
            {
                const int rowH = 26;
                int idx = (localY - 4) / rowH;
                if (idx >= 0 && idx < static_cast<int>(lastTermSidebarRows_.size()))
                {
                    hoverTermRow_ = idx;
                    hoverTermRowBtn_ = 0;
                    if (idx < static_cast<int>(termRowSplitRects_.size()) &&
                        !termRowSplitRects_[static_cast<size_t>(idx)].empty() &&
                        termRowSplitRects_[static_cast<size_t>(idx)].contains(localX, localY))
                        hoverTermRowBtn_ = 1;
                    else if (idx < static_cast<int>(termRowSplitHRects_.size()) &&
                             !termRowSplitHRects_[static_cast<size_t>(idx)].empty() &&
                             termRowSplitHRects_[static_cast<size_t>(idx)].contains(localX, localY))
                        hoverTermRowBtn_ = 3;
                    else if (idx < static_cast<int>(termRowTrashRects_.size()) &&
                             !termRowTrashRects_[static_cast<size_t>(idx)].empty() &&
                             termRowTrashRects_[static_cast<size_t>(idx)].contains(localX, localY))
                        hoverTermRowBtn_ = 2;
                    return;
                }
            }
            hoverTermRow_ = -1;
            hoverTermRowBtn_ = 0;
        }

        bool handlePixelTerminalRelease()
        {
            draggingTermDivider_ = nullptr;
            draggingTermSidebarEdge_ = false;
            if (termDragActive_)
            {
                bool changed = false;
                if (termDragStarted_)
                {
                    if (termSidebarDropRow_ == -2)
                        changed = termMgr_.undockSession(termDragSessionId_);
                    else if (termDropTargetId_ >= 0 && termDropZone_ != TermDropZone::None)
                        changed = termMgr_.dockSession(termDragSessionId_, termDropTargetId_, termDropZone_);
                }
                termDragActive_ = false;
                termDragStarted_ = false;
                termDragSessionId_ = -1;
                termSidebarDropRow_ = -1;
                termDropTargetId_ = -1;
                termDropZone_ = TermDropZone::None;
                termDropPreview_ = {};
                return changed;
            }
            return false;
        }

        bool isHoveringTerminalControls() const
        {
            return hoveredTermActionBtn_ >= 0 || hoverTermRowBtn_ > 0;
        }

        bool handlePixelTerminalScrollbarClick(int localX, int localY)
        {
            TerminalView *t = activeTerm();
            if (!t || termScrollRect_.empty() || !termScrollRect_.contains(localX, localY))
                return false;
            draggingTermScrollbar_ = true;
            return handlePixelTerminalScrollbarDrag(localX, localY);
        }

        bool handlePixelTerminalScrollbarDrag(int /*localX*/, int localY)
        {
            TerminalView *t = activeTerm();
            if (!draggingTermScrollbar_ || !t || termScrollRect_.empty())
                return false;
            int sb = t->scrollbackSize();
            if (sb <= 0)
                return false;
            float ratio = std::clamp(static_cast<float>(localY - termScrollRect_.y) /
                                         static_cast<float>(std::max(1, termScrollRect_.h)),
                                     0.0f, 1.0f);
            int targetOff = std::clamp(static_cast<int>(std::lround((1.0f - ratio) * sb)), 0, sb);
            t->scrollTo(targetOff);
            return true;
        }

        bool isHoveringTerminalScrollbar(int localX, int localY) const
        {
            termScrollHovered_ = (localX >= 0 && localY >= 0 && !termScrollRect_.empty() &&
                                  termScrollRect_.contains(localX, localY));
            return termScrollHovered_;
        }

        void renderPixelTabBar(UIRenderer &ui, const PixelRect &barRect, const UITheme &theme) const
        {
            if (barRect.empty())
                return;

            lastPixelTabBarW_ = barRect.w;
            ui.pushClip(barRect);
            ui.fillSurface(barRect, theme.surfaces.titleBarBg);
            ui.drawHairlineH(barRect.x, barRect.y + barRect.h - 1, barRect.w, theme.surfaces.borderSubtle);

            struct TabDef
            {
                BottomTab tab;
                const char *label;
            };
            static constexpr TabDef kTabs[] = {
                {BottomTab::TERMINAL, "TERMINAL"},
                {BottomTab::OUTPUT, "OUTPUT"},
                {BottomTab::DIAGNOSTICS, "DIAGNOSTICS"},
                {BottomTab::VARIABLES, "VARIABLES"},
                {BottomTab::OBJECTS, "OBJECTS"},
                {BottomTab::LIFECYCLE, "LIFECYCLE"},
                {BottomTab::TIMELINE, "TIMELINE"},
                {BottomTab::CALLSTACK, "CALL STACK"},
                {BottomTab::HELP, "HELP"},
            };
            constexpr size_t kCount = sizeof(kTabs) / sizeof(kTabs[0]);
            bottomTabRects_.resize(kCount);

            int totalW = 16;
            std::array<int, kCount> widths{};
            for (size_t i = 0; i < kCount; ++i)
            {
                widths[i] = ui.measureText(kTabs[i].label, UIFontRole::UISmall).first + 16;
                totalW += widths[i] + 4;
            }
            totalPixelTabsW_ = totalW;

            const int termActionsW = (activeTab_ == BottomTab::TERMINAL) ? 102 : 0;
            const int availTabsW = std::max(1, barRect.w - termActionsW);
            int maxScroll = std::max(0, totalPixelTabsW_ - std::max(1, availTabsW - 40));
            pixelTabScrollX_ = std::clamp(pixelTabScrollX_, 0, maxScroll);

            const bool canScrollLeft = (pixelTabScrollX_ > 0);
            const bool canScrollRight = (pixelTabScrollX_ < maxScroll);
            const int leftPad = canScrollLeft ? 22 : 8;
            const int rightPad = (canScrollRight ? 22 : 8) + termActionsW;

            PixelRect tabsClip{barRect.x + leftPad, barRect.y, std::max(0, barRect.w - leftPad - rightPad), barRect.h};
            ui.pushClip(tabsClip);

            int x = barRect.x + leftPad - pixelTabScrollX_;
            const int textH = ui.lineHeight(UIFontRole::UISmall);
            const int tabH = std::max(16, barRect.h - 4);
            const int tabY = barRect.y + 2;

            for (size_t i = 0; i < kCount; ++i)
            {
                int tw = widths[i];
                PixelRect tr{x, tabY, tw, tabH};
                if (tr.x + tr.w <= tabsClip.x || tr.x >= tabsClip.x + tabsClip.w)
                    bottomTabRects_[i] = {};
                else
                    bottomTabRects_[i] = {tr.x - barRect.x, tr.y - barRect.y, tr.w, tr.h};

                const bool active = (activeTab_ == kTabs[i].tab);
                const bool hovered = (hoveredBottomTab_ == static_cast<int>(i));

                if (active)
                {
                    ui.fillRect({tr.x + 8, barRect.y + barRect.h - 2, std::max(8, tr.w - 16), 2}, theme.text.primary.withAlpha(220));
                }
                else if (hovered)
                {
                    ui.fillRoundedRect(tr, 6.0f, theme.controls.itemHover);
                }

                Color col = active ? theme.text.primary : (hovered ? theme.text.secondary : theme.text.muted);
                ui.drawText(tr.x + 8, tr.y + (tr.h - textH) / 2, kTabs[i].label, UIFontRole::UISmall, col);

                x += tw + 4;
            }
            ui.popClip();

            tabScrollLeftRect_ = canScrollLeft ? PixelRect{2, 2, 18, barRect.h - 4} : PixelRect{};
            tabScrollRightRect_ = canScrollRight ? PixelRect{barRect.w - termActionsW - 20, 2, 18, barRect.h - 4} : PixelRect{};

            if (canScrollLeft)
            {
                PixelRect lr{barRect.x + tabScrollLeftRect_.x, barRect.y + tabScrollLeftRect_.y, tabScrollLeftRect_.w, tabScrollLeftRect_.h};
                ui.fillRoundedRect(lr, 4.0f, theme.controls.itemHover);
                float cy = lr.y + lr.h * 0.5f;
                float cx = lr.x + lr.w * 0.5f;
                ui.drawLineThick(cx + 2.0f, cy - 3.5f, cx - 2.0f, cy, 1.3f, theme.text.secondary);
                ui.drawLineThick(cx - 2.0f, cy, cx + 2.0f, cy + 3.5f, 1.3f, theme.text.secondary);
            }
            if (canScrollRight)
            {
                PixelRect rr{barRect.x + tabScrollRightRect_.x, barRect.y + tabScrollRightRect_.y, tabScrollRightRect_.w, tabScrollRightRect_.h};
                ui.fillRoundedRect(rr, 4.0f, theme.controls.itemHover);
                float cy = rr.y + rr.h * 0.5f;
                float cx = rr.x + rr.w * 0.5f;
                ui.drawLineThick(cx - 2.0f, cy - 3.5f, cx + 2.0f, cy, 1.3f, theme.text.secondary);
                ui.drawLineThick(cx + 2.0f, cy, cx - 2.0f, cy + 3.5f, 1.3f, theme.text.secondary);
            }

            // Dynamic Terminal Header Action Bar (only when TERMINAL tab is active)
            termActionNewRect_ = {};
            termActionSplitRect_ = {};
            termActionSplitHRect_ = {};
            termActionTrashRect_ = {};
            if (activeTab_ == BottomTab::TERMINAL && barRect.w > 110)
            {
                const int btnSz = std::min(18, std::max(16, barRect.h - 2));
                const int by = (barRect.h - btnSz) / 2;
                int rx = barRect.w - 8;

                if (termMgr_.sessionCount() >= 1)
                {
                    rx -= btnSz;
                    termActionTrashRect_ = {rx, by, btnSz, btnSz};
                    rx -= 4;
                }
                rx -= btnSz;
                termActionSplitHRect_ = {rx, by, btnSz, btnSz};
                rx -= 4;
                rx -= btnSz;
                termActionSplitRect_ = {rx, by, btnSz, btnSz};
                rx -= 4;
                rx -= btnSz;
                termActionNewRect_ = {rx, by, btnSz, btnSz};

                auto drawHeaderBtn = [&](PixelRect localR, int idx, auto drawIcon, bool danger)
                {
                    if (localR.empty())
                        return;
                    PixelRect sr{barRect.x + localR.x, barRect.y + localR.y, localR.w, localR.h};
                    bool hov = (hoveredTermActionBtn_ == idx);
                    if (hov)
                    {
                        Color bg = danger ? theme.status.error.withAlpha(45) : theme.controls.buttonHover;
                        ui.fillRoundedRect(sr, 4.0f, bg);
                        ui.strokeRoundedRect(sr, 4.0f,
                                             danger ? theme.status.error.withAlpha(140) : theme.text.accent.withAlpha(120), 1.0f);
                    }
                    Color ic = hov ? (danger ? theme.status.error : theme.text.primary) : theme.text.secondary;
                    drawIcon(sr.inset(2, 2), ic);
                };

                drawHeaderBtn(termActionNewRect_, 0, [&](PixelRect r, Color c) { drawPlusGlyph(ui, r, c); }, false);
                drawHeaderBtn(termActionSplitRect_, 1, [&](PixelRect r, Color c) { drawSplitGlyph(ui, r, c); }, false);
                drawHeaderBtn(termActionSplitHRect_, 3, [&](PixelRect r, Color c) { drawSplitHorizontalGlyph(ui, r, c); }, false);
                drawHeaderBtn(termActionTrashRect_, 2, [&](PixelRect r, Color c) { drawTrashGlyph(ui, r, c); }, true);
            }

            ui.popClip();
        }

        bool handlePixelTabClick(int localX, int localY)
        {
            if (activeTab_ == BottomTab::TERMINAL)
            {
                if (!termActionNewRect_.empty() && termActionNewRect_.contains(localX, localY))
                {
                    userKilledAllTerminals_ = false;
                    if (termMgr_.sessionCount() == 0)
                        ensureTerminalStarted();
                    else
                        termMgr_.createSession(std::max(2, rect_.h - 1), std::max(4, rect_.w));
                    return true;
                }
                if (!termActionSplitRect_.empty() && termActionSplitRect_.contains(localX, localY))
                {
                    userKilledAllTerminals_ = false;
                    if (termMgr_.sessionCount() == 0)
                        ensureTerminalStarted();
                    else
                        termMgr_.splitSession(termMgr_.activeSessionId(), TermSplitNode::SplitDir::Vertical);
                    return true;
                }
                if (!termActionSplitHRect_.empty() && termActionSplitHRect_.contains(localX, localY))
                {
                    userKilledAllTerminals_ = false;
                    if (termMgr_.sessionCount() == 0)
                        ensureTerminalStarted();
                    else
                        termMgr_.splitSession(termMgr_.activeSessionId(), TermSplitNode::SplitDir::Horizontal);
                    return true;
                }
                if (!termActionTrashRect_.empty() && termActionTrashRect_.contains(localX, localY))
                {
                    requestKillTerminal(termMgr_.activeSessionId());
                    return true;
                }
            }
            if (!tabScrollLeftRect_.empty() && tabScrollLeftRect_.contains(localX, localY))
            {
                scrollPixelTabBar(-90);
                return true;
            }
            if (!tabScrollRightRect_.empty() && tabScrollRightRect_.contains(localX, localY))
            {
                scrollPixelTabBar(90);
                return true;
            }
            static constexpr BottomTab kOrder[] = {
                BottomTab::TERMINAL,
                BottomTab::OUTPUT,
                BottomTab::DIAGNOSTICS,
                BottomTab::VARIABLES,
                BottomTab::OBJECTS,
                BottomTab::LIFECYCLE,
                BottomTab::TIMELINE,
                BottomTab::CALLSTACK,
                BottomTab::HELP,
            };
            for (size_t i = 0; i < bottomTabRects_.size() && i < 9; ++i)
            {
                if (!bottomTabRects_[i].empty() && bottomTabRects_[i].contains(localX, localY))
                {
                    setActiveTab(kOrder[i]);
                    return true;
                }
            }
            return false;
        }

        void handlePixelTabMotion(int localX, int localY)
        {
            hoveredBottomTab_ = -1;
            hoveredTermActionBtn_ = -1;
            if (localX < 0 || localY < 0)
                return;
            if (activeTab_ == BottomTab::TERMINAL)
            {
                if (!termActionNewRect_.empty() && termActionNewRect_.contains(localX, localY))
                {
                    hoveredTermActionBtn_ = 0;
                    return;
                }
                if (!termActionSplitRect_.empty() && termActionSplitRect_.contains(localX, localY))
                {
                    hoveredTermActionBtn_ = 1;
                    return;
                }
                if (!termActionSplitHRect_.empty() && termActionSplitHRect_.contains(localX, localY))
                {
                    hoveredTermActionBtn_ = 3;
                    return;
                }
                if (!termActionTrashRect_.empty() && termActionTrashRect_.contains(localX, localY))
                {
                    hoveredTermActionBtn_ = 2;
                    return;
                }
            }
            for (size_t i = 0; i < bottomTabRects_.size(); ++i)
            {
                if (!bottomTabRects_[i].empty() && bottomTabRects_[i].contains(localX, localY))
                {
                    hoveredBottomTab_ = static_cast<int>(i);
                    break;
                }
            }
        }

        void renderPixelContent(UIRenderer &ui, const PixelRect &contentRect, const UITheme &theme) const
        {
            if (contentRect.empty() || !usesPixelContent())
                return;

            lastPixelContentRect_ = contentRect;
            ui.pushClip(contentRect);
            ui.fillSurface(contentRect, theme.surfaces.terminalBg);

            const int rowH = 22;
            const int textH = ui.lineHeight(UIFontRole::UIRegular);
            const int smallH = ui.lineHeight(UIFontRole::UISmall);
            const int semiH = ui.lineHeight(UIFontRole::UISemiBold);
            const int padX = contentRect.x + 12;
            const int maxW = std::max(40, contentRect.w - 30);

            const bool showStdin = (activeTab_ == BottomTab::OUTPUT && isExecuting_.load() && childStdinFd_.load() >= 0);
            const int stdinBarH = showStdin ? 28 : 0;
            const bool hasTableHeader = (activeTab_ == BottomTab::VARIABLES && !variables_.empty()) ||
                                        (activeTab_ == BottomTab::OBJECTS && !staticSymbols_.empty());
            const int tableHdrH = hasTableHeader ? 24 : 0;
            const int bodyTop = contentRect.y + 4 + tableHdrH;
            const int bodyH = std::max(1, contentRect.h - 8 - tableHdrH - stdinBarH);
            const int visCap = std::max(1, bodyH / rowH);
            lastPixelVisCap_ = visCap;

            auto drawRowText = [&](int rowIdx, const std::string &text, Color col, Color dotCol = Color{0, 0, 0, 0})
            {
                int ry = bodyTop + rowIdx * rowH;
                if (ry >= bodyTop + bodyH)
                    return;
                int x = padX;
                if (dotCol.a > 0)
                {
                    ui.fillCircle(static_cast<float>(x + 4), static_cast<float>(ry + rowH / 2), 3.5f, dotCol);
                    x += 14;
                }
                ui.drawText(x, ry + (rowH - textH) / 2, text, UIFontRole::UIRegular, col, maxW - (x - padX));
            };

            int totalLines = 0;
            int scrollOff = 0;

            if (activeTab_ == BottomTab::DIAGNOSTICS)
            {
                totalLines = (int)diagnosticLines_.size();
                if (totalLines == 0)
                {
                    drawRowText(0, "No diagnostics.", theme.text.muted);
                }
                else
                {
                    int maxScr = std::max(0, totalLines - visCap);
                    scrollOff = std::clamp(diagScrollOffset_, 0, maxScr);
                    for (int r = 0; r < visCap && scrollOff + r < totalLines; ++r)
                    {
                        int idx = scrollOff + r;
                        int ry = bodyTop + r * rowH;
                        if (idx == pixelContentHoverRow_)
                            ui.fillRoundedRect({contentRect.x + 6, ry + 1, contentRect.w - 18, rowH - 2}, 5.0f, theme.controls.itemHover);
                        const std::string &line = diagnosticLines_[idx];
                        Color dot = theme.status.info;
                        Color col = theme.text.primary;
                        if (line.find("No errors found") != std::string::npos)
                        {
                            dot = theme.status.success;
                            col = theme.status.success;
                        }
                        else if (line.find("WARNING") != std::string::npos || line.find("warning") != std::string::npos)
                        {
                            dot = theme.status.warning;
                        }
                        else if (line.find("ERROR") != std::string::npos || line.find("error") != std::string::npos)
                        {
                            dot = theme.status.error;
                        }
                        drawRowText(r, line, col, dot);
                    }
                }
            }
            else if (activeTab_ == BottomTab::OUTPUT)
            {
                std::vector<REPLLine> snap;
                {
                    std::lock_guard<std::mutex> lock(outputMutex_);
                    snap = fileOutputLog_;
                }
                totalLines = (int)snap.size();
                if (totalLines == 0)
                {
                    drawRowText(0, "No output yet. Press Ctrl+R or Ctrl+Shift+B to run.", theme.text.muted);
                }
                else
                {
                    int maxScr = std::max(0, totalLines - visCap);
                    scrollOff = std::clamp(fileScrollOffset_, 0, maxScr);
                    for (int r = 0; r < visCap && scrollOff + r < totalLines; ++r)
                    {
                        const auto &ln = snap[scrollOff + r];
                        Color col = theme.terminal.fg;
                        if (ln.kind == REPLLine::ERROR)
                            col = theme.status.error;
                        else if (ln.kind == REPLLine::INFO)
                            col = theme.status.info;
                        else if (ln.kind == REPLLine::INPUT)
                            col = theme.text.accent;
                        drawRowText(r, ln.text, col);
                    }
                }

                if (showStdin)
                {
                    PixelRect inp{contentRect.x + 8, contentRect.y + contentRect.h - stdinBarH + 2,
                                  contentRect.w - 20, stdinBarH - 4};
                    ui.fillRoundedRect(inp, 5.0f, theme.controls.inputBg);
                    ui.strokeRoundedRect(inp, 5.0f, theme.controls.inputFocusBorder, 1.0f);
                    std::string pStr = ">> " + stdinInputBuffer_;
                    ui.drawText(inp.x + 8, inp.y + (inp.h - textH) / 2, pStr, UIFontRole::UIRegular, theme.text.primary, inp.w - 16);

                    if ((SDL_GetTicks() / 530) % 2 == 0)
                    {
                        std::string beforeCaret = ">> " + stdinInputBuffer_.substr(0, std::min(stdinInputBuffer_.size(), static_cast<size_t>(std::max(0, stdinCursor_))));
                        int caretX = inp.x + 8 + ui.measureText(beforeCaret, UIFontRole::UIRegular).first;
                        if (caretX < inp.x + inp.w - 6)
                            ui.fillRect({caretX, inp.y + 4, 2, std::max(4, inp.h - 8)}, theme.editor.cursor);
                    }
                }
            }
            else if (activeTab_ == BottomTab::VARIABLES)
            {
                if (variables_.empty())
                {
                    drawRowText(0, "No variables in scope. Use Ctrl+R to run a file and inspect variables.", theme.text.muted);
                }
                else
                {
                    const int tw = std::max(100, contentRect.w - 28);
                    const int xName = padX;
                    const int wName = std::max(50, tw * 20 / 100);
                    const int xType = xName + wName;
                    const int wType = std::max(40, tw * 12 / 100);
                    const int xVal = xType + wType;
                    const int wVal = std::max(60, tw * 38 / 100);
                    const int xScope = xVal + wVal;
                    const int wScope = std::max(45, tw * 18 / 100);
                    const int xLines = xScope + wScope;
                    const int wLines = std::max(30, padX + tw - xLines);

                    int hdrY = contentRect.y + 4;
                    int hty = hdrY + (tableHdrH - smallH) / 2;
                    ui.drawText(xName, hty, "NAME", UIFontRole::UISmall, theme.text.muted, wName - 6);
                    ui.drawText(xType, hty, "TYPE", UIFontRole::UISmall, theme.text.muted, wType - 6);
                    ui.drawText(xVal, hty, "VALUE", UIFontRole::UISmall, theme.text.muted, wVal - 6);
                    ui.drawText(xScope, hty, "SCOPE", UIFontRole::UISmall, theme.text.muted, wScope - 6);
                    ui.drawText(xLines, hty, "LINES", UIFontRole::UISmall, theme.text.muted, wLines);
                    ui.drawHairlineH(contentRect.x + 8, hdrY + tableHdrH - 1, contentRect.w - 20, theme.surfaces.borderSubtle);

                    auto displayRows = buildVarDisplayRows();
                    totalLines = (int)displayRows.size();
                    int maxScr = std::max(0, totalLines - visCap);
                    scrollOff = std::clamp(varScrollOffset_, 0, maxScr);

                    for (int r = 0; r < visCap && scrollOff + r < totalLines; ++r)
                    {
                        int idx = scrollOff + r;
                        int ry = bodyTop + r * rowH;
                        if (idx == pixelContentHoverRow_)
                            ui.fillRoundedRect({contentRect.x + 6, ry + 1, contentRect.w - 18, rowH - 2}, 5.0f, theme.controls.itemHover);

                        const auto &dr = displayRows[idx];
                        const auto &v = *dr.var;
                        int ty = ry + (rowH - textH) / 2;
                        if (dr.lifecycleIdx >= 0)
                        {
                            const std::string &evt = v.lifecycleCache[dr.lifecycleIdx];
                            Color dot = theme.status.info;
                            if (evt.find("BORN") != std::string::npos)
                                dot = theme.status.success;
                            else if (evt.find("CHANGED") != std::string::npos)
                                dot = theme.status.warning;
                            else if (evt.find("DIED") != std::string::npos)
                                dot = theme.status.error;
                            ui.fillCircle(static_cast<float>(xName + 14), static_cast<float>(ry + rowH / 2), 3.0f, dot);
                            ui.drawText(xName + 24, ty, evt, UIFontRole::UISmall, theme.text.secondary, tw - 28);
                        }
                        else
                        {
                            Color typeCol = colorForType(v.type);
                            ui.drawText(xName, ty, v.name, UIFontRole::UIRegular, varNameColor_, wName - 8);
                            ui.drawText(xType, ty, v.type, UIFontRole::UIRegular, typeCol, wType - 8);
                            ui.drawText(xVal, ty, v.value, UIFontRole::UIRegular, varValueColor_, wVal - 8);
                            ui.drawText(xScope, ty, v.scope, UIFontRole::UIRegular, varScopeColor_, wScope - 8);
                            ui.drawText(xLines, ry + (rowH - smallH) / 2, v.lines, UIFontRole::UISmall, theme.text.muted, wLines);
                        }
                    }
                }
            }
            else if (activeTab_ == BottomTab::OBJECTS)
            {
                if (staticSymbols_.empty())
                {
                    drawRowText(0, "No symbols detected. Open a .xel file to see code symbols.", theme.text.muted);
                }
                else
                {
                    const int tw = std::max(100, contentRect.w - 28);
                    const int xName = padX;
                    const int wName = std::max(60, tw * 30 / 100);
                    const int xKind = xName + wName;
                    const int wKind = std::max(45, tw * 12 / 100);
                    const int xType = xKind + wKind;
                    const int wType = std::max(45, tw * 14 / 100);
                    const int xScope = xType + wType;
                    const int wScope = std::max(50, tw * 22 / 100);
                    const int xLines = xScope + wScope;
                    const int wLines = std::max(30, padX + tw - xLines);

                    int hdrY = contentRect.y + 4;
                    int hty = hdrY + (tableHdrH - smallH) / 2;
                    ui.drawText(xName, hty, "NAME", UIFontRole::UISmall, theme.text.muted, wName - 6);
                    ui.drawText(xKind, hty, "KIND", UIFontRole::UISmall, theme.text.muted, wKind - 6);
                    ui.drawText(xType, hty, "TYPE", UIFontRole::UISmall, theme.text.muted, wType - 6);
                    ui.drawText(xScope, hty, "SCOPE", UIFontRole::UISmall, theme.text.muted, wScope - 6);
                    ui.drawText(xLines, hty, "LINES", UIFontRole::UISmall, theme.text.muted, wLines);
                    ui.drawHairlineH(contentRect.x + 8, hdrY + tableHdrH - 1, contentRect.w - 20, theme.surfaces.borderSubtle);

                    totalLines = (int)staticSymbols_.size();
                    int maxScr = std::max(0, totalLines - visCap);
                    scrollOff = std::clamp(objScrollOffset_, 0, maxScr);

                    for (int r = 0; r < visCap && scrollOff + r < totalLines; ++r)
                    {
                        int idx = scrollOff + r;
                        int ry = bodyTop + r * rowH;
                        if (idx == pixelContentHoverRow_)
                            ui.fillRoundedRect({contentRect.x + 6, ry + 1, contentRect.w - 18, rowH - 2}, 5.0f, theme.controls.itemHover);

                        const auto &s = staticSymbols_[idx];
                        auto kindColor = [&](const std::string &k) -> Color
                        {
                            if (k == "function" || k == "method")
                                return theme.dashboard.symbolFunction;
                            if (k == "class" || k == "struct" || k == "module")
                                return theme.dashboard.symbolClass;
                            if (k == "import")
                                return theme.dashboard.symbolImport;
                            if (k == "variable" || k == "parameter")
                                return theme.dashboard.symbolVariable;
                            return theme.text.secondary;
                        };
                        Color kindCol = kindColor(s.kind);
                        Color typeCol = colorForType(s.type);
                        int ty = ry + (rowH - textH) / 2;

                        if (s.kind == "class" || s.kind == "struct" || s.kind == "module")
                            ui.strokeRoundedRect({xName, ry + rowH / 2 - 4, 8, 8}, 2.0f, kindCol, 1.3f);
                        else
                            ui.fillCircle(static_cast<float>(xName + 4), static_cast<float>(ry + rowH / 2), 3.5f, kindCol);

                        ui.drawText(xName + 14, ty, s.name, UIFontRole::UIRegular, theme.text.primary, wName - 20);
                        ui.drawText(xKind, ty, s.kind, UIFontRole::UIRegular, kindCol, wKind - 8);
                        ui.drawText(xType, ty, s.type, UIFontRole::UIRegular, typeCol, wType - 8);
                        ui.drawText(xScope, ty, s.scope, UIFontRole::UIRegular, varScopeColor_, wScope - 8);
                        ui.drawText(xLines, ry + (rowH - smallH) / 2, s.lines, UIFontRole::UISmall, theme.text.muted, wLines);
                    }
                }
            }
            else if (activeTab_ == BottomTab::LIFECYCLE)
            {
                totalLines = (int)lifecycleEvents_.size();
                if (totalLines == 0)
                {
                    drawRowText(0, "No lifecycle events recorded.", theme.text.muted);
                }
                else
                {
                    int maxScr = std::max(0, totalLines - visCap);
                    scrollOff = std::clamp(lifecycleScrollOffset_, 0, maxScr);
                    for (int r = 0; r < visCap && scrollOff + r < totalLines; ++r)
                    {
                        const std::string &evt = lifecycleEvents_[scrollOff + r];
                        Color dot = theme.status.warning;
                        if (evt.find("BORN") != std::string::npos)
                            dot = theme.status.success;
                        else if (evt.find("DIED") != std::string::npos)
                            dot = theme.status.error;
                        drawRowText(r, evt, theme.text.primary, dot);
                    }
                }
            }
            else if (activeTab_ == BottomTab::TIMELINE)
            {
                totalLines = (int)timelineEvents_.size();
                if (totalLines == 0)
                {
                    drawRowText(0, "No timeline events yet.", theme.text.muted);
                }
                else
                {
                    int maxScr = std::max(0, totalLines - visCap);
                    scrollOff = std::clamp(timelineScrollOffset_, 0, maxScr);
                    for (int r = 0; r < visCap && scrollOff + r < totalLines; ++r)
                        drawRowText(r, timelineEvents_[scrollOff + r], theme.text.secondary, theme.text.accent);
                }
            }
            else if (activeTab_ == BottomTab::CALLSTACK)
            {
                totalLines = (int)callstackFrames_.size();
                if (totalLines == 0)
                {
                    drawRowText(0, "No call stack. Start a debug session with F5.", theme.text.muted);
                }
                else
                {
                    int maxScr = std::max(0, totalLines - visCap);
                    scrollOff = std::clamp(callstackScrollOffset_, 0, maxScr);
                    for (int r = 0; r < visCap && scrollOff + r < totalLines; ++r)
                    {
                        int idx = scrollOff + r;
                        int ry = bodyTop + r * rowH;
                        if (idx == callstackSelectedFrame_)
                        {
                            ui.fillRoundedRect({contentRect.x + 6, ry + 1, contentRect.w - 18, rowH - 2}, 5.0f, theme.controls.itemSelected);
                            float cy = ry + rowH * 0.5f;
                            ui.fillTriangle({static_cast<float>(padX), cy - 4.0f},
                                            {static_cast<float>(padX), cy + 4.0f},
                                            {static_cast<float>(padX + 6), cy}, theme.text.accent);
                        }
                        else if (idx == pixelContentHoverRow_)
                        {
                            ui.fillRoundedRect({contentRect.x + 6, ry + 1, contentRect.w - 18, rowH - 2}, 5.0f, theme.controls.itemHover);
                        }
                        ui.drawText(padX + 14, ry + (rowH - textH) / 2, callstackFrames_[idx],
                                    UIFontRole::UIRegular, idx == callstackSelectedFrame_ ? theme.text.primary : theme.text.secondary, maxW - 14);
                    }
                }
            }
            else if (activeTab_ == BottomTab::HELP)
            {
                const auto &entries = helpEntries();
                totalLines = (int)entries.size();
                int maxScr = std::max(0, totalLines - visCap);
                scrollOff = std::clamp(helpScrollOffset_, 0, maxScr);
                for (int r = 0; r < visCap && scrollOff + r < totalLines; ++r)
                {
                    const auto &he = entries[scrollOff + r];
                    int ry = bodyTop + r * rowH;
                    if (he.first.empty())
                    {
                        if (!he.second.empty())
                        {
                            ui.drawText(padX, ry + (rowH - semiH) / 2, he.second, UIFontRole::UISemiBold, theme.text.accent, maxW);
                            ui.drawHairlineH(padX, ry + rowH - 1, std::min(maxW, 280), theme.surfaces.borderSubtle);
                        }
                    }
                    else
                    {
                        ui.drawText(padX, ry + (rowH - textH) / 2, he.first, UIFontRole::UISemiBold, theme.text.primary, 190);
                        ui.drawText(padX + 200, ry + (rowH - textH) / 2, he.second, UIFontRole::UIRegular, theme.text.secondary, std::max(40, maxW - 200));
                    }
                }
            }

            lastPixelTotalLines_ = totalLines;
            if (totalLines > visCap)
            {
                int maxScr = std::max(1, totalLines - visCap);
                float visRatio = static_cast<float>(visCap) / static_cast<float>(totalLines);
                float scrRatio = static_cast<float>(scrollOff) / static_cast<float>(maxScr);
                ui.drawScrollbar({contentRect.x + contentRect.w - 10, contentRect.y, 10, contentRect.h},
                                 visRatio, scrRatio, theme, draggingPixelScrollbar_ || hoveringPixelScrollbar_);
            }

            ui.popClip();
        }

        bool handlePixelContentClick(int localX, int localY)
        {
            if (!usesPixelContent() || lastPixelContentRect_.empty())
                return false;

            if (localX >= lastPixelContentRect_.w - 12 && lastPixelTotalLines_ > lastPixelVisCap_)
            {
                draggingPixelScrollbar_ = true;
                handlePixelContentDrag(localX, localY);
                return true;
            }

            const int rowH = 22;
            const bool hasTableHeader = (activeTab_ == BottomTab::VARIABLES && !variables_.empty()) ||
                                        (activeTab_ == BottomTab::OBJECTS && !staticSymbols_.empty());
            const int headerOffset = 4 + (hasTableHeader ? 24 : 0);
            if (localY < headerOffset)
                return false;

            int row = (localY - headerOffset) / rowH;
            if (activeTab_ == BottomTab::VARIABLES && !variables_.empty())
            {
                auto displayRows = buildVarDisplayRows();
                int idx = varScrollOffset_ + row;
                if (idx >= 0 && idx < (int)displayRows.size() && displayRows[idx].lifecycleIdx < 0)
                {
                    const auto *targetVar = displayRows[idx].var;
                    for (auto &v : variables_)
                    {
                        if (&v == targetVar)
                        {
                            v.expanded = !v.expanded;
                            return true;
                        }
                    }
                }
            }
            else if (activeTab_ == BottomTab::OBJECTS && !staticSymbols_.empty())
            {
                int idx = objScrollOffset_ + row;
                if (idx >= 0 && idx < (int)staticSymbols_.size())
                {
                    const auto &s = staticSymbols_[idx];
                    if (!s.lines.empty())
                    {
                        try
                        {
                            int ln = std::stoi(s.lines);
                            if (ln > 0 && onJumpToLine_)
                                onJumpToLine_(ln);
                        }
                        catch (...)
                        {
                        }
                    }
                    return true;
                }
            }
            else if (activeTab_ == BottomTab::CALLSTACK && !callstackFrames_.empty())
            {
                int idx = callstackScrollOffset_ + row;
                if (idx >= 0 && idx < (int)callstackFrames_.size())
                {
                    callstackSelectedFrame_ = idx;
                    return true;
                }
            }
            return false;
        }

        bool handlePixelContentDrag(int /*localX*/, int localY)
        {
            if (!draggingPixelScrollbar_ || lastPixelContentRect_.h <= 0 || lastPixelTotalLines_ <= lastPixelVisCap_)
                return false;

            int maxScr = std::max(0, lastPixelTotalLines_ - lastPixelVisCap_);
            float ratio = std::clamp(static_cast<float>(localY) / static_cast<float>(lastPixelContentRect_.h), 0.0f, 1.0f);
            activeScrollOffset() = static_cast<int>(std::lround(ratio * maxScr));
            return true;
        }

        void handlePixelContentRelease()
        {
            draggingPixelScrollbar_ = false;
            draggingTermScrollbar_ = false;
            if (auto *t = activeTerm(); t && termMouseDown_)
                t->mouseUp(lastTermRow_, lastTermCol_, SDL_BUTTON_LEFT, SDL_GetModState());
            termMouseDown_ = false;
        }
        bool isDraggingPixelScrollbar() const { return draggingPixelScrollbar_ || draggingTermScrollbar_; }

        void handleTerminalMouseDrag(int localRow, int localCol)
        {
            if (activeTab_ == BottomTab::TERMINAL && localRow >= 1)
            {
                if (auto *t = activeTerm())
                {
                    Rect ar = termMgr_.activeCellRect();
                    int rOff = ar.h > 0 ? ar.y : 1;
                    int cOff = ar.w > 0 ? ar.x : 0;
                    lastTermRow_ = localRow - rOff;
                    lastTermCol_ = localCol - cOff;
                    t->mouseMove(lastTermRow_, lastTermCol_, true, SDL_GetModState());
                }
            }
        }

        bool hasTerminalSelection() const
        {
            auto *t = activeTerm();
            return activeTab_ == BottomTab::TERMINAL && t && t->hasSelection();
        }

        std::string getTerminalSelectedText() const
        {
            auto *t = activeTerm();
            return (activeTab_ == BottomTab::TERMINAL && t) ? t->getSelectedText() : "";
        }

        bool isPointInStdinBox(int /*localX*/, int localY) const
        {
            return activeTab_ == BottomTab::OUTPUT &&
                   isExecuting_.load() && childStdinFd_.load() >= 0 &&
                   !lastPixelContentRect_.empty() &&
                   localY >= lastPixelContentRect_.h - 28 && localY < lastPixelContentRect_.h;
        }

        void handlePixelContentMotion(int localX, int localY)
        {
            if (localX < 0 || localY < 0 || lastPixelContentRect_.empty())
            {
                pixelContentHoverRow_ = -1;
                hoveringPixelScrollbar_ = false;
                return;
            }
            hoveringPixelScrollbar_ = (localX >= lastPixelContentRect_.w - 12 && lastPixelTotalLines_ > lastPixelVisCap_);
            const int rowH = 22;
            const bool hasTableHeader = (activeTab_ == BottomTab::VARIABLES && !variables_.empty()) ||
                                        (activeTab_ == BottomTab::OBJECTS && !staticSymbols_.empty());
            const int headerOffset = 4 + (hasTableHeader ? 24 : 0);
            if (localY < headerOffset)
            {
                pixelContentHoverRow_ = -1;
                return;
            }
            pixelContentHoverRow_ = activeScrollOffset() + (localY - headerOffset) / rowH;
        }

        // ── Tab management ──────────────────────────────────────────

        BottomTab activeTab() const { return activeTab_; }
        void setActiveTab(BottomTab tab)
        {
            activeTab_ = tab;
            syncSmoothScrollToTab();
        }
        void setHoverCol(int col) { hoverCol_ = col; }
        void setHoverRow(int row) { hoverRow_ = row; }
        void handleTabBarClick(int localCol)
        {
            std::vector<std::pair<std::string, BottomTab>> tabs = {
                {"TERMINAL", BottomTab::TERMINAL},
                {"OUTPUT", BottomTab::OUTPUT},
                {"DIAGNOSTICS", BottomTab::DIAGNOSTICS},
                {"VARIABLES", BottomTab::VARIABLES},
                {"OBJECTS", BottomTab::OBJECTS},
                {"LIFECYCLE", BottomTab::LIFECYCLE},
                {"TIMELINE", BottomTab::TIMELINE},
                {"CALLSTACK", BottomTab::CALLSTACK},
                {"HELP", BottomTab::HELP},
            };

            int virtualCol = std::max(0, tabBarScrollOffset_) + std::max(0, localCol);
            int col = 0;
            for (auto &[label, tab] : tabs)
            {
                std::string text = " " + label + " ";
                int textLen = utf8Len(text);
                int tabEnd = col + textLen;
                if (virtualCol >= col && virtualCol < tabEnd)
                {
                    activeTab_ = tab;
                    syncSmoothScrollToTab();
                    return;
                }
                col = tabEnd + 1; // +1 for separator
            }
        }

        void scrollTabBar(int delta)
        {
            int maxScroll = std::max(0, tabBarTotalWidth() - rect_.w);
            tabBarScrollOffset_ = std::clamp(tabBarScrollOffset_ + delta, 0, maxScroll);
        }
        void cycleTab()
        {
            int t = static_cast<int>(activeTab_);
            t = (t + 1) % 9;
            activeTab_ = static_cast<BottomTab>(t);
            syncSmoothScrollToTab();
        }

        void cycleTabPrev()
        {
            int t = static_cast<int>(activeTab_);
            t = (t + 8) % 9;
            activeTab_ = static_cast<BottomTab>(t);
            syncSmoothScrollToTab();
        }

        // Clear output log
        void clearOutput()
        {
            std::lock_guard<std::mutex> lock(outputMutex_);
            fileOutputLog_.clear();
            maxOutputLineWidth_ = 0;
            fileScrollOffset_ = 0;
            if (smoothScrollTab_ == BottomTab::OUTPUT)
            {
                smoothScrollPos_ = 0.0f;
                smoothScrollTarget_ = 0.0f;
            }
        }

        // ── Streaming command execution ─────────────────────────────────
        // Forks a child, streams stdout/stderr into fileOutputLog_ line-by-line
        // in real time, and keeps childStdinFd_ open for interactive input.
        // Called from the execution thread (runCode/runFile).
        void runCommandStreaming(const std::string &cmd, int &exitCode)
        {
            int pipeOut[2]; // child stdout/stderr → parent reads
            int pipeIn[2];  // parent writes → child stdin
            if (pipe(pipeOut) != 0)
            {
                exitCode = -1;
                return;
            }
            if (pipe(pipeIn) != 0)
            {
                close(pipeOut[0]);
                close(pipeOut[1]);
                exitCode = -1;
                return;
            }

            pid_t pid = fork();
            if (pid < 0)
            {
                close(pipeOut[0]);
                close(pipeOut[1]);
                close(pipeIn[0]);
                close(pipeIn[1]);
                exitCode = -1;
                return;
            }

            if (pid == 0)
            {
                // Child
                setsid();
                close(pipeOut[0]);
                close(pipeIn[1]);
                dup2(pipeIn[0], STDIN_FILENO);
                dup2(pipeOut[1], STDOUT_FILENO);
                dup2(pipeOut[1], STDERR_FILENO);
                close(pipeIn[0]);
                close(pipeOut[1]);
                execl("/bin/sh", "sh", "-c", cmd.c_str(), nullptr);
                _exit(127);
            }

            // Parent
            close(pipeOut[1]);
            close(pipeIn[0]);
            runningChildPid_.store(pid);
            {
                std::lock_guard<std::mutex> lock(stdinMutex_);
                childStdinFd_.store(pipeIn[1]);
            }

            // Make stdout pipe non-blocking so we can poll
            int flags = fcntl(pipeOut[0], F_GETFL, 0);
            fcntl(pipeOut[0], F_SETFL, flags | O_NONBLOCK);

            // Helper: flush lineBuffer as a partial line (e.g. input prompt)
            std::string lineBuffer;
            char buf[4096];
            bool childDone = false;

            auto flushLineBuffer = [&]()
            {
                if (!lineBuffer.empty())
                {
                    REPLLine line;
                    line.text = lineBuffer;
                    line.kind = REPLLine::OUTPUT;
                    {
                        std::lock_guard<std::mutex> lock(outputMutex_);
                        fileOutputLog_.push_back(line);
                        fileScrollOffset_ = std::max(0,
                                                     (int)fileOutputLog_.size() - contentHeight());
                    }
                    lineBuffer.clear();
                }
            };

            while (!childDone)
            {
                // Use select() with timeout to detect when child is blocked (waiting for input)
                fd_set readfds;
                FD_ZERO(&readfds);
                FD_SET(pipeOut[0], &readfds);
                struct timeval tv;
                tv.tv_sec = 0;
                tv.tv_usec = 50000; // 50ms timeout

                int sel = select(pipeOut[0] + 1, &readfds, nullptr, nullptr, &tv);

                // Check if child exited (non-blocking)
                int status = 0;
                pid_t w = waitpid(pid, &status, WNOHANG);
                if (w > 0)
                {
                    childDone = true;
                    exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
                }

                if (sel > 0)
                {
                    // Data available — read it
                    ssize_t n;
                    while ((n = read(pipeOut[0], buf, sizeof(buf))) > 0)
                    {
                        for (ssize_t i = 0; i < n; i++)
                        {
                            if (buf[i] == '\n')
                            {
                                REPLLine line;
                                line.text = lineBuffer;
                                line.kind = REPLLine::OUTPUT;
                                {
                                    std::lock_guard<std::mutex> lock(outputMutex_);
                                    fileOutputLog_.push_back(line);
                                    if ((int)line.text.size() > maxOutputLineWidth_)
                                        maxOutputLineWidth_ = (int)line.text.size();
                                    fileScrollOffset_ = std::max(0,
                                                                 (int)fileOutputLog_.size() - contentHeight());
                                }
                                lineBuffer.clear();
                            }
                            else if (buf[i] == '\r')
                            {
                                // Carriage return means "return to start of line".
                                // Reset the in-progress line so redraw-style terminal
                                // output does not duplicate/cross text.
                                lineBuffer.clear();
                            }
                            else
                            {
                                lineBuffer += buf[i];
                            }
                        }
                    }
                }
                else if (sel == 0)
                {
                    // Timeout — no data for 50ms. If there's a partial line in the buffer,
                    // flush it (it's likely an input() prompt waiting for user input).
                    flushLineBuffer();
                }
            }

            // Final drain — read any remaining data after child exit
            {
                ssize_t n;
                while ((n = read(pipeOut[0], buf, sizeof(buf))) > 0)
                {
                    for (ssize_t i = 0; i < n; i++)
                    {
                        if (buf[i] == '\n')
                        {
                            REPLLine line;
                            line.text = lineBuffer;
                            line.kind = REPLLine::OUTPUT;
                            {
                                std::lock_guard<std::mutex> lock(outputMutex_);
                                fileOutputLog_.push_back(line);
                                if ((int)line.text.size() > maxOutputLineWidth_)
                                    maxOutputLineWidth_ = (int)line.text.size();
                            }
                            lineBuffer.clear();
                        }
                        else if (buf[i] == '\r')
                        {
                            lineBuffer.clear();
                        }
                        else
                        {
                            lineBuffer += buf[i];
                        }
                    }
                }
            }

            // Flush any remaining partial line
            flushLineBuffer();

            close(pipeOut[0]);
            runningChildPid_.store(0);
            {
                std::lock_guard<std::mutex> lock(stdinMutex_);
                int stdinFd = childStdinFd_.exchange(-1);
                if (stdinFd >= 0)
                    close(stdinFd);
            }

            // If we haven't reaped yet (shouldn't happen but just in case)
            if (!childDone)
            {
                int status = 0;
                waitpid(pid, &status, 0);
                exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
            }

            // Update scroll to end
            {
                std::lock_guard<std::mutex> lock(outputMutex_);
                fileScrollOffset_ = std::max(0,
                                             (int)fileOutputLog_.size() - contentHeight());
            }
        }

        // ── Run selection in REPL (Ctrl+Enter) — async ────────────────

        void runCode(const std::string &code, const std::string &sourceDir = "")
        {
            if (isExecuting_.load())
                return; // Already running

            // Clear previous output for a fresh run
            fileOutputLog_.clear();
            maxOutputLineWidth_ = 0;
            stdinInputBuffer_.clear();
            stdinCursor_ = 0;

            // Show what we're running (first line as header)
            REPLLine header;
            std::string firstLine = code;
            auto nlPos = firstLine.find('\n');
            if (nlPos != std::string::npos)
            {
                int lineCount = 1;
                for (char c : code)
                    if (c == '\n')
                        lineCount++;
                header.text = "⏳ [Running " + std::to_string(lineCount) + " lines to cursor]";
            }
            else
            {
                header.text = "⏳ [Running: " + firstLine + "]";
            }
            header.kind = REPLLine::INFO;
            fileOutputLog_.push_back(header);

            // Switch to output tab so user sees the running indicator
            activeTab_ = BottomTab::OUTPUT;
            fileScrollOffset_ = 0;

            isExecuting_.store(true);

            // Join any previous thread
            if (execThread_.joinable())
                execThread_.join();

            execThread_ = std::thread([this, code, sourceDir]()
                                      {
                // Write code to temp file
                std::string tmpDir = "/tmp/xell";
                std::filesystem::create_directories(tmpDir);
                std::string tmpFile = tmpDir + "/xell_run_" + std::to_string(getpid()) + ".xel";
                {
                    FILE *f = fopen(tmpFile.c_str(), "w");
                    if (f) { fprintf(f, "%s\n", code.c_str()); fclose(f); }
                }
                std::string xellBin = session_.getXellBin();
                std::string cmd = xellBin + " \"" + tmpFile + "\"";
                if (!sourceDir.empty())
                    cmd += " --source-dir \"" + sourceDir + "\"";
                int exitCode = 0;
                runCommandStreaming(cmd, exitCode);
                // Build result for polling
                {
                    std::lock_guard<std::mutex> lock(execMutex_);
                    pendingResult_.exitCode = exitCode;
                    lastExitCode_.store(exitCode);
                    pendingResult_.output.clear();
                    pendingResult_.errors.clear();
                    pendingResult_.variables = session_.inspectVariablesFromFile(tmpFile);
                    resultReady_.store(true);
                }
                isExecuting_.store(false); });
        }

        void runShellCommand(const std::string &label, const std::string &cmd, const std::string &cwd = "")
        {
            if (cmd.empty() || isExecuting_.load())
                return;

            fileOutputLog_.clear();
            maxOutputLineWidth_ = 0;
            stdinInputBuffer_.clear();
            stdinCursor_ = 0;

            REPLLine header;
            header.text = "⏳ [" + label + "]";
            header.kind = REPLLine::INFO;
            fileOutputLog_.push_back(header);

            activeTab_ = BottomTab::OUTPUT;
            fileScrollOffset_ = 0;
            isExecuting_.store(true);

            if (execThread_.joinable())
                execThread_.join();

            execThread_ = std::thread([this, cmd, cwd]()
                                      {
                std::string fullCmd = cwd.empty() ? cmd : ("cd \"" + cwd + "\" && " + cmd);
                int exitCode = 0;
                runCommandStreaming(fullCmd, exitCode);
                {
                    std::lock_guard<std::mutex> lock(execMutex_);
                    pendingResult_.exitCode = exitCode;
                    lastExitCode_.store(exitCode);
                    pendingResult_.output.clear();
                    pendingResult_.errors.clear();
                    pendingResult_.variables.clear();
                    resultReady_.store(true);
                }
                isExecuting_.store(false); });
        }

        // ── Run file — async ─────────────────────────

        void runFile(const std::string &filePath)
        {
            if (isExecuting_.load())
                return;

            fileOutputLog_.clear();
            maxOutputLineWidth_ = 0;
            stdinInputBuffer_.clear();
            stdinCursor_ = 0;

            REPLLine header;
            header.text = "⏳ [Running: " + std::filesystem::path(filePath).filename().string() + "]";
            header.kind = REPLLine::INFO;
            fileOutputLog_.push_back(header);

            // Switch to output tab so user sees the running indicator
            activeTab_ = BottomTab::OUTPUT;
            fileScrollOffset_ = 0;

            isExecuting_.store(true);

            if (execThread_.joinable())
                execThread_.join();

            execThread_ = std::thread([this, filePath]()
                                      {
                std::string xellBin = session_.getXellBin();
                std::string cmd = xellBin + " \"" + filePath + "\"";
                int exitCode = 0;
                runCommandStreaming(cmd, exitCode);
                // Build result for polling
                {
                    std::lock_guard<std::mutex> lock(execMutex_);
                    pendingResult_.exitCode = exitCode;
                    lastExitCode_.store(exitCode);
                    pendingResult_.output.clear();
                    pendingResult_.errors.clear();
                    // Inspect variables from the file
                    pendingResult_.variables = session_.inspectVariablesFromFile(filePath);
                    resultReady_.store(true);
                }
                isExecuting_.store(false); });
        }

        // Check if code is currently executing
        bool isExecuting() const { return isExecuting_.load(); }
        int lastExitCode() const { return lastExitCode_.load(); }

        // Check if a child process is running and has stdin open (waiting for input)
        bool isWaitingForInput() const
        {
            return isExecuting_.load() && childStdinFd_.load() >= 0;
        }

        // Poll for async execution results (called from tick or render)
        bool pollAsyncResult()
        {
            if (!resultReady_.load())
                return false;

            REPLSession::ExecResult result;
            {
                std::lock_guard<std::mutex> lock(execMutex_);
                result = std::move(pendingResult_);
                resultReady_.store(false);
            }

            {
                std::lock_guard<std::mutex> lock(outputMutex_);

                // Update header to remove spinner
                if (!fileOutputLog_.empty() && fileOutputLog_[0].kind == REPLLine::INFO)
                {
                    auto &hdr = fileOutputLog_[0].text;
                    // ⏳ is 3 bytes in UTF-8: e2 8f b3
                    if (hdr.size() > 3 && hdr.substr(0, 3) == "\xe2\x8f\xb3")
                    {
                        std::string rest = hdr.substr(3); // " [Running ...]"
                        if (result.exitCode == 0)
                            hdr = "\xe2\x9c\x93" + rest; // ✓
                        else
                            hdr = "\xe2\x9c\x97" + rest; // ✗
                    }
                }

                // Output lines are already streamed by runCommandStreaming —
                // only add any residual output/errors from the result if present.
                if (!result.output.empty())
                {
                    std::string line;
                    for (char c : result.output)
                    {
                        if (c == '\n')
                        {
                            REPLLine out;
                            out.text = line;
                            out.kind = REPLLine::OUTPUT;
                            fileOutputLog_.push_back(out);
                            line.clear();
                        }
                        else
                        {
                            line += c;
                        }
                    }
                    if (!line.empty())
                    {
                        REPLLine out;
                        out.text = line;
                        out.kind = REPLLine::OUTPUT;
                        fileOutputLog_.push_back(out);
                    }
                }

                if (!result.errors.empty())
                {
                    REPLLine err;
                    err.text = result.errors;
                    err.kind = REPLLine::ERROR;
                    fileOutputLog_.push_back(err);
                }

                // Exit code footer
                REPLLine footer;
                footer.text = "[Exit code: " + std::to_string(result.exitCode) + "]";
                footer.kind = (result.exitCode == 0) ? REPLLine::INFO : REPLLine::ERROR;
                fileOutputLog_.push_back(footer);

                // Auto-scroll to bottom
                fileScrollOffset_ = std::max(0, (int)fileOutputLog_.size() - contentHeight());
            }

            variables_ = result.variables;
            mergeStaticInfo(); // Enrich runtime vars with static scope/lines info
            return true;
        }

        // ── Inline evaluation (Ctrl+Shift+E) ────────────────────────

        std::string evalInline(const std::string &expression)
        {
            return session_.evalExpression(expression);
        }

        // ── Ghost text for inline eval result ────────────────────────

        struct GhostText
        {
            int line = -1;
            std::string text;
        };

        GhostText ghostText() const { return ghostText_; }

        void setGhostText(int line, const std::string &text)
        {
            ghostText_.line = line;
            ghostText_.text = text;
        }

        void clearGhostText()
        {
            ghostText_.line = -1;
            ghostText_.text.clear();
        }

        // ── Diagnostics integration ─────────────────────────────────

        void setDiagnosticLines(const std::vector<std::string> &lines)
        {
            diagnosticLines_ = lines;
        }

        // Append a single line to the output log (for emergency stop messages, etc.)
        void appendOutputLine(const std::string &text, REPLLine::Kind kind)
        {
            REPLLine line;
            line.text = text;
            line.kind = kind;
            std::lock_guard<std::mutex> lock(outputMutex_);
            fileOutputLog_.push_back(line);
            if ((int)line.text.size() > maxOutputLineWidth_)
                maxOutputLineWidth_ = (int)line.text.size();
            fileScrollOffset_ = std::max(0, (int)fileOutputLog_.size() - contentHeight());
        }

        // ── Command input (terminal tab) ─────────────────────────────

        void handleChar(char ch)
        {
            if (activeTab_ != BottomTab::TERMINAL)
                return;

            if (ch == '\n' || ch == '\r')
            {
                // Submit command
                if (!inputLine_.empty())
                {
                    runCode(inputLine_);
                    inputLine_.clear();
                    inputCursor_ = 0;
                }
            }
            else if (ch == '\b' || ch == 127)
            {
                if (inputCursor_ > 0)
                {
                    inputLine_.erase(inputCursor_ - 1, 1);
                    inputCursor_--;
                }
            }
            else
            {
                inputLine_.insert(inputCursor_, 1, ch);
                inputCursor_++;
            }
        }

        void handleTextInput(const std::string &text)
        {
            if (activeTab_ == BottomTab::TERMINAL)
            {
                if (renamingTermSessionId_ >= 0)
                {
                    termRenameCursor_ = std::clamp(termRenameCursor_, 0, static_cast<int>(termRenameText_.size()));
                    termRenameText_.insert(termRenameCursor_, text);
                    termRenameCursor_ += static_cast<int>(text.size());
                    return;
                }
                ensureTerminalStarted();
                if (auto *t = activeTerm(); t && t->isRunning())
                {
                    t->handleTextInput(text);
                    return;
                }
            }
            // Interactive stdin input when a process is running and waiting for input
            if (isExecuting_.load() && childStdinFd_.load() >= 0)
            {
                stdinInputBuffer_.insert(stdinCursor_, text);
                stdinCursor_ += (int)text.size();
                return;
            }
        }

        void openTerminalAtDirectory(const std::string &dir)
        {
            setActiveTab(BottomTab::TERMINAL);
            userKilledAllTerminals_ = false;
            if (dir.empty())
            {
                ensureTerminalStarted();
                return;
            }
            // A new tab that starts in `dir` — works for any shell.
            termMgr_.createSession(std::max(2, rect_.h - 1), std::max(4, rect_.w), true, dir);
        }

        // ── Jump-to-line callback (wired by LayoutManager) ─────────

        void setOnJumpToLine(std::function<void(int)> cb) { onJumpToLine_ = cb; }
        void setOnOpenFileAtLine(std::function<void(const std::string &, int)> cb) { onOpenFileAtLine_ = cb; }

        // Set lifecycle provider: given a variable name, returns lifecycle events as strings
        void setLifecycleProvider(std::function<std::vector<std::string>(const std::string &)> fn)
        {
            lifecycleProvider_ = fn;
        }

        // Switch to LIFECYCLE tab and show lifecycle for a given variable
        void showLifecycleFor(const std::string &varName)
        {
            lifecycleVarName_ = varName;
            lifecycleEvents_.clear();
            lifecycleScrollOffset_ = 0;

            // Lazy fetch: only call provider if we have one
            if (lifecycleProvider_)
                lifecycleEvents_ = lifecycleProvider_(varName);

            activeTab_ = BottomTab::LIFECYCLE;
        }

        // ── Timeline tab API ─────────────────────────────────────────

        void setTimelineEvents(const std::vector<std::string> &events)
        {
            timelineEvents_ = events;
            timelineScrollOffset_ = 0;
        }

        void appendTimelineEvent(const std::string &event)
        {
            timelineEvents_.push_back(event);
        }

        void clearTimeline()
        {
            timelineEvents_.clear();
            timelineScrollOffset_ = 0;
        }

        // ── Call Stack tab API ───────────────────────────────────────

        void setCallStack(const std::vector<std::string> &frames)
        {
            callstackFrames_ = frames;
            callstackScrollOffset_ = 0;
            callstackSelectedFrame_ = 0;
        }

        void clearCallStack()
        {
            callstackFrames_.clear();
            callstackScrollOffset_ = 0;
            callstackSelectedFrame_ = 0;
        }

        int selectedCallStackFrame() const { return callstackSelectedFrame_; }

        // Jump to a symbol: if sourceFile is set, open that file; otherwise jump in current file
        void jumpToSymbol(const std::string &lines, const std::string &sourceFile)
        {
            int lineNum = 0;
            if (!lines.empty())
            {
                try
                {
                    lineNum = std::stoi(lines);
                }
                catch (...)
                {
                }
            }

            // Resolve target file: explicit sourceFile, or fall back to origin file
            std::string targetFile = !sourceFile.empty() ? sourceFile : originFile_;

            if (!targetFile.empty() && onOpenFileAtLine_)
            {
                // Cross-file or back-to-origin: open the target file at the line
                onOpenFileAtLine_(targetFile, lineNum > 0 ? lineNum : 1);
            }
            else if (lineNum > 0 && onJumpToLine_)
            {
                // Same file: just jump to the line
                onJumpToLine_(lineNum);
            }
        }

        // ── Mouse handling ───────────────────────────────────────────

        bool handleMouseClick(int row, int col, bool /*shift*/) override
        {
            // Row 0 = tab bar — handled by LayoutManager's handleBottomTabClick
            if (row == 0)
                return false; // let parent handle tab bar

            if (activeTab_ == BottomTab::TERMINAL)
            {
                if (auto *t = activeTerm())
                {
                    Rect ar = termMgr_.activeCellRect();
                    int rOff = ar.h > 0 ? ar.y : 1;
                    int cOff = ar.w > 0 ? ar.x : 0;
                    lastTermRow_ = row - rOff;
                    lastTermCol_ = col - cOff;
                    t->mouseDown(lastTermRow_, lastTermCol_, SDL_BUTTON_LEFT, pendingTermClicks_, SDL_GetModState());
                    termMouseDown_ = true;
                }
                return true;
            }

            int w = rect_.w;

            // VARIABLES tab: column-aware click handling
            if (activeTab_ == BottomTab::VARIABLES && row >= 2)
            {
                // Compute column boundaries (same as renderVariables)
                int colName = 1;
                int nameW = std::max(6, w * 20 / 100);
                int colType = colName + nameW;
                int typeW = std::max(5, w * 12 / 100);
                int colValue = colType + typeW;
                int valueW = std::max(8, w * 38 / 100);
                int colScope = colValue + valueW;
                int scopeW = std::max(6, w * 18 / 100);

                auto displayRows = buildVarDisplayRows();
                int idx = varScrollOffset_ + (row - 2);
                if (idx >= 0 && idx < (int)displayRows.size())
                {
                    const auto &dr = displayRows[idx];
                    if (dr.lifecycleIdx >= 0)
                        return true;
                    const auto &v = *dr.var;

                    // Click on NAME column → lifecycle tab + jump to definition
                    if (col >= colName && col < colName + nameW)
                    {
                        showLifecycleFor(v.name);
                        jumpToSymbol(v.lines, v.sourceFile);
                        return true;
                    }

                    // Click on SCOPE column → navigate to scope (cross-file if needed)
                    if (col >= colScope && col < colScope + scopeW)
                    {
                        jumpToSymbol(v.lines, v.sourceFile);
                        return true;
                    }

                    // Click on other columns — do nothing (allow scrollbar, etc.)
                }
                return false;
            }

            // OBJECTS tab: column-aware click handling
            if (activeTab_ == BottomTab::OBJECTS && row >= 2)
            {
                // Compute column boundaries (same as renderObjects)
                int colIcon = 1;
                int iconNameW = std::max(8, w * 30 / 100);
                int colKind = colIcon + iconNameW;
                int kindW = std::max(6, w * 12 / 100);
                int colType = colKind + kindW;
                int typeW = std::max(5, w * 14 / 100);
                int colScope = colType + typeW;
                int scopeW = std::max(6, w * 22 / 100);

                int idx = objScrollOffset_ + (row - 2);
                if (idx >= 0 && idx < (int)staticSymbols_.size())
                {
                    const auto &s = staticSymbols_[idx];

                    // Click on NAME column → lifecycle tab + jump to definition
                    if (col >= colIcon && col < colIcon + iconNameW)
                    {
                        showLifecycleFor(s.name);
                        jumpToSymbol(s.lines, s.sourceFile);
                        return true;
                    }

                    // Click on SCOPE column → navigate to scope (cross-file if needed)
                    if (col >= colScope && col < colScope + scopeW)
                    {
                        jumpToSymbol(s.lines, s.sourceFile);
                        return true;
                    }

                    // Click on other columns — do nothing
                }
                return false;
            }

            // Terminal tab scrollbar click (last column)
            if (activeTab_ == BottomTab::TERMINAL && col == rect_.w - 1 && row > 0)
            {
                if (auto *t = activeTerm())
                {
                    int totalScrollback = t->scrollbackSize();
                    if (totalScrollback > 0)
                    {
                        int termH = rect_.h - 1;
                        int clickPos = row - 1;
                        int scrollOff = totalScrollback * (termH - 1 - clickPos) / std::max(1, termH - 1);
                        scrollOff = std::max(0, std::min(scrollOff, totalScrollback));
                        int currentOff = t->scrollOffset();
                        int diff = scrollOff - currentOff;
                        if (diff > 0)
                            t->scrollUp(diff);
                        else if (diff < 0)
                            t->scrollDown(-diff);
                    }
                    return true;
                }
            }

            // Non-terminal scrollbar click (last column)
            if (activeTab_ != BottomTab::TERMINAL && col == rect_.w - 1 && row > 0)
            {
                int totalLines = activeContentLines();
                int visibleH = contentHeight();
                if (totalLines > visibleH)
                {
                    int trackH = rect_.h - 1;
                    int clickPos = row - 1; // relative to track
                    int maxScroll = std::max(1, totalLines - visibleH);
                    int newOff = std::clamp(clickPos * maxScroll / std::max(1, trackH), 0, maxScroll);
                    if (activeTab_ == BottomTab::OUTPUT)
                    {
                        std::lock_guard<std::mutex> lock(outputMutex_);
                        fileScrollOffset_ = newOff;
                    }
                    else
                    {
                        activeScrollOffset() = newOff;
                    }
                    smoothScrollPos_ = smoothScrollTarget_ = (float)newOff;
                    smoothScrollTab_ = activeTab_;
                }
                return true;
            }

            // Non-terminal horizontal scrollbar click (last row, any col except last)
            if (activeTab_ != BottomTab::TERMINAL && row == rect_.h - 1 && col < rect_.w - 1)
            {
                // Figure out what maxW is for this tab
                int maxW = 0;
                if (activeTab_ == BottomTab::OUTPUT)
                {
                    std::lock_guard<std::mutex> lk(outputMutex_);
                    maxW = maxOutputLineWidth_;
                }
                int contentW = rect_.w - 1;
                if (maxW > contentW)
                {
                    int trackW = contentW;
                    int maxScroll = maxW - contentW;
                    int &hOff = activeHorizontalScrollOffset();
                    hOff = col * maxScroll / std::max(1, trackW - 1);
                    hOff = std::max(0, std::min(hOff, maxScroll));
                }
                return true;
            }

            // Click in content area — just consume the event
            return true;
        }

        bool handleMouseWheel(int delta) override
        {
            if (activeTab_ == BottomTab::TERMINAL)
            {
                // Same wheel policy as the standalone terminal: history,
                // or the program itself (mouse reporting / alt screen).
                if (auto *t = activeTerm())
                    t->wheel(static_cast<float>(delta), std::max(0, lastTermRow_), std::max(0, lastTermCol_), SDL_GetModState());
                return true;
            }
            // All other tabs use smooth vertical scroll
            if (smoothScrollTab_ != activeTab_)
                syncSmoothScrollToTab();
            int maxScroll = usesPixelContent()
                                ? std::max(0, lastPixelTotalLines_ - lastPixelVisCap_)
                                : std::max(0, activeContentLines() - contentHeight());
            float step = (activeTab_ == BottomTab::HELP) ? 1.5f : 2.0f;
            smoothScrollTarget_ = std::clamp(smoothScrollTarget_ - delta * step, 0.0f, (float)maxScroll);
            return true;
        }

        bool tickSmoothScroll(float dt)
        {
            if (activeTab_ == BottomTab::TERMINAL || smoothScrollTab_ != activeTab_)
                return false;
            float diff = smoothScrollTarget_ - smoothScrollPos_;
            if (diff == 0.0f)
                return false;
            if (std::abs(diff) < 0.05f)
                smoothScrollPos_ = smoothScrollTarget_;
            else
                smoothScrollPos_ += diff * std::min(1.0f, dt * 18.0f);

            int maxScroll = usesPixelContent()
                                ? std::max(0, lastPixelTotalLines_ - lastPixelVisCap_)
                                : std::max(0, activeContentLines() - contentHeight());
            int snapped = std::clamp((int)std::round(smoothScrollPos_), 0, maxScroll);
            if (activeTab_ == BottomTab::OUTPUT)
            {
                std::lock_guard<std::mutex> lock(outputMutex_);
                fileScrollOffset_ = snapped;
            }
            else
            {
                activeScrollOffset() = snapped;
            }
            return true;
        }

        bool hasActiveAnimation() const
        {
            return activeTab_ != BottomTab::TERMINAL &&
                   smoothScrollTab_ == activeTab_ &&
                   std::abs(smoothScrollTarget_ - smoothScrollPos_) >= 0.05f;
        }

        // Horizontal scroll (from Shift+wheel or touchpad X-axis swipe)
        bool handleHScroll(int delta)
        {
            if (activeTab_ == BottomTab::TERMINAL)
                return false; // terminal wraps natively

            int maxW = 0;
            if (activeTab_ == BottomTab::OUTPUT)
            {
                std::lock_guard<std::mutex> lk(outputMutex_);
                maxW = maxOutputLineWidth_;
            }
            int contentW = rect_.w - 1;
            int maxScroll = std::max(0, maxW - contentW);

            int &hOff = activeHorizontalScrollOffset();
            hOff += delta;
            hOff = std::max(0, std::min(hOff, maxScroll));
            return true;
        }

        // Handle scrollbar drag (called from layout manager on mouse motion with button held)
        void handleScrollbarDrag(int localRow)
        {
            if (localRow <= 0)
                return;

            if (activeTab_ == BottomTab::TERMINAL)
            {
                if (auto *t = activeTerm())
                {
                    int totalScrollback = t->scrollbackSize();
                    if (totalScrollback > 0)
                    {
                        int termH = rect_.h - 1;
                        int clickPos = localRow - 1;
                        int scrollOff = totalScrollback * (termH - 1 - clickPos) / std::max(1, termH - 1);
                        scrollOff = std::max(0, std::min(scrollOff, totalScrollback));
                        int currentOff = t->scrollOffset();
                        int diff = scrollOff - currentOff;
                        if (diff > 0)
                            t->scrollUp(diff);
                        else if (diff < 0)
                            t->scrollDown(-diff);
                    }
                }
            }
            else
            {
                int totalLines = activeContentLines();
                int visibleH = contentHeight();
                if (totalLines > visibleH)
                {
                    int trackH = rect_.h - 1;
                    int clickPos = localRow - 1;
                    int maxScroll = std::max(1, totalLines - visibleH);
                    int newOff = std::clamp(clickPos * maxScroll / std::max(1, trackH), 0, maxScroll);
                    if (activeTab_ == BottomTab::OUTPUT)
                    {
                        std::lock_guard<std::mutex> lock(outputMutex_);
                        fileScrollOffset_ = newOff;
                    }
                    else
                    {
                        activeScrollOffset() = newOff;
                    }
                    smoothScrollPos_ = smoothScrollTarget_ = (float)newOff;
                    smoothScrollTab_ = activeTab_;
                }
            }
        }

        // Handle horizontal scrollbar drag (localCol = column in panel coordinates)
        void handleHScrollbarDrag(int localCol)
        {
            if (activeTab_ == BottomTab::TERMINAL)
                return;

            int maxW = 0;
            if (activeTab_ == BottomTab::OUTPUT)
            {
                std::lock_guard<std::mutex> lk(outputMutex_);
                maxW = maxOutputLineWidth_;
            }
            int contentW = rect_.w - 1;
            if (maxW <= contentW)
                return;
            int trackW = contentW;
            int maxScroll = maxW - contentW;
            int &hOff = activeHorizontalScrollOffset();
            hOff = localCol * maxScroll / std::max(1, trackW - 1);
            hOff = std::max(0, std::min(hOff, maxScroll));
        }

        // ── Keyboard handling ────────────────────────────────────────

        bool handleKeyDown(const SDL_Event &event) override
        {
            if (event.type != SDL_EVENT_KEY_DOWN)
                return false;

            const auto &key = event.key;
            bool ctrl = (key.mod & SDL_KMOD_CTRL) != 0;
            (void)ctrl;

            // Ctrl+PageDown / Ctrl+PageUp cycles bottom tabs across all tabs
            if (ctrl && key.key == SDLK_PAGEDOWN)
            {
                cycleTab();
                return true;
            }
            if (ctrl && key.key == SDLK_PAGEUP)
            {
                cycleTabPrev();
                return true;
            }

            // Ctrl+L — clear output when on OUTPUT tab
            if (ctrl && key.key == SDLK_L && activeTab_ == BottomTab::OUTPUT)
            {
                clearOutput();
                return true;
            }

            // Ctrl+Left / Ctrl+Right — horizontal scrolling for non-terminal tabs
            if (ctrl && activeTab_ != BottomTab::TERMINAL)
            {
                if (key.key == SDLK_LEFT)
                {
                    int &h = activeHorizontalScrollOffset();
                    h = std::max(0, h - 4);
                    return true;
                }
                if (key.key == SDLK_RIGHT)
                {
                    int &h = activeHorizontalScrollOffset();
                    h += 4;
                    return true;
                }
            }

            // If TERMINAL tab is active, handle inline rename or forward keys to active embedded terminal
            if (activeTab_ == BottomTab::TERMINAL)
            {
                if (renamingTermSessionId_ >= 0)
                {
                    termRenameCursor_ = std::clamp(termRenameCursor_, 0, static_cast<int>(termRenameText_.size()));
                    if (key.key == SDLK_RETURN || key.key == SDLK_KP_ENTER)
                    {
                        termMgr_.renameSession(renamingTermSessionId_, termRenameText_);
                        renamingTermSessionId_ = -1;
                        return true;
                    }
                    if (key.key == SDLK_ESCAPE)
                    {
                        renamingTermSessionId_ = -1;
                        return true;
                    }
                    if (key.key == SDLK_BACKSPACE)
                    {
                        if (termRenameCursor_ > 0)
                        {
                            termRenameText_.erase(termRenameCursor_ - 1, 1);
                            termRenameCursor_--;
                        }
                        return true;
                    }
                    if (key.key == SDLK_LEFT)
                    {
                        if (termRenameCursor_ > 0)
                            termRenameCursor_--;
                        return true;
                    }
                    if (key.key == SDLK_RIGHT)
                    {
                        if (termRenameCursor_ < static_cast<int>(termRenameText_.size()))
                            termRenameCursor_++;
                        return true;
                    }
                    if (key.key == SDLK_HOME)
                    {
                        termRenameCursor_ = 0;
                        return true;
                    }
                    if (key.key == SDLK_END)
                    {
                        termRenameCursor_ = static_cast<int>(termRenameText_.size());
                        return true;
                    }
                    return !ctrl && !(key.mod & SDL_KMOD_ALT);
                }
                ensureTerminalStarted();
                if (auto *t = activeTerm(); t && t->isRunning())
                {
                    t->handleKeyEvent(event);
                    return true;
                }
            }

            // Interactive stdin input when a process is running and waiting for input.
            // Switch to OUTPUT tab and intercept keys regardless of current tab.
            if (isExecuting_.load() && childStdinFd_.load() >= 0)
            {
                activeTab_ = BottomTab::OUTPUT; // ensure user sees the output
                if (key.key == SDLK_RETURN || key.key == SDLK_KP_ENTER)
                {
                    // Send input to child process
                    if (sendInput(stdinInputBuffer_))
                    {
                        // Echo input to output log
                        REPLLine echo;
                        echo.text = "> " + stdinInputBuffer_;
                        echo.kind = REPLLine::INFO;
                        {
                            std::lock_guard<std::mutex> lock(outputMutex_);
                            fileOutputLog_.push_back(echo);
                        }
                    }
                    stdinInputBuffer_.clear();
                    stdinCursor_ = 0;
                    return true;
                }
                else if (key.key == SDLK_BACKSPACE)
                {
                    if (stdinCursor_ > 0 && !stdinInputBuffer_.empty())
                    {
                        stdinInputBuffer_.erase(stdinCursor_ - 1, 1);
                        stdinCursor_--;
                    }
                    return true;
                }
                else if (key.key == SDLK_LEFT)
                {
                    if (stdinCursor_ > 0)
                        stdinCursor_--;
                    return true;
                }
                else if (key.key == SDLK_RIGHT)
                {
                    if (stdinCursor_ < (int)stdinInputBuffer_.size())
                        stdinCursor_++;
                    return true;
                }
                // Let scroll keys fall through
                else if (key.key != SDLK_UP && key.key != SDLK_DOWN &&
                         key.key != SDLK_PAGEUP && key.key != SDLK_PAGEDOWN &&
                         key.key != SDLK_TAB)
                {
                    // Regular printable keys: consume the KEYDOWN so it doesn't
                    // fall through to the editor. The actual text arrives via
                    // SDL_EVENT_TEXT_INPUT which is handled in handleTextInput().
                    return true;
                }
            }

            switch (key.key)
            {
            case SDLK_TAB:
                cycleTab();
                return true;

            case SDLK_UP:
                scrollUp();
                return true;

            case SDLK_DOWN:
                scrollDown();
                return true;

            case SDLK_PAGEUP:
                for (int i = 0; i < contentHeight(); i++)
                    scrollUp();
                return true;

            case SDLK_PAGEDOWN:
                for (int i = 0; i < contentHeight(); i++)
                    scrollDown();
                return true;

            default:
                break;
            }

            return false;
        }

        // ── Rendering ────────────────────────────────────────────────

        std::vector<std::vector<Cell>> render() const override
        {
            int w = rect_.w;
            int h = rect_.h;
            if (w <= 0 || h <= 0)
                return {};
            std::vector<std::vector<Cell>> cells(h, std::vector<Cell>(w));

            // Fill background
            for (int r = 0; r < h; r++)
                for (int c = 0; c < w; c++)
                {
                    cells[r][c].ch = U' ';
                    cells[r][c].bg = contentBg_;
                    cells[r][c].fg = contentFg_;
                    cells[r][c].dirty = true;
                }

            // Tab bar (row 0)
            if (pixelTabBar_)
            {
                for (int c = 0; c < w; ++c)
                {
                    cells[0][c].ch = U' ';
                    cells[0][c].bg = tabBarBg_;
                    cells[0][c].fg = tabInactiveFg_;
                    cells[0][c].dirty = true;
                }
            }
            else
            {
                renderTabBar(cells[0], w);
            }

            // Content area (skip cell-grid drawing for non-terminal pixel tabs)
            if (!usesPixelContent())
            {
                renderREPL(cells, w, h);
            }

            return cells;
        }

        // ── Accessors ────────────────────────────────────────────────

        const std::vector<VarEntry> &variables() const { return variables_; }
        void setVariables(std::vector<VarEntry> vars) { variables_ = std::move(vars); }
        const std::deque<REPLLine> &outputLog() const { return outputLog_; }
        const std::vector<REPLLine> &fileOutputLog() const { return fileOutputLog_; }

        REPLSession &session() { return session_; }

        // ── Static symbol loading (from --check-symbols JSON) ────────

        void loadStaticSymbols(const std::string &json, const std::string &originFile = "")
        {
            staticSymbols_.clear();
            originFile_ = originFile; // Store origin file for bidirectional navigation
            if (json.empty() || json[0] != '[')
                return;

            // Lightweight JSON array-of-objects parser
            size_t pos = 1; // skip '['
            while (pos < json.size())
            {
                // Find next '{'
                pos = json.find('{', pos);
                if (pos == std::string::npos)
                    break;
                size_t objStart = pos;
                size_t objEnd = findJsonObjectEnd(json, objStart);
                if (objEnd == std::string::npos)
                    break;
                pos = objStart + 1; // skip '{'

                VarEntry entry;
                std::string lineEnd;
                std::string parentScope;  // raw parentScope from JSON
                std::string scopeTypeRaw; // raw scopeType from JSON

                // Parse key-value pairs until '}'
                while (pos < objEnd)
                {
                    // Skip whitespace and commas
                    while (pos < objEnd && (json[pos] == ' ' || json[pos] == ',' || json[pos] == '\n' || json[pos] == '\r' || json[pos] == '\t'))
                        pos++;
                    if (pos >= objEnd)
                        break;

                    // Parse key
                    std::string key = parseJsonString(json, pos);
                    // Skip ':'
                    while (pos < objEnd && json[pos] != ':')
                        pos++;
                    if (pos < objEnd)
                        pos++; // skip ':'
                    while (pos < objEnd && json[pos] == ' ')
                        pos++;

                    // Parse value
                    if (pos < objEnd && json[pos] == '"')
                    {
                        std::string val = parseJsonString(json, pos);
                        if (key == "name")
                            entry.name = val;
                        else if (key == "kind")
                            entry.kind = val;
                        else if (key == "detail")
                            entry.value = val;
                        else if (key == "scope")
                            parentScope = val;
                        else if (key == "scopeType")
                            scopeTypeRaw = val;
                        else if (key == "inferredType")
                            entry.type = val;
                        else if (key == "returnType" && entry.type.empty())
                            entry.type = val;
                        else if (key == "sourceFile")
                            entry.sourceFile = val;
                    }
                    else if (pos < objEnd && json[pos] == '[')
                    {
                        // Skip arrays (params, children, etc.)
                        int depth = 1;
                        pos++;
                        bool inString = false;
                        bool escaped = false;
                        while (pos < objEnd && depth > 0)
                        {
                            char ch = json[pos];
                            if (escaped)
                            {
                                escaped = false;
                            }
                            else if (ch == '\\')
                            {
                                escaped = true;
                            }
                            else if (ch == '"')
                            {
                                inString = !inString;
                            }
                            else if (!inString)
                            {
                                if (ch == '[')
                                    depth++;
                                else if (ch == ']')
                                    depth--;
                            }
                            pos++;
                        }
                    }
                    else if (pos < objEnd && json[pos] == '{')
                    {
                        // Skip nested object
                        int depth = 1;
                        pos++;
                        bool inString = false;
                        bool escaped = false;
                        while (pos < objEnd && depth > 0)
                        {
                            char ch = json[pos];
                            if (escaped)
                                escaped = false;
                            else if (ch == '\\' && inString)
                                escaped = true;
                            else if (ch == '"')
                                inString = !inString;
                            else if (!inString)
                            {
                                if (ch == '{')
                                    depth++;
                                else if (ch == '}')
                                    depth--;
                            }
                            pos++;
                        }
                    }
                    else if (pos < objEnd && json.compare(pos, 4, "null") == 0)
                    {
                        pos += 4;
                    }
                    else if (pos < objEnd && (json[pos] == 't' || json[pos] == 'f'))
                    {
                        // boolean
                        if (json.compare(pos, 4, "true") == 0)
                            pos += 4;
                        else if (json.compare(pos, 5, "false") == 0)
                            pos += 5;
                        else
                            pos++;
                    }
                    else if (pos < objEnd && (isdigit(static_cast<unsigned char>(json[pos])) || json[pos] == '-'))
                    {
                        // number — extract for line/lineEnd
                        size_t numStart = pos;
                        while (pos < objEnd && (isdigit(static_cast<unsigned char>(json[pos])) || json[pos] == '-' || json[pos] == '.'))
                            pos++;
                        std::string numStr = json.substr(numStart, pos - numStart);
                        if (key == "line")
                            entry.lines = numStr;
                        else if (key == "lineEnd")
                            lineEnd = numStr;
                    }
                    else if (pos < objEnd)
                    {
                        pos++;
                    }
                }
                pos = objEnd + 1; // skip full object

                // Build lines string "N" or "N-M"
                if (!lineEnd.empty() && lineEnd != entry.lines)
                    entry.lines = entry.lines + "-" + lineEnd;

                // Set type from kind if not inferred
                if (entry.type.empty())
                    entry.type = entry.kind;

                // Build display scope label from scopeType + parentScope
                if (!parentScope.empty())
                {
                    // Variable inside a named scope → label as fn:name or class:name
                    if (scopeTypeRaw == "function" || scopeTypeRaw == "scoped")
                        entry.scope = "fn:" + parentScope;
                    else if (scopeTypeRaw == "class")
                        entry.scope = "class:" + parentScope;
                    else if (scopeTypeRaw == "module")
                        entry.scope = "mod:" + parentScope;
                    else
                        entry.scope = parentScope;
                }
                else if (scopeTypeRaw == "for")
                    entry.scope = "for-loop";
                else if (scopeTypeRaw == "function")
                    entry.scope = "fn-def";
                else if (scopeTypeRaw == "class")
                    entry.scope = "class-def";
                else if (scopeTypeRaw == "module")
                    entry.scope = "module-def";
                else
                    entry.scope = "global";

                if (!entry.name.empty())
                    staticSymbols_.push_back(entry);
            }

            // If no runtime variables exist, show only actual variables from static symbols
            if (variables_.empty())
            {
                for (const auto &s : staticSymbols_)
                {
                    if (s.kind == "variable" || s.kind == "field")
                        variables_.push_back(s);
                }
            }
        }

        // Merge static info (type, scope, lines) into runtime variables
        void mergeStaticInfo()
        {
            if (staticSymbols_.empty())
                return;

            for (auto &v : variables_)
            {
                // Find best matching static symbol: prefer exact name match
                const VarEntry *best = nullptr;
                for (const auto &s : staticSymbols_)
                {
                    if (s.name == v.name)
                    {
                        best = &s;
                        break; // first match by name (order preserved from JSON)
                    }
                }
                if (best)
                {
                    if (v.type.empty() || v.type == "?")
                        v.type = best->type;
                    if (v.scope.empty())
                        v.scope = best->scope;
                    if (v.lines.empty())
                        v.lines = best->lines;
                    if (v.kind.empty())
                        v.kind = best->kind;
                }
                // Defaults
                if (v.scope.empty())
                    v.scope = "global";
                if (v.type.empty())
                    v.type = "?";
            }
        }

    private:
        const ThemeData &theme_;
        mutable REPLSession session_;
        std::string originFile_; // The file whose symbols are being displayed (for bidirectional nav)

        // JSON string parser helper
        static std::string parseJsonString(const std::string &json, size_t &pos)
        {
            if (pos >= json.size() || json[pos] != '"')
                return "";
            pos++; // skip opening quote
            std::string result;
            while (pos < json.size() && json[pos] != '"')
            {
                if (json[pos] == '\\' && pos + 1 < json.size())
                {
                    pos++;
                    switch (json[pos])
                    {
                    case '"':
                        result += '"';
                        break;
                    case '\\':
                        result += '\\';
                        break;
                    case 'n':
                        result += '\n';
                        break;
                    case 't':
                        result += '\t';
                        break;
                    default:
                        result += json[pos];
                        break;
                    }
                }
                else
                {
                    result += json[pos];
                }
                pos++;
            }
            if (pos < json.size())
                pos++; // skip closing quote
            return result;
        }

        static size_t findJsonObjectEnd(const std::string &json, size_t start)
        {
            if (start >= json.size() || json[start] != '{')
                return std::string::npos;

            int depth = 0;
            bool inString = false;
            bool escaped = false;

            for (size_t i = start; i < json.size(); i++)
            {
                char ch = json[i];
                if (escaped)
                {
                    escaped = false;
                    continue;
                }
                if (ch == '\\')
                {
                    escaped = true;
                    continue;
                }
                if (ch == '"')
                {
                    inString = !inString;
                    continue;
                }
                if (inString)
                    continue;

                if (ch == '{')
                    depth++;
                else if (ch == '}')
                {
                    depth--;
                    if (depth == 0)
                        return i;
                }
            }

            return std::string::npos;
        }

        mutable BottomTab activeTab_ = BottomTab::TERMINAL;

        // Multi-session terminal manager for the TERMINAL tab
        mutable TerminalManager termMgr_;
        mutable int hoverCol_ = -1;
        mutable int hoverRow_ = -1; // hover row relative to panel (0=tab bar, 1=header, 2+=content)
        mutable int tabBarScrollOffset_ = 0;

        // Terminal header action buttons (tab-bar local) & session tree sidebar state
        mutable PixelRect termActionNewRect_{};
        mutable PixelRect termActionSplitRect_{};
        mutable PixelRect termActionSplitHRect_{};
        mutable PixelRect termActionTrashRect_{};
        mutable int hoveredTermActionBtn_ = -1;

        mutable PixelRect lastTermBodyRect_{};
        mutable int lastTermCellW_ = 8;
        mutable int lastTermCellH_ = 16;
        mutable int customSidebarW_ = 164;
        mutable int lastTermSidebarW_ = 0;
        mutable std::vector<TermSidebarRow> lastTermSidebarRows_;
        mutable std::vector<PixelRect> termRowSplitRects_;
        mutable std::vector<PixelRect> termRowSplitHRects_;
        mutable std::vector<PixelRect> termRowTrashRects_;
        mutable int hoverTermRow_ = -1;
        mutable int hoverTermRowBtn_ = 0;

        TermSplitNode *draggingTermDivider_ = nullptr;
        bool draggingTermSidebarEdge_ = false;
        mutable int hoverTermResizeCursor_ = 0;

        int renamingTermSessionId_ = -1;
        int pendingTermClicks_ = 1;   // click count of the press being routed
        int lastTermRow_ = 0;         // last mouse cell over the terminal
        int lastTermCol_ = 0;
        bool termMouseDown_ = false;
        std::string termRenameText_;
        int termRenameCursor_ = 0;

        bool termDragActive_ = false;
        bool termDragStarted_ = false;
        int termDragSessionId_ = -1;
        int termDragStartX_ = 0;
        int termDragStartY_ = 0;
        int termSidebarDropRow_ = -1;
        int termDropTargetId_ = -1;
        TermDropZone termDropZone_ = TermDropZone::None;
        PixelRect termDropPreview_{};

        std::function<void(int, std::string)> onRequestConfirmKill_;

        mutable bool userKilledAllTerminals_ = false;

        TerminalView *activeTerm() const { return termMgr_.activeTerminal(); }

        void ensureTerminalStarted() const
        {
            if (userKilledAllTerminals_)
                return;
            if (termMgr_.sessionCount() == 0)
            {
                int rows = std::max(2, rect_.h - 1);
                int cols = std::max(4, rect_.w);
                termMgr_.ensureDefault(rows, cols, true);
            }
        }

        static void drawTerminalGlyph(UIRenderer &ui, PixelRect r, Color c)
        {
            ui.strokeRoundedRect(r, 2.5f, c, 1.2f);
            float cx = static_cast<float>(r.x + 4);
            float cy = static_cast<float>(r.y) + r.h * 0.5f;
            ui.drawLineThick(cx, cy - 2.2f, cx + 2.6f, cy, 1.3f, c);
            ui.drawLineThick(cx + 2.6f, cy, cx, cy + 2.2f, 1.3f, c);
            ui.drawLineThick(cx + 4.0f, cy + 2.2f, cx + 7.2f, cy + 2.2f, 1.3f, c);
        }

        static void drawPlusGlyph(UIRenderer &ui, PixelRect r, Color c)
        {
            float cx = static_cast<float>(r.x) + r.w * 0.5f;
            float cy = static_cast<float>(r.y) + r.h * 0.5f;
            float arm = std::min(r.w, r.h) * 0.38f;
            ui.drawLineThick(cx - arm, cy, cx + arm, cy, 1.5f, c);
            ui.drawLineThick(cx, cy - arm, cx, cy + arm, 1.5f, c);
        }

        static void drawSplitGlyph(UIRenderer &ui, PixelRect r, Color c)
        {
            ui.strokeRoundedRect(r, 2.5f, c, 1.2f);
            float mx = static_cast<float>(r.x) + r.w * 0.5f;
            ui.drawLineThick(mx, static_cast<float>(r.y + 1), mx, static_cast<float>(r.y + r.h - 1), 1.2f, c);
        }

        static void drawSplitHorizontalGlyph(UIRenderer &ui, PixelRect r, Color c)
        {
            ui.strokeRoundedRect(r, 2.5f, c, 1.2f);
            float my = static_cast<float>(r.y) + r.h * 0.5f;
            ui.drawLineThick(static_cast<float>(r.x + 1), my, static_cast<float>(r.x + r.w - 1), my, 1.2f, c);
        }

        static void drawTrashGlyph(UIRenderer &ui, PixelRect r, Color c)
        {
            float cx = static_cast<float>(r.x) + r.w * 0.5f;
            float top = static_cast<float>(r.y + 1);
            float bot = static_cast<float>(r.y + r.h - 1);
            float hw = std::max(3.5f, r.w * 0.36f);
            // Lid + handle
            ui.drawLineThick(cx - hw - 0.8f, top + 2.2f, cx + hw + 0.8f, top + 2.2f, 1.3f, c);
            ui.drawLineThick(cx - 1.8f, top + 0.4f, cx + 1.8f, top + 0.4f, 1.3f, c);
            // Bin walls + bottom
            float bx0 = cx - hw + 1.0f;
            float bx1 = cx + hw - 1.0f;
            float bTop = top + 2.5f;
            ui.drawLineThick(bx0, bTop, bx0 + 0.8f, bot, 1.2f, c);
            ui.drawLineThick(bx1, bTop, bx1 - 0.8f, bot, 1.2f, c);
            ui.drawLineThick(bx0 + 0.8f, bot, bx1 - 0.8f, bot, 1.2f, c);
            // Inner vertical bars
            ui.drawLineThick(cx - 1.6f, bTop + 1.8f, cx - 1.4f, bot - 1.8f, 1.1f, c);
            ui.drawLineThick(cx + 1.6f, bTop + 1.8f, cx + 1.4f, bot - 1.8f, 1.1f, c);
        }

        // REPL terminal state
        mutable std::deque<REPLLine> outputLog_;
        mutable std::string inputLine_;
        mutable int inputCursor_ = 0;
        mutable int scrollOffset_ = 0;
        static constexpr int MAX_OUTPUT_LINES = 5000;

        // File output state
        mutable std::vector<REPLLine> fileOutputLog_;
        mutable int fileScrollOffset_ = 0;
        mutable int maxOutputLineWidth_ = 0;     // tracks widest line for h-scrollbar
        mutable int horizontalScrollOffset_ = 0; // shared horizontal scroll for non-terminal tabs

        // Variable inspector
        std::function<void(int)> onJumpToLine_;
        std::function<void(const std::string &, int)> onOpenFileAtLine_;
        std::function<std::vector<std::string>(const std::string &)> lifecycleProvider_;
        mutable std::vector<VarEntry> variables_;
        mutable std::vector<VarEntry> staticSymbols_; // from --check-symbols (edit-time)
        mutable int varScrollOffset_ = 0;
        mutable int objScrollOffset_ = 0;

        // Lifecycle tab state
        mutable std::string lifecycleVarName_;             // currently inspected variable
        mutable std::vector<std::string> lifecycleEvents_; // cached lifecycle events
        mutable int lifecycleScrollOffset_ = 0;

        // Timeline tab state (debug events from IPC)
        mutable std::vector<std::string> timelineEvents_; // JSON event strings
        mutable int timelineScrollOffset_ = 0;

        // Call stack tab state
        mutable std::vector<std::string> callstackFrames_; // "funcName:lineNo" entries
        mutable int callstackScrollOffset_ = 0;
        mutable int callstackSelectedFrame_ = 0;

        // Async execution state
        mutable std::thread execThread_;
        mutable std::mutex execMutex_;
        mutable std::mutex outputMutex_; // protects fileOutputLog_ during streaming
        mutable std::atomic<bool> isExecuting_{false};
        mutable std::atomic<int> lastExitCode_{0};
        mutable std::atomic<bool> resultReady_{false};
        mutable REPLSession::ExecResult pendingResult_;

        // Interactive stdin input buffer (for ask()/input() in OUTPUT tab)
        mutable std::string stdinInputBuffer_;
        mutable int stdinCursor_ = 0;

        // Diagnostics
        mutable std::vector<std::string> diagnosticLines_;
        mutable int diagScrollOffset_ = 0;

        // Help tab scroll
        mutable int helpScrollOffset_ = 0;

        // Smooth vertical scroll state (non-terminal tabs)
        mutable float smoothScrollPos_ = 0.0f;
        mutable float smoothScrollTarget_ = 0.0f;
        mutable BottomTab smoothScrollTab_ = BottomTab::TERMINAL;

        // Ghost text
        mutable GhostText ghostText_;

        // Theme colors
        Color tabBarBg_ = {30, 30, 30};
        Color tabActiveFg_ = {255, 255, 255};
        Color tabInactiveFg_ = {128, 128, 128};
        Color contentBg_ = {24, 24, 24};
        Color contentFg_ = {204, 204, 204};
        Color inputBg_ = {30, 30, 30};
        Color promptColor_ = {86, 156, 214};    // blue
        Color outputColor_ = {204, 204, 204};   // gray
        Color errorColor_ = {244, 71, 71};      // red
        Color infoColor_ = {78, 201, 176};      // teal
        Color inputColor_ = {206, 145, 120};    // orange
        Color varNameColor_ = {156, 220, 254};  // light blue
        Color varTypeColor_ = {78, 201, 176};   // teal
        Color varValueColor_ = {206, 145, 120}; // orange
        Color varScopeColor_ = {181, 137, 214}; // purple
        Color varLinesColor_ = {128, 128, 128}; // dim gray
        Color dimColor_ = {100, 100, 100};      // dim for expand arrows
        Color borderColor_ = {51, 51, 51};
        bool pixelTabBar_ = true;
        mutable std::vector<PixelRect> bottomTabRects_;
        mutable int hoveredBottomTab_ = -1;
        mutable int pixelTabScrollX_ = 0;
        mutable int totalPixelTabsW_ = 0;
        mutable int lastPixelTabBarW_ = 400;
        mutable PixelRect tabScrollLeftRect_{};
        mutable PixelRect tabScrollRightRect_{};
        mutable PixelRect lastPixelContentRect_{};
        mutable int lastPixelTotalLines_ = 0;
        mutable int lastPixelVisCap_ = 1;
        mutable int pixelContentHoverRow_ = -1;
        mutable bool hoveringPixelScrollbar_ = false;
        bool draggingPixelScrollbar_ = false;
        mutable PixelRect termScrollRect_{};
        mutable bool termScrollHovered_ = false;
        bool draggingTermScrollbar_ = false;

        int tabBarTotalWidth() const
        {
            const std::vector<std::string> labels = {
                " TERMINAL ", " OUTPUT ", " DIAGNOSTICS ", " VARIABLES ", " OBJECTS ",
                " LIFECYCLE ", " TIMELINE ", " CALLSTACK ", " HELP "};
            int total = 0;
            for (auto &t : labels)
                total += utf8Len(t) + 1; // text + separator
            return std::max(0, total);
        }

        // Color by type — returns a specific color for each inferred type
        Color colorForType(const std::string &type) const
        {
            if (type == "int" || type == "float" || type == "complex")
                return {181, 206, 168}; // light green (numeric)
            if (type == "str")
                return {206, 145, 120}; // orange (string)
            if (type == "bool")
                return {86, 156, 214}; // blue
            if (type == "list" || type == "tuple" || type == "set")
                return {220, 220, 170}; // yellow (collections)
            if (type == "map")
                return {220, 220, 170}; // yellow
            if (type == "fn" || type == "function" || type == "method")
                return {220, 220, 170}; // yellow (functions)
            if (type == "class")
                return {78, 201, 176}; // teal (classes)
            if (type == "module")
                return {156, 220, 254}; // light blue (modules)
            if (type == "none")
                return {128, 128, 128}; // gray
            return varTypeColor_;
        }

        void loadColors()
        {
            tabBarBg_ = getUIColor(theme_, "tab_bar_bg", tabBarBg_);
            contentBg_ = getUIColor(theme_, "terminal_bg", contentBg_);
            contentFg_ = getUIColor(theme_, "terminal_fg", contentFg_);
            borderColor_ = getUIColor(theme_, "panel_border", borderColor_);
        }

        int contentHeight() const { return std::max(1, rect_.h - 1); } // -1 for tab bar

        // Get the current scroll offset and max scroll for the active tab
        int &activeScrollOffset() const
        {
            switch (activeTab_)
            {
            case BottomTab::TERMINAL:
                return scrollOffset_;
            case BottomTab::OUTPUT:
                return fileScrollOffset_;
            case BottomTab::DIAGNOSTICS:
                return diagScrollOffset_;
            case BottomTab::VARIABLES:
                return varScrollOffset_;
            case BottomTab::OBJECTS:
                return objScrollOffset_;
            case BottomTab::LIFECYCLE:
                return lifecycleScrollOffset_;
            case BottomTab::TIMELINE:
                return timelineScrollOffset_;
            case BottomTab::CALLSTACK:
                return callstackScrollOffset_;
            case BottomTab::HELP:
                return helpScrollOffset_;
            default:
                return scrollOffset_;
            }
        }

        int activeContentLines() const
        {
            switch (activeTab_)
            {
            case BottomTab::OUTPUT:
            {
                std::lock_guard<std::mutex> lock(outputMutex_);
                return (int)fileOutputLog_.size();
            }
            case BottomTab::DIAGNOSTICS:
                return (int)diagnosticLines_.size();
            case BottomTab::VARIABLES:
                return variables_.empty() ? 2 : (int)buildVarDisplayRows().size() + 1; // +1 for header
            case BottomTab::OBJECTS:
                return staticSymbols_.empty() ? 2 : (int)staticSymbols_.size() + 1;
            case BottomTab::LIFECYCLE:
                return lifecycleEvents_.empty() ? 3 : (int)lifecycleEvents_.size() + 4; // header + separator + data
            case BottomTab::TIMELINE:
                return timelineEvents_.empty() ? 2 : (int)timelineEvents_.size() + 1;
            case BottomTab::CALLSTACK:
                return callstackFrames_.empty() ? 2 : (int)callstackFrames_.size() + 1;
            case BottomTab::HELP:
                return (int)helpEntries().size() + 2;
            default:
                return 0; // TERMINAL uses embedded terminal scrollback
            }
        }

        int &activeHorizontalScrollOffset() const
        {
            return horizontalScrollOffset_;
        }

        void syncSmoothScrollToTab() const
        {
            int cur = 0;
            if (activeTab_ == BottomTab::OUTPUT)
            {
                std::lock_guard<std::mutex> lock(outputMutex_);
                cur = fileScrollOffset_;
            }
            else
            {
                cur = activeScrollOffset();
            }
            smoothScrollPos_ = smoothScrollTarget_ = (float)cur;
            smoothScrollTab_ = activeTab_;
        }

        void scrollUp()
        {
            if (activeTab_ == BottomTab::OUTPUT)
            {
                std::lock_guard<std::mutex> lock(outputMutex_);
                if (fileScrollOffset_ > 0)
                    fileScrollOffset_--;
                if (smoothScrollTab_ == BottomTab::OUTPUT)
                    smoothScrollPos_ = smoothScrollTarget_ = (float)fileScrollOffset_;
                return;
            }
            int &offset = activeScrollOffset();
            if (offset > 0)
                offset--;
            if (smoothScrollTab_ == activeTab_)
                smoothScrollPos_ = smoothScrollTarget_ = (float)offset;
        }

        void scrollDown()
        {
            int maxScroll = std::max(0, activeContentLines() - contentHeight());
            if (activeTab_ == BottomTab::OUTPUT)
            {
                std::lock_guard<std::mutex> lock(outputMutex_);
                if (fileScrollOffset_ < maxScroll)
                    fileScrollOffset_++;
                if (smoothScrollTab_ == BottomTab::OUTPUT)
                    smoothScrollPos_ = smoothScrollTarget_ = (float)fileScrollOffset_;
                return;
            }
            int &offset = activeScrollOffset();
            if (offset < maxScroll)
                offset++;
            if (smoothScrollTab_ == activeTab_)
                smoothScrollPos_ = smoothScrollTarget_ = (float)offset;
        }

        void scrollToBottom()
        {
            scrollOffset_ = std::max(0, (int)outputLog_.size() - contentHeight());
            // Trim if too long
            while ((int)outputLog_.size() > MAX_OUTPUT_LINES)
                outputLog_.pop_front();
        }

        // ── Tab bar ──────────────────────────────────────────────────

        void renderTabBar(std::vector<Cell> &row, int w) const
        {
            for (int c = 0; c < w; c++)
            {
                row[c].ch = U' ';
                row[c].bg = tabBarBg_;
                row[c].fg = tabInactiveFg_;
                row[c].dirty = true;
            }

            std::vector<std::pair<std::string, BottomTab>> tabs = {
                {"TERMINAL", BottomTab::TERMINAL},
                {"OUTPUT", BottomTab::OUTPUT},
                {"DIAGNOSTICS", BottomTab::DIAGNOSTICS},
                {"VARIABLES", BottomTab::VARIABLES},
                {"OBJECTS", BottomTab::OBJECTS},
                {"LIFECYCLE", BottomTab::LIFECYCLE},
                {"TIMELINE", BottomTab::TIMELINE},
                {"CALLSTACK", BottomTab::CALLSTACK},
                {"HELP", BottomTab::HELP},
            };

            int totalW = tabBarTotalWidth();
            int maxScroll = std::max(0, totalW - w);
            int scroll = std::clamp(tabBarScrollOffset_, 0, maxScroll);

            int col = 0; // virtual col
            for (auto &[label, tab] : tabs)
            {
                bool active = (tab == activeTab_);
                Color fg = active ? tabActiveFg_ : tabInactiveFg_;
                Color bg = active ? contentBg_ : tabBarBg_;

                std::string text = " " + label + " ";
                int textLen = utf8Len(text);
                int tabScreenStart = col - scroll;

                // Hover effect: highlight tab background if mouse is over it
                int hoverVirtualCol = hoverCol_ + scroll;
                if (!active && hoverRow_ == 0 && hoverVirtualCol >= col && hoverVirtualCol < col + textLen)
                    bg = {40, 40, 40}; // hover bg

                // UTF-8 aware writing with clipping
                size_t si = 0;
                int vi = 0;
                while (si < text.size())
                {
                    char32_t cp = utf8Decode(text, si);
                    int sc = tabScreenStart + vi;
                    if (sc >= 0 && sc < w)
                    {
                        row[sc].ch = cp;
                        row[sc].fg = fg;
                        row[sc].bg = bg;
                        row[sc].bold = active;
                        row[sc].dirty = true;
                    }
                    vi++;
                }

                col += textLen;

                int sepScreenCol = col - scroll;
                if (sepScreenCol >= 0 && sepScreenCol < w)
                {
                    row[sepScreenCol].ch = U'│';
                    row[sepScreenCol].fg = borderColor_;
                    row[sepScreenCol].bg = tabBarBg_;
                    row[sepScreenCol].dirty = true;
                }
                col += 1; // separator
            }

            // Overflow hints
            if (scroll > 0 && w > 0)
            {
                row[0].ch = U'◀';
                row[0].fg = tabInactiveFg_;
                row[0].bg = tabBarBg_;
                row[0].dirty = true;
            }
            if (scroll < maxScroll && w > 0)
            {
                row[w - 1].ch = U'▶';
                row[w - 1].fg = tabInactiveFg_;
                row[w - 1].bg = tabBarBg_;
                row[w - 1].dirty = true;
            }
        }

        // ── REPL content ─────────────────────────────────────────────

        void renderREPL(std::vector<std::vector<Cell>> &cells, int w, int h) const
        {
            if (h < 2 || w <= 0)
                return;
            ensureTerminalStarted();
            if (termMgr_.sessionCount() > 0)
            {
                int termH = std::max(2, h - 1);
                int sbCols = (termMgr_.sessionCount() >= 2)
                                 ? std::min(w / 3, (lastTermSidebarW_ > 0 ? (lastTermSidebarW_ + lastTermCellW_ - 1) / lastTermCellW_ : 20))
                                 : 0;
                int termCols = std::max(4, w - sbCols);
                int pxW = lastTermBodyRect_.w > 0 ? lastTermBodyRect_.w : (w * lastTermCellW_);
                int pxH = lastTermBodyRect_.h > 0 ? lastTermBodyRect_.h : (termH * lastTermCellH_);
                int pxSbW = (termMgr_.sessionCount() >= 2) ? lastTermSidebarW_ : 0;

                termMgr_.layout({sbCols, 1, termCols, termH},
                                {pxSbW, 0, std::max(20, pxW - pxSbW), pxH},
                                lastTermCellW_, lastTermCellH_);
                termMgr_.renderCells(cells, contentBg_);
                return;
            }

            // Fallback: show a message
            std::string msg = "Terminal not available. Press any key to start.";
            {
                size_t si = 0;
                int c = 0;
                while (si < msg.size() && c < w)
                {
                    cells[1][c].ch = utf8Decode(msg, si);
                    cells[1][c].fg = infoColor_;
                    cells[1][c].dirty = true;
                    c++;
                }
            }
        }

        // ── Output content ───────────────────────────────────────────

        void renderOutput(std::vector<std::vector<Cell>> &cells, int w, int h) const
        {
            if (h < 2 || w <= 0)
                return;
            int contentH = h - 1; // row 0 = tabs
            bool showInputBar = isExecuting_.load() && childStdinFd_.load() >= 0;
            int outputH = showInputBar ? contentH - 1 : contentH; // reserve last row for input

            // Take a snapshot under lock to avoid races with streaming thread
            std::vector<REPLLine> snapshot;
            int scrollOff;
            {
                std::lock_guard<std::mutex> lock(outputMutex_);
                snapshot = fileOutputLog_;
                scrollOff = fileScrollOffset_;
            }
            int startLine = scrollOff;
            int hOff = std::max(0, activeHorizontalScrollOffset());

            for (int r = 0; r < outputH && startLine + r < (int)snapshot.size(); r++)
            {
                const auto &line = snapshot[startLine + r];
                Color fg = outputColor_;
                if (line.kind == REPLLine::ERROR)
                    fg = errorColor_;
                else if (line.kind == REPLLine::INFO)
                    fg = infoColor_;

                // UTF-8 aware rendering with horizontal offset
                {
                    size_t si = 0;
                    int logicalCol = 0;
                    int c = 0;
                    while (si < line.text.size() && c < w)
                    {
                        char32_t cp = utf8Decode(line.text, si);
                        if (logicalCol++ < hOff)
                            continue;
                        cells[r + 1][c].ch = cp;
                        cells[r + 1][c].fg = fg;
                        cells[r + 1][c].dirty = true;
                        c++;
                    }
                }
            }

            // Render input bar at bottom when process is waiting for stdin
            if (showInputBar && contentH > 0)
            {
                int inputRow = h - 1; // last row
                Color barBg = {45, 45, 50};
                Color promptFg = {86, 156, 214}; // blue
                Color inputFg = {220, 220, 220};
                Color cursorBg = {200, 200, 200};

                // Fill bar background
                for (int c = 0; c < w; c++)
                {
                    cells[inputRow][c].bg = barBg;
                    cells[inputRow][c].ch = U' ';
                    cells[inputRow][c].dirty = true;
                }

                // Prompt: "input> "
                std::string prompt = "input> ";
                int col = 0;
                for (size_t i = 0; i < prompt.size() && col < w; i++, col++)
                {
                    cells[inputRow][col].ch = prompt[i];
                    cells[inputRow][col].fg = promptFg;
                    cells[inputRow][col].bg = barBg;
                    cells[inputRow][col].bold = true;
                    cells[inputRow][col].dirty = true;
                }

                // Input text
                int promptLen = col;
                for (size_t i = 0; i < stdinInputBuffer_.size() && col < w; i++, col++)
                {
                    cells[inputRow][col].ch = stdinInputBuffer_[i];
                    cells[inputRow][col].fg = inputFg;
                    cells[inputRow][col].bg = barBg;
                    cells[inputRow][col].dirty = true;
                }

                // Cursor
                int cursorCol = promptLen + stdinCursor_;
                if (cursorCol < w)
                {
                    cells[inputRow][cursorCol].bg = cursorBg;
                    cells[inputRow][cursorCol].fg = {30, 30, 30};
                    cells[inputRow][cursorCol].dirty = true;
                }
            }
        }

        // ── Diagnostics content ──────────────────────────────────────

        void renderDiagnostics(std::vector<std::vector<Cell>> &cells, int w, int h) const
        {
            if (h < 2 || w <= 0)
                return;
            int contentH = h - 1;

            if (diagnosticLines_.empty())
            {
                std::string msg = "No diagnostics.";
                {
                    size_t si = 0;
                    int c = 0;
                    while (si < msg.size() && c < w)
                    {
                        cells[1][c].ch = utf8Decode(msg, si);
                        cells[1][c].fg = infoColor_;
                        cells[1][c].dirty = true;
                        c++;
                    }
                }
                return;
            }

            int hOff = std::max(0, activeHorizontalScrollOffset());

            for (int r = 0; r < contentH && diagScrollOffset_ + r < (int)diagnosticLines_.size(); r++)
            {
                const auto &line = diagnosticLines_[diagScrollOffset_ + r];
                Color fg = contentFg_;
                // Color success green, errors red, warnings yellow
                if (line.find("No errors found") != std::string::npos || line.find("\xE2\x9C\x93") != std::string::npos)
                    fg = {80, 200, 120}; // green
                else if (line.find("error") != std::string::npos || line.find("Error") != std::string::npos)
                    fg = errorColor_;
                else if (line.find("warning") != std::string::npos)
                    fg = {229, 192, 123}; // yellow

                {
                    size_t si = 0;
                    int logicalCol = 0;
                    int c = 0;
                    while (si < line.size() && c < w)
                    {
                        char32_t cp = utf8Decode(line, si);
                        if (logicalCol++ < hOff)
                            continue;
                        cells[r + 1][c].ch = cp;
                        cells[r + 1][c].fg = fg;
                        cells[r + 1][c].dirty = true;
                        c++;
                    }
                }
            }
        }

        // ── Variables content ────────────────────────────────────────

        struct VarDisplayRow
        {
            const VarEntry *var;
            int lifecycleIdx; // -1 = variable row, >=0 = lifecycle event index
        };

        std::vector<VarDisplayRow> buildVarDisplayRows() const
        {
            std::vector<VarDisplayRow> rows;
            for (const auto &v : variables_)
            {
                rows.push_back({&v, -1});
                if (v.expanded && !v.lifecycleCache.empty())
                {
                    for (int li = 0; li < (int)v.lifecycleCache.size(); li++)
                        rows.push_back({&v, li});
                }
            }
            return rows;
        }

        void renderVariables(std::vector<std::vector<Cell>> &cells, int w, int h) const
        {
            if (h < 2 || w <= 0)
                return;
            int contentH = h - 1;

            if (variables_.empty())
            {
                std::string msg1 = "No variables in scope.";
                std::string msg2 = "Use Ctrl+R to run a file and inspect variables.";
                {
                    size_t si = 0;
                    int c = 0;
                    while (si < msg1.size() && c < w)
                    {
                        cells[1][c].ch = utf8Decode(msg1, si);
                        cells[1][c].fg = infoColor_;
                        cells[1][c].dirty = true;
                        c++;
                    }
                }
                if (contentH > 1)
                {
                    size_t si = 0;
                    int c = 0;
                    while (si < msg2.size() && c < w)
                    {
                        cells[2][c].ch = utf8Decode(msg2, si);
                        cells[2][c].fg = tabInactiveFg_;
                        cells[2][c].dirty = true;
                        c++;
                    }
                }
                return;
            }

            // Proportional column widths: Name(20%), Type(12%), Value(38%), Scope(18%), Lines(12%)
            int colName = 1;
            int nameW = std::max(6, w * 20 / 100);
            int colType = colName + nameW;
            int typeW = std::max(5, w * 12 / 100);
            int colValue = colType + typeW;
            int valueW = std::max(8, w * 38 / 100);
            int colScope = colValue + valueW;
            int scopeW = std::max(6, w * 18 / 100);
            int colLines = colScope + scopeW;
            int linesW = std::max(5, w - colLines);

            // Header row
            auto writeHdr = [&](int startCol, int maxW, const std::string &text)
            {
                size_t si = 0;
                int c = startCol;
                int count = 0;
                while (si < text.size() && c < w && count < maxW)
                {
                    cells[1][c].ch = utf8Decode(text, si);
                    cells[1][c].fg = tabInactiveFg_;
                    cells[1][c].bold = true;
                    cells[1][c].dirty = true;
                    c++;
                    count++;
                }
            };
            writeHdr(colName, nameW, "NAME");
            writeHdr(colType, typeW, "TYPE");
            writeHdr(colValue, valueW, "VALUE");
            writeHdr(colScope, scopeW, "SCOPE");
            writeHdr(colLines, linesW, "LINES");

            // Build flat display rows: variable rows + lifecycle sub-rows when expanded
            auto displayRows = buildVarDisplayRows();

            // Data rows
            int varStart = varScrollOffset_;
            Color lifecycleBg = {30, 30, 30};
            Color lifecycleFg = {160, 160, 160};
            Color lifecycleIcon = {86, 156, 214}; // blue

            for (int r = 0; r < (int)displayRows.size() - varStart && r + 2 < contentH; r++)
            {
                const auto &dr = displayRows[varStart + r];
                int row = r + 2;

                if (dr.lifecycleIdx >= 0)
                {
                    // Lifecycle sub-row: indented event description
                    for (int c = 0; c < w; c++)
                    {
                        cells[row][c].bg = lifecycleBg;
                        cells[row][c].dirty = true;
                    }
                    // Arrow icon + event text
                    int col = colName + 2;
                    std::string arrow = "\xE2\x94\x94\xE2\x94\x80 "; // └─
                    col = utf8Write(cells[row], col, arrow, lifecycleIcon, lifecycleBg, false);
                    std::string evtText = dr.var->lifecycleCache[dr.lifecycleIdx];
                    size_t si = 0;
                    int c = col, count = 0;
                    while (si < evtText.size() && c < w - 1 && count < w - col - 2)
                    {
                        cells[row][c].ch = utf8Decode(evtText, si);
                        cells[row][c].fg = lifecycleFg;
                        cells[row][c].bg = lifecycleBg;
                        cells[row][c].dirty = true;
                        c++;
                        count++;
                    }
                    continue;
                }

                const auto &v = *dr.var;
                Color typeColor = colorForType(v.type);

                // Hover detection for clickable columns (name / scope)
                bool hoverOnName = (hoverRow_ == row &&
                                    hoverCol_ >= colName && hoverCol_ < colName + nameW);
                bool hoverOnScope = (hoverRow_ == row &&
                                     hoverCol_ >= colScope && hoverCol_ < colScope + scopeW);
                Color hoverBg = {50, 50, 60}; // subtle highlight for clickable hover

                // Expand indicator for variables with lifecycle
                std::string expandIcon = v.expanded ? "\xE2\x96\xBC " : "\xE2\x96\xB6 "; // ▼ or ▶
                bool showExpand = !v.lifecycleCache.empty() || lifecycleProvider_;

                // Name column (with expand indicator) — clickable
                {
                    size_t si = 0;
                    int c = colName, count = 0;
                    Color nameBg = hoverOnName ? hoverBg : contentBg_;
                    if (showExpand)
                    {
                        c = utf8Write(cells[row], c, expandIcon, dimColor_, nameBg, false);
                        count += 2;
                    }
                    while (si < v.name.size() && c < w && count < nameW - 1)
                    {
                        cells[row][c].ch = utf8Decode(v.name, si);
                        cells[row][c].fg = varNameColor_;
                        cells[row][c].bg = nameBg;
                        cells[row][c].underline = hoverOnName;
                        cells[row][c].dirty = true;
                        c++;
                        count++;
                    }
                    // Fill rest of name column with hover bg
                    if (hoverOnName)
                        for (; c < colName + nameW && c < w; c++)
                        {
                            cells[row][c].bg = nameBg;
                            cells[row][c].dirty = true;
                        }
                }

                // Type column (color by type)
                {
                    size_t si = 0;
                    int c = colType, count = 0;
                    while (si < v.type.size() && c < w && count < typeW - 1)
                    {
                        cells[row][c].ch = utf8Decode(v.type, si);
                        cells[row][c].fg = typeColor;
                        cells[row][c].dirty = true;
                        c++;
                        count++;
                    }
                }

                // Value column
                {
                    size_t si = 0;
                    int c = colValue, count = 0;
                    while (si < v.value.size() && c < w && count < valueW - 1)
                    {
                        cells[row][c].ch = utf8Decode(v.value, si);
                        cells[row][c].fg = varValueColor_;
                        cells[row][c].dirty = true;
                        c++;
                        count++;
                    }
                }

                // Scope column — clickable
                {
                    size_t si = 0;
                    int c = colScope, count = 0;
                    Color scopeBg = hoverOnScope ? hoverBg : contentBg_;
                    while (si < v.scope.size() && c < w && count < scopeW - 1)
                    {
                        cells[row][c].ch = utf8Decode(v.scope, si);
                        cells[row][c].fg = varScopeColor_;
                        cells[row][c].bg = scopeBg;
                        cells[row][c].underline = hoverOnScope;
                        cells[row][c].dirty = true;
                        c++;
                        count++;
                    }
                    // Fill rest of scope column with hover bg
                    if (hoverOnScope)
                        for (; c < colScope + scopeW && c < w; c++)
                        {
                            cells[row][c].bg = scopeBg;
                            cells[row][c].dirty = true;
                        }
                }

                // Lines column
                {
                    size_t si = 0;
                    int c = colLines, count = 0;
                    while (si < v.lines.size() && c < w && count < linesW - 1)
                    {
                        cells[row][c].ch = utf8Decode(v.lines, si);
                        cells[row][c].fg = varLinesColor_;
                        cells[row][c].dirty = true;
                        c++;
                        count++;
                    }
                }
            }
        }

        // ── Objects content (all static symbols) ─────────────────────

        void renderObjects(std::vector<std::vector<Cell>> &cells, int w, int h) const
        {
            if (h < 2 || w <= 0)
                return;
            int contentH = h - 1;

            if (staticSymbols_.empty())
            {
                std::string msg1 = "No symbols detected.";
                std::string msg2 = "Open a .xel file to see code symbols.";
                {
                    size_t si = 0;
                    int c = 0;
                    while (si < msg1.size() && c < w)
                    {
                        cells[1][c].ch = utf8Decode(msg1, si);
                        cells[1][c].fg = infoColor_;
                        cells[1][c].dirty = true;
                        c++;
                    }
                }
                if (contentH > 1)
                {
                    size_t si = 0;
                    int c = 0;
                    while (si < msg2.size() && c < w)
                    {
                        cells[2][c].ch = utf8Decode(msg2, si);
                        cells[2][c].fg = tabInactiveFg_;
                        cells[2][c].dirty = true;
                        c++;
                    }
                }
                return;
            }

            // Column layout: Icon+Name(30%), Kind(12%), Type(14%), Scope(22%), Lines(12%), Detail(rest)
            int colIcon = 1;
            int iconNameW = std::max(8, w * 30 / 100);
            int colKind = colIcon + iconNameW;
            int kindW = std::max(6, w * 12 / 100);
            int colType = colKind + kindW;
            int typeW = std::max(5, w * 14 / 100);
            int colScope = colType + typeW;
            int scopeW = std::max(6, w * 22 / 100);
            int colLines = colScope + scopeW;
            int linesW = std::max(5, w - colLines);

            // Header row
            auto writeHdr = [&](int startCol, int maxW, const std::string &text)
            {
                size_t si = 0;
                int c = startCol;
                int count = 0;
                while (si < text.size() && c < w && count < maxW)
                {
                    cells[1][c].ch = utf8Decode(text, si);
                    cells[1][c].fg = tabInactiveFg_;
                    cells[1][c].bold = true;
                    cells[1][c].dirty = true;
                    c++;
                    count++;
                }
            };
            writeHdr(colIcon, iconNameW, "NAME");
            writeHdr(colKind, kindW, "KIND");
            writeHdr(colType, typeW, "TYPE");
            writeHdr(colScope, scopeW, "SCOPE");
            writeHdr(colLines, linesW, "LINES");

            // Icon for kind
            auto iconForKind = [](const std::string &kind) -> std::string
            {
                if (kind == "function" || kind == "method")
                    return "\xC6\x92 "; // ƒ
                if (kind == "class")
                    return "\xE2\x97\x86 "; // ◆
                if (kind == "module")
                    return "\xE2\x97\x87 "; // ◇
                if (kind == "struct")
                    return "\xE2\x97\x8A "; // ◊
                if (kind == "import")
                    return "\xE2\x86\x90 "; // ←
                if (kind == "parameter")
                    return "\xCE\xB1 "; // α
                return "\xE2\x80\xA2 "; // •
            };

            auto colorForKind = [&](const std::string &kind) -> Color
            {
                if (kind == "function" || kind == "method")
                    return {220, 220, 170}; // yellow
                if (kind == "class")
                    return {78, 201, 176}; // teal
                if (kind == "module")
                    return {156, 220, 254}; // light blue
                if (kind == "struct")
                    return {206, 145, 120}; // orange
                if (kind == "import")
                    return {197, 134, 192}; // purple
                if (kind == "parameter")
                    return {128, 128, 128}; // gray
                return {181, 206, 168};     // green (variable)
            };

            // Data rows
            int objStart = objScrollOffset_;
            Color hoverBg = {50, 50, 60}; // subtle highlight for clickable hover
            for (int r = 0; r < (int)staticSymbols_.size() - objStart && r + 2 < contentH; r++)
            {
                const auto &s = staticSymbols_[objStart + r];
                int row = r + 2;

                // Hover detection for clickable columns (name / scope)
                bool hoverOnName = (hoverRow_ == row &&
                                    hoverCol_ >= colIcon && hoverCol_ < colIcon + iconNameW);
                bool hoverOnScope = (hoverRow_ == row &&
                                     hoverCol_ >= colScope && hoverCol_ < colScope + scopeW);

                // Icon + Name column — clickable
                {
                    std::string icon = iconForKind(s.kind);
                    Color iconC = colorForKind(s.kind);
                    Color nameBg = hoverOnName ? hoverBg : contentBg_;
                    int c = colIcon;
                    c = utf8Write(cells[row], c, icon, iconC, nameBg, false);
                    size_t si = 0;
                    int count = c - colIcon;
                    while (si < s.name.size() && c < w && count < iconNameW - 1)
                    {
                        cells[row][c].ch = utf8Decode(s.name, si);
                        cells[row][c].fg = varNameColor_;
                        cells[row][c].bg = nameBg;
                        cells[row][c].underline = hoverOnName;
                        cells[row][c].dirty = true;
                        c++;
                        count++;
                    }
                    if (hoverOnName)
                        for (; c < colIcon + iconNameW && c < w; c++)
                        {
                            cells[row][c].bg = nameBg;
                            cells[row][c].dirty = true;
                        }
                }

                // Kind column
                {
                    size_t si = 0;
                    int c = colKind, count = 0;
                    while (si < s.kind.size() && c < w && count < kindW - 1)
                    {
                        cells[row][c].ch = utf8Decode(s.kind, si);
                        cells[row][c].fg = colorForKind(s.kind);
                        cells[row][c].dirty = true;
                        c++;
                        count++;
                    }
                }

                // Type column
                {
                    size_t si = 0;
                    int c = colType, count = 0;
                    while (si < s.type.size() && c < w && count < typeW - 1)
                    {
                        cells[row][c].ch = utf8Decode(s.type, si);
                        cells[row][c].fg = colorForType(s.type);
                        cells[row][c].dirty = true;
                        c++;
                        count++;
                    }
                }

                // Scope column — clickable
                {
                    size_t si = 0;
                    int c = colScope, count = 0;
                    Color scopeBg = hoverOnScope ? hoverBg : contentBg_;
                    while (si < s.scope.size() && c < w && count < scopeW - 1)
                    {
                        cells[row][c].ch = utf8Decode(s.scope, si);
                        cells[row][c].fg = varScopeColor_;
                        cells[row][c].bg = scopeBg;
                        cells[row][c].underline = hoverOnScope;
                        cells[row][c].dirty = true;
                        c++;
                        count++;
                    }
                    if (hoverOnScope)
                        for (; c < colScope + scopeW && c < w; c++)
                        {
                            cells[row][c].bg = scopeBg;
                            cells[row][c].dirty = true;
                        }
                }

                // Lines column
                {
                    size_t si = 0;
                    int c = colLines, count = 0;
                    while (si < s.lines.size() && c < w && count < linesW - 1)
                    {
                        cells[row][c].ch = utf8Decode(s.lines, si);
                        cells[row][c].fg = varLinesColor_;
                        cells[row][c].dirty = true;
                        c++;
                        count++;
                    }
                }
            }
        }

        // ── Lifecycle content ────────────────────────────────────────

        void renderLifecycle(std::vector<std::vector<Cell>> &cells, int w, int h) const
        {
            if (h < 2 || w <= 0)
                return;
            int contentH = h - 1;
            int hOff = std::max(0, activeHorizontalScrollOffset());
            Color bornClr = {78, 201, 176};    // teal
            Color changeClr = {220, 220, 170}; // yellow
            Color diedClr = {244, 71, 71};     // red
            Color hdrFg = {128, 128, 128};

            if (lifecycleVarName_.empty())
            {
                std::string msg = "Click a variable in VARIABLES or OBJECTS to see its lifecycle.";
                size_t si = 0;
                int c = 1;
                int logicalCol = 0;
                while (si < msg.size() && c < w)
                {
                    char32_t cp = utf8Decode(msg, si);
                    if (logicalCol++ < hOff)
                        continue;
                    cells[1][c].ch = cp;
                    cells[1][c].fg = infoColor_;
                    cells[1][c].dirty = true;
                    c++;
                }
                return;
            }

            // Row 1: title
            {
                std::string title = " Lifecycle: '" + lifecycleVarName_ + "'";
                size_t si = 0;
                int c = 0;
                int logicalCol = 0;
                while (si < title.size() && c < w)
                {
                    char32_t cp = utf8Decode(title, si);
                    if (logicalCol++ < hOff)
                        continue;
                    cells[1][c].ch = cp;
                    cells[1][c].fg = {86, 156, 214};
                    cells[1][c].bold = true;
                    cells[1][c].dirty = true;
                    c++;
                }
            }

            if (lifecycleEvents_.empty())
            {
                std::string msg = "No lifecycle data. Run the code first (Ctrl+R).";
                if (contentH > 2)
                {
                    size_t si = 0;
                    int c = 1;
                    int logicalCol = 0;
                    while (si < msg.size() && c < w)
                    {
                        char32_t cp = utf8Decode(msg, si);
                        if (logicalCol++ < hOff)
                            continue;
                        cells[2][c].ch = cp;
                        cells[2][c].fg = tabInactiveFg_;
                        cells[2][c].dirty = true;
                        c++;
                    }
                }
                return;
            }

            // Row 2: column headers
            if (contentH > 2)
            {
                auto writeHdr = [&](int startCol, int maxW, const std::string &text)
                {
                    size_t si = 0;
                    int c = startCol, count = 0;
                    while (si < text.size() && c < w && count < maxW)
                    {
                        cells[2][c].ch = utf8Decode(text, si);
                        cells[2][c].fg = hdrFg;
                        cells[2][c].bold = true;
                        cells[2][c].dirty = true;
                        c++;
                        count++;
                    }
                };
                writeHdr(1, 6, "LINE");
                writeHdr(8, 10, "EVENT");
                writeHdr(19, 8, "TYPE");
                writeHdr(28, 12, "VALUE");
                writeHdr(41, 12, "BY WHOM");
            }

            // Row 3: separator
            if (contentH > 3)
            {
                for (int cc = 0; cc < w; cc++)
                {
                    cells[3][cc].ch = U'\u2500'; // ─
                    cells[3][cc].fg = {51, 51, 51};
                    cells[3][cc].dirty = true;
                }
            }

            // Data rows
            int startRow = 4;
            int startIdx = lifecycleScrollOffset_;
            for (int i = startIdx; i < (int)lifecycleEvents_.size() && startRow + (i - startIdx) < h; i++)
            {
                const auto &evt = lifecycleEvents_[i];
                int row = startRow + (i - startIdx);
                Color fg = (evt.find("BORN") != std::string::npos) ? bornClr : (evt.find("CHANGED") != std::string::npos) ? changeClr
                                                                           : (evt.find("DIED") != std::string::npos)      ? diedClr
                                                                                                                          : contentFg_;

                size_t si = 0;
                int c = 1;
                int logicalCol = 0;
                while (si < evt.size() && c < w)
                {
                    char32_t cp = utf8Decode(evt, si);
                    if (logicalCol++ < hOff)
                        continue;
                    cells[row][c].ch = cp;
                    cells[row][c].fg = fg;
                    cells[row][c].dirty = true;
                    c++;
                }
            }
        }

        // ── Timeline panel ───────────────────────────────────────────

        void renderTimeline(std::vector<std::vector<Cell>> &cells, int w, int h) const
        {
            if (h < 2 || w <= 0)
                return;
            int hOff = std::max(0, activeHorizontalScrollOffset());

            // Row 1: header (row 0 is the tab bar)
            {
                std::string hdr = " TIMELINE ";
                if (!timelineEvents_.empty())
                    hdr += "(" + std::to_string(timelineEvents_.size()) + " events)";
                Color hdrFg = {86, 156, 214};
                int c = 0;
                int logicalCol = 0;
                for (auto ch : hdr)
                {
                    if (logicalCol++ < hOff)
                        continue;
                    if (c >= w)
                        break;
                    cells[1][c].ch = static_cast<char32_t>(static_cast<unsigned char>(ch));
                    cells[1][c].fg = hdrFg;
                    cells[1][c].bold = true;
                    cells[1][c].dirty = true;
                    c++;
                }
            }

            if (timelineEvents_.empty())
            {
                // Empty state
                std::string msg = "  No timeline events. Use F5 to start a debug session.";
                if (h > 2)
                {
                    int c = 0;
                    int logicalCol = 0;
                    for (auto ch : msg)
                    {
                        if (logicalCol++ < hOff)
                            continue;
                        if (c >= w)
                            break;
                        cells[2][c].ch = static_cast<char32_t>(static_cast<unsigned char>(ch));
                        cells[2][c].fg = {128, 128, 128};
                        cells[2][c].dirty = true;
                        c++;
                    }
                }
                return;
            }

            // Data rows
            int startRow = 2;
            int startIdx = timelineScrollOffset_;
            for (int i = startIdx; i < (int)timelineEvents_.size() && startRow + (i - startIdx) < h; i++)
            {
                const auto &evt = timelineEvents_[i];
                int row = startRow + (i - startIdx);

                Color fg = contentFg_;
                if (evt.find("paused") != std::string::npos)
                    fg = {255, 200, 60}; // yellow for pause events
                else if (evt.find("step") != std::string::npos)
                    fg = {86, 156, 214}; // blue for step events
                else if (evt.find("breakpoint") != std::string::npos)
                    fg = {255, 80, 80}; // red for breakpoint hits

                size_t si = 0;
                int c = 1;
                int logicalCol = 0;
                while (si < evt.size() && c < w)
                {
                    char32_t cp = utf8Decode(evt, si);
                    if (logicalCol++ < hOff)
                        continue;
                    cells[row][c].ch = cp;
                    cells[row][c].fg = fg;
                    cells[row][c].dirty = true;
                    c++;
                }
            }
        }

        // ── Call Stack panel ─────────────────────────────────────────

        void renderCallStack(std::vector<std::vector<Cell>> &cells, int w, int h) const
        {
            if (h < 2 || w <= 0)
                return;
            int hOff = std::max(0, activeHorizontalScrollOffset());
            // Row 1: header (row 0 is the tab bar)
            {
                std::string hdr = " CALL STACK";
                Color hdrFg = {86, 156, 214};
                int c = 0;
                int logicalCol = 0;
                for (auto ch : hdr)
                {
                    if (logicalCol++ < hOff)
                        continue;
                    if (c >= w)
                        break;
                    cells[1][c].ch = static_cast<char32_t>(static_cast<unsigned char>(ch));
                    cells[1][c].fg = hdrFg;
                    cells[1][c].bold = true;
                    cells[1][c].dirty = true;
                    c++;
                }
            }

            if (callstackFrames_.empty())
            {
                std::string msg = "  No call stack. Start a debug session with F5.";
                if (h > 2)
                {
                    int c = 0;
                    int logicalCol = 0;
                    for (auto ch : msg)
                    {
                        if (logicalCol++ < hOff)
                            continue;
                        if (c >= w)
                            break;
                        cells[2][c].ch = static_cast<char32_t>(static_cast<unsigned char>(ch));
                        cells[2][c].fg = {128, 128, 128};
                        cells[2][c].dirty = true;
                        c++;
                    }
                }
                return;
            }

            // Frame rows
            int startRow = 2;
            int startIdx = callstackScrollOffset_;
            for (int i = startIdx; i < (int)callstackFrames_.size() && startRow + (i - startIdx) < h; i++)
            {
                int row = startRow + (i - startIdx);
                bool isSelected = (i == callstackSelectedFrame_);

                // Compose display: "▶ funcName:lineNo" or "  funcName:lineNo"
                std::string prefix = isSelected ? "▶ " : "  ";
                std::string display = prefix + callstackFrames_[i];

                Color fg = isSelected ? Color{255, 200, 60} : contentFg_;
                Color bg = isSelected ? Color{40, 40, 60} : contentBg_;

                int c = 0;
                int logicalCol = 0;
                for (size_t si = 0; si < display.size() && c < w; c++)
                {
                    char32_t cp = utf8Decode(display, si);
                    if (logicalCol++ < hOff)
                    {
                        c--;
                        continue;
                    }
                    cells[row][c].ch = cp;
                    cells[row][c].fg = fg;
                    cells[row][c].bg = bg;
                    cells[row][c].bold = isSelected;
                    cells[row][c].dirty = true;
                }
            }
        }

        // ── Help content ─────────────────────────────────────────────

        static std::vector<std::pair<std::string, std::string>> helpEntries()
        {
            auto entries = KeymapManager::instance().getHelpEntries();
            entries.push_back({"", ""});
            entries.push_back({"-- Commands --", ""});
            entries.push_back({":ide", "Switch to IDE mode"});
            entries.push_back({":terminal", "Switch to terminal mode"});
            entries.push_back({":help", "Show help in terminal mode"});
            entries.push_back({":quit", "Exit Xell"});
            return entries;
        }

        void renderHelp(std::vector<std::vector<Cell>> &cells, int w, int h) const
        {
            if (h < 2 || w <= 0)
                return;
            const auto &helpItems = helpEntries();

            int contentH = h - 1;
            int hOff = std::max(0, activeHorizontalScrollOffset());
            Color headerFg = {86, 156, 214}; // blue
            Color keyFg = {206, 145, 120};   // orange
            Color descFg = {204, 204, 204};  // gray

            // Title
            {
                std::string title = " Xell IDE - Keyboard Shortcuts";
                size_t si = 0;
                int c = 0;
                int logicalCol = 0;
                while (si < title.size() && c < w)
                {
                    char32_t cp = utf8Decode(title, si);
                    if (logicalCol++ < hOff)
                        continue;
                    cells[1][c].ch = cp;
                    cells[1][c].fg = headerFg;
                    cells[1][c].bold = true;
                    cells[1][c].dirty = true;
                    c++;
                }
            }

            // Separator
            if (contentH > 1)
            {
                for (int c = 1; c < w - 1 && c < 50; c++)
                {
                    cells[2][c].ch = U'─';
                    cells[2][c].fg = {51, 51, 51};
                    cells[2][c].dirty = true;
                }
            }

            // Help entries
            int startIdx = helpScrollOffset_;
            for (int i = 0; i < contentH - 2 && startIdx + i < (int)helpItems.size(); i++)
            {
                const auto &[key, desc] = helpItems[startIdx + i];
                int row = i + 3; // skip title + separator + tab bar
                if (row >= h)
                    break;

                int col = 1;
                // Key (padded to 28 chars)
                {
                    size_t si = 0;
                    int logicalCol = 0;
                    int count = 0;
                    while (si < key.size() && col < w && count < 28)
                    {
                        char32_t cp = utf8Decode(key, si);
                        if (logicalCol++ < hOff)
                            continue;
                        cells[row][col].ch = cp;
                        cells[row][col].fg = keyFg;
                        cells[row][col].dirty = true;
                        col++;
                        count++;
                    }
                }
                while (col < 30 && col < w)
                {
                    cells[row][col].dirty = true;
                    col++;
                }

                // Description
                {
                    size_t si = 0;
                    int logicalCol = 0;
                    while (si < desc.size() && col < w)
                    {
                        char32_t cp = utf8Decode(desc, si);
                        if (logicalCol++ < hOff)
                            continue;
                        cells[row][col].ch = cp;
                        cells[row][col].fg = descFg;
                        cells[row][col].dirty = true;
                        col++;
                    }
                }
            }
        }

        // ── Scrollbar for bottom panel ───────────────────────────────

        void renderTerminalScrollbar(std::vector<std::vector<Cell>> &cells, int w, int h) const
        {
            TerminalView *t = activeTerm();
            if (!t)
                return;

            int scrollOff = t->scrollOffset();
            int totalScrollback = t->scrollbackSize();
            int termH = h - 1; // exclude tab bar row

            if (termH < 2 || w < 2)
                return;

            // Only show scrollbar if there's scrollback content
            if (totalScrollback <= 0)
                return;

            int scrollCol = w - 1;
            int totalLines = totalScrollback + termH; // total virtual height
            int maxScroll = std::max(1, totalScrollback);

            // Proportional thumb
            int thumbH = std::max(1, termH * termH / totalLines);
            // Position: when scrollOff=0 (bottom), thumb is at bottom; when scrollOff=max, at top
            int thumbTop = 0;
            if (maxScroll > 0)
                thumbTop = (maxScroll - scrollOff) * (termH - thumbH) / maxScroll;
            thumbTop = std::clamp(thumbTop, 0, termH - thumbH);

            for (int r = 0; r < termH; r++)
            {
                int row = r + 1;
                if (row >= h || scrollCol >= (int)cells[row].size())
                    break;
                bool isThumb = (r >= thumbTop && r < thumbTop + thumbH);
                cells[row][scrollCol].ch = isThumb ? U'█' : U'░';
                cells[row][scrollCol].fg = isThumb ? Color{120, 120, 120} : Color{50, 50, 50};
                cells[row][scrollCol].bg = contentBg_;
                cells[row][scrollCol].dirty = true;
            }
        }

        // ── Horizontal scrollbar (bottom row of content area) ──────────────────
        // Matches the editor style: ─ track, ━ thumb, last content row.
        void renderHorizontalScrollbar(std::vector<std::vector<Cell>> &cells, int w, int h) const
        {
            // Determine the widest line for the current tab
            int maxW = 0;
            if (activeTab_ == BottomTab::OUTPUT)
            {
                std::lock_guard<std::mutex> lk(outputMutex_);
                maxW = maxOutputLineWidth_;
            }

            int contentW = w - 1; // leave rightmost col for vertical scrollbar
            if (maxW <= contentW || contentW < 4 || h < 3)
                return; // no overflow — no scrollbar needed

            int hBarRow = h - 1; // overlay on the last content row (same approach as editor)
            if (hBarRow < 1 || hBarRow >= h)
                return;

            int hOff = std::max(0, activeHorizontalScrollOffset());
            int maxScroll = maxW - contentW;
            int trackW = contentW;
            int thumbW = std::max(2, trackW * contentW / maxW);
            int thumbStart = (maxScroll > 0)
                                 ? hOff * (trackW - thumbW) / maxScroll
                                 : 0;
            thumbStart = std::clamp(thumbStart, 0, trackW - thumbW);

            Color thumbFg = {110, 110, 110};
            Color trackFg = {45, 45, 45};

            for (int c = 0; c < trackW && c < w; c++)
            {
                bool isThumb = (c >= thumbStart && c < thumbStart + thumbW);
                cells[hBarRow][c].ch = isThumb ? U'\u2501' : U'\u2500'; // ━ / ─
                cells[hBarRow][c].fg = isThumb ? thumbFg : trackFg;
                cells[hBarRow][c].bg = contentBg_;
                cells[hBarRow][c].dirty = true;
            }
        }

        void renderScrollbar(std::vector<std::vector<Cell>> &cells, int w, int h) const
        {
            int totalLines = activeContentLines();
            int visibleH = contentHeight();
            if (totalLines <= visibleH || visibleH < 1 || w < 2)
                return; // no scrollbar needed

            int scrollCol = w - 1;
            int trackH = h - 1; // exclude tab bar
            if (trackH < 2)
                return;

            int offset = 0;
            if (activeTab_ == BottomTab::OUTPUT)
            {
                std::lock_guard<std::mutex> lock(outputMutex_);
                offset = fileScrollOffset_;
            }
            else
            {
                offset = activeScrollOffset();
            }
            int maxScroll = std::max(1, totalLines - visibleH);

            float pos = (smoothScrollTab_ == activeTab_) ? smoothScrollPos_ : (float)offset;
            float frac = std::clamp(pos / (float)maxScroll, 0.0f, 1.0f);

            // Floating-point thumb range for sub-cell half-block interpolation
            float thumbHF = std::max(1.0f, (float)trackH * (float)visibleH / (float)totalLines);
            float thumbStartF = ((float)trackH - thumbHF) * frac;
            float thumbEndF = thumbStartF + thumbHF;

            for (int r = 0; r < trackH; r++)
            {
                int row = r + 1; // skip tab bar
                if (row >= h)
                    break;
                float cellTop = (float)r;
                float cellBot = (float)(r + 1);
                char32_t ch = U'░';
                bool isThumb = false;

                if (thumbEndF > cellTop + 0.15f && thumbStartF < cellBot - 0.15f)
                {
                    isThumb = true;
                    bool coversTop = (thumbStartF <= cellTop + 0.25f);
                    bool coversBot = (thumbEndF >= cellBot - 0.25f);
                    if (coversTop && coversBot)
                        ch = U'█';
                    else if (!coversTop && coversBot)
                        ch = U'▄';
                    else if (coversTop && !coversBot)
                        ch = U'▀';
                    else
                        ch = U'█';
                }

                cells[row][scrollCol].ch = ch;
                cells[row][scrollCol].fg = isThumb ? Color{120, 120, 120} : Color{50, 50, 50};
                cells[row][scrollCol].bg = contentBg_;
                cells[row][scrollCol].dirty = true;
            }
        }
    };

} // namespace xterm
