#pragma once

// =============================================================================
// Process & System builtins — cross-platform process management & system info
// =============================================================================
// ps, kill, kill_name, pkill, pgrep, pidof, pstree, jobs, bg, fg,
// nohup, nice, wait, ppid, exec, spawn, run_timeout, signal,
// exit_proc, getuid, is_root, id, whoami, hostname, uname, uptime,
// time_cmd, watch, strace, lsof, sys_info, os_name, arch
//
// NOTE: Some functions (pid, exit, run, run_capture) already exist in
// builtins_os.hpp and are NOT duplicated here.
// =============================================================================

#include "builtin_registry.hpp"
#include "../lib/errors/error.hpp"
#include "../shell/shell_runner.hpp"
#include "../shell/shell_resolver.hpp"
#include "../interpreter/shell_state.hpp"
#include "../os/sysinfo.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>
#include <chrono>
#include <thread>
#include <regex>
#include <algorithm>
#include <filesystem>
#include <functional>
#include <map>
#include <set>

#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#include <process.h>
#else
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <signal.h>
#include <pwd.h>
#include <grp.h>
#include <sys/utsname.h>
#include <dirent.h>
#endif

namespace xell
{

#ifdef _WIN32
    // Handles of processes started by spawn(): kept open so wait_pid() and
    // jobs() still see a process that has already exited (like an unreaped
    // child on POSIX).
    namespace spawned
    {
        inline std::mutex &mu()
        {
            static std::mutex m;
            return m;
        }
        inline std::map<int64_t, HANDLE> &handles()
        {
            static std::map<int64_t, HANDLE> h;
            return h;
        }
        inline bool running(int64_t pid)
        {
            std::lock_guard<std::mutex> lock(mu());
            auto it = handles().find(pid);
            return it != handles().end() && WaitForSingleObject(it->second, 0) == WAIT_TIMEOUT;
        }
    } // namespace spawned
#endif

    // PIDs of processes named `target` (pidof / kill_name). On Windows names
    // are compared without ".exe" and case-insensitively.
    inline std::vector<int64_t> pidsByName(const std::string &target)
    {
        auto norm = [](std::string s)
        {
#ifdef _WIN32
            for (auto &c : s)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (s.size() > 4 && s.compare(s.size() - 4, 4, ".exe") == 0)
                s.resize(s.size() - 4);
#endif
            return s;
        };
        const std::string want = norm(target);
        std::vector<int64_t> pids;
        for (auto &p : os::listProcesses())
        {
            bool matched = norm(p.name) == want;
            if (!matched && !p.cmdline.empty())
            {
                // Linux truncates comm to 15 chars: compare the program path too.
                std::string prog = p.cmdline.substr(0, p.cmdline.find(' '));
                matched = norm(std::filesystem::path(prog).filename().string()) == want || prog == target;
            }
            if (matched)
                pids.push_back(p.pid);
        }
        return pids;
    }

    // pstree text built from the process table: "name(pid)" lines, children
    // indented two spaces under their parent. Same output on every OS.
    inline std::string renderProcessTree(int64_t rootPid)
    {
        auto procs = os::listProcesses();
        std::map<int64_t, std::vector<const os::ProcInfo *>> children;
        std::map<int64_t, const os::ProcInfo *> byPid;
        for (const auto &p : procs)
            byPid[p.pid] = &p;
        for (const auto &p : procs)
            if (p.ppid != p.pid)
                children[p.ppid].push_back(&p);
        std::string out;
        std::set<int64_t> seen;
        std::function<void(const os::ProcInfo *, int)> walk = [&](const os::ProcInfo *p, int depth)
        {
            if (!seen.insert(p->pid).second)
                return;
            out += std::string(depth * 2, ' ') + p->name + "(" + std::to_string(p->pid) + ")\n";
            auto it = children.find(p->pid);
            if (it == children.end())
                return;
            auto kids = it->second;
            std::sort(kids.begin(), kids.end(), [](auto *a, auto *b) { return a->pid < b->pid; });
            for (auto *k : kids)
                walk(k, depth + 1);
        };
        if (rootPid > 0)
        {
            auto it = byPid.find(rootPid);
            if (it != byPid.end())
                walk(it->second, 0);
        }
        else
        {
            // Roots: processes whose parent is not in the table.
            std::vector<const os::ProcInfo *> roots;
            for (const auto &p : procs)
                if (p.ppid == p.pid || !byPid.count(p.ppid))
                    roots.push_back(&p);
            std::sort(roots.begin(), roots.end(), [](auto *a, auto *b) { return a->pid < b->pid; });
            for (auto *r : roots)
                walk(r, 0);
        }
        while (!out.empty() && out.back() == '\n')
            out.pop_back();
        return out;
    }

    inline void registerProcessBuiltins(BuiltinTable &t, ShellState *shellState = nullptr)
    {
        // =================================================================
        // ps() — list running processes → list of maps
        // Each map: {pid, name, cpu, mem} (cross-platform)
        // =================================================================
        t["ps"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("ps", 0, (int)args.size(), line);
            std::vector<XObject> procs;
            for (auto &p : os::listProcesses())
            {
                XMap m;
                m.set("pid", XObject::makeInt(p.pid));
                m.set("name", XObject::makeString(p.name));
                m.set("ppid", XObject::makeInt(p.ppid));
                m.set("mem", XObject::makeInt(p.rssBytes));
                procs.push_back(XObject::makeMap(std::move(m)));
            }
            return XObject::makeList(std::move(procs));
        };

        // =================================================================
        // kill(pid, signal=15) — send signal to process
        // =================================================================
        t["kill"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 1 || args.size() > 2)
                throw ArityError("kill", 1, (int)args.size(), line);
            if (!args[0].isInt())
                throw TypeError("kill() expects an integer PID", line);
            int sig = 15; // SIGTERM
            if (args.size() == 2)
            {
                if (!args[1].isInt())
                    throw TypeError("kill() signal must be an integer", line);
                sig = (int)args[1].asInt();
            }
            // One process only. On POSIX a pid <= 0 means a process group,
            // or (-1) every process we may signal: never from kill(pid).
            if (args[0].asInt() <= 0 || args[0].asInt() > INT32_MAX)
                return XObject::makeBool(false);
#ifdef _WIN32
            HANDLE hProc = OpenProcess(PROCESS_TERMINATE, FALSE, (DWORD)args[0].asInt());
            if (hProc)
            {
                TerminateProcess(hProc, 1);
                CloseHandle(hProc);
                return XObject::makeBool(true);
            }
            return XObject::makeBool(false);
#else
            int ret = ::kill((pid_t)args[0].asInt(), sig);
            return XObject::makeBool(ret == 0);
#endif
        };

        // =================================================================
        // kill_name(name) — kill all processes by name
        // =================================================================
        t["kill_name"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("kill_name", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("kill_name() expects a string process name", line);
            // Like killall: 0 if at least one process was killed, else 1.
            const int64_t self = os::currentPid();
            bool any = false;
            for (int64_t pid : pidsByName(args[0].asString()))
            {
                if (pid == self)
                    continue;
#ifdef _WIN32
                HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, (DWORD)pid);
                if (h)
                {
                    any = TerminateProcess(h, 1) != 0 || any;
                    CloseHandle(h);
                }
#else
                any = ::kill((pid_t)pid, SIGTERM) == 0 || any;
#endif
            }
            return XObject::makeInt(any ? 0 : 1);
        };

        // =================================================================
        // pkill(pattern) — kill processes matching pattern
        // =================================================================
        t["pkill"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("pkill", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("pkill() expects a string pattern", line);
#ifdef _WIN32
            // No direct pkill on Windows
            return XObject::makeInt(0);
#else
            ProcessOptions popts;
            popts.captureStdout = false;
            popts.captureStderr = false;
            popts.stdinMode = "closed";
            try
            {
                auto res = ShellRunner::run({"pkill", "--", args[0].asString()}, popts, line);
                return XObject::makeInt((int64_t)res.exitCode);
            }
            catch (...)
            {
                return XObject::makeInt(1);
            }
#endif
        };

        // =================================================================
        // pgrep(pattern) — find PIDs matching pattern → list of ints
        // =================================================================
        t["pgrep"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("pgrep", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("pgrep() expects a string pattern", line);
            std::string pattern = args[0].asString();
            std::vector<XObject> pids;
            for (auto &p : os::listProcesses())
                if (p.name.find(pattern) != std::string::npos || p.cmdline.find(pattern) != std::string::npos)
                    pids.push_back(XObject::makeInt(p.pid));
            return XObject::makeList(std::move(pids));
        };

        // =================================================================
        // pidof(name) — get PID by exact process name
        // =================================================================
        t["pidof"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("pidof", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("pidof() expects a string name", line);
            std::vector<XObject> pids;
            for (int64_t pid : pidsByName(args[0].asString()))
                pids.push_back(XObject::makeInt(pid));
            return XObject::makeList(std::move(pids));
        };

        // =================================================================
        // pstree(pid=0) — process tree as string (0 = current process)
        // =================================================================
        t["pstree"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() > 1)
                throw ArityError("pstree", 0, (int)args.size(), line);
            int64_t root = 0;
            if (args.size() == 1)
            {
                if (!args[0].isInt())
                    throw TypeError("pstree() expects an integer PID", line);
                root = args[0].asInt();
            }
            return XObject::makeString(renderProcessTree(root));
        };

        // =================================================================
        // jobs() — list background jobs tracked in ShellState
        // =================================================================
        t["jobs"] = [shellState](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("jobs", 0, (int)args.size(), line);
            if (!shellState)
                return XObject::makeString("");
            std::ostringstream oss;
            std::lock_guard<std::mutex> lock(shellState->mu);
            auto &jobs = shellState->bgJobs;
            for (auto it = jobs.begin(); it != jobs.end();)
            {
#ifdef _WIN32
                bool running = spawned::running(it->first);
#else
                int status = 0;
                bool running = waitpid(static_cast<pid_t>(it->first), &status, WNOHANG) == 0;
#endif
                if (running)
                {
                    oss << "[" << it->first << "] running  " << it->second << "\n";
                    ++it;
                }
                else
                {
                    it = jobs.erase(it);
                }
            }
            return XObject::makeString(oss.str());
        };

        // =================================================================
        // bg(pid) — resume process in background
        // =================================================================
        t["bg"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("bg", 1, (int)args.size(), line);
            if (!args[0].isInt())
                throw TypeError("bg() expects an integer PID", line);
            if (args[0].asInt() <= 0 || args[0].asInt() > INT32_MAX)
                return XObject::makeBool(false); // a group / every process on POSIX
#ifdef _WIN32
            return XObject::makeBool(false);
#else
            int ret = ::kill((pid_t)args[0].asInt(), SIGCONT);
            return XObject::makeBool(ret == 0);
#endif
        };

        // =================================================================
        // fg(pid) — send SIGCONT and wait for child completion
        // =================================================================
        t["fg"] = [shellState](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("fg", 1, (int)args.size(), line);
            if (!args[0].isInt())
                throw TypeError("fg() expects an integer PID", line);
            int64_t pid64 = args[0].asInt();
            if (pid64 <= 0)
                throw ValueError("fg() PID must be positive", line);
#ifdef _WIN32
            return XObject::makeBool(false);
#else
            pid_t p = static_cast<pid_t>(pid64);
            if (::kill(p, SIGCONT) != 0)
                return XObject::makeBool(false);
            int status = 0;
            waitpid(p, &status, 0);
            if (shellState)
            {
                std::lock_guard<std::mutex> lock(shellState->mu);
                auto &jobs = shellState->bgJobs;
                jobs.erase(std::remove_if(jobs.begin(), jobs.end(),
                                          [pid64](const std::pair<int64_t, std::string> &j)
                                          { return j.first == pid64; }),
                           jobs.end());
            }
            return XObject::makeBool(true);
#endif
        };

        // =================================================================
        // nohup(cmd) — run command immune to hangup signal
        // Returns map {pid, command}
        // =================================================================
        t["nohup"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("nohup", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("nohup() expects a string command", line);
#ifdef _WIN32
            // Detached, output discarded, outside any parent job (so it
            // survives the terminal that started xell), in the default shell.
            // The default shell, as for every command string.
            auto shArgv = defaultShellArgv(args[0].asString());
            std::string exe = shArgv[0];
            std::string cmdline = winproc::commandLine(exe, shArgv);
            std::wstring wexe = winproc::widen(exe), wcmd = winproc::widen(cmdline);
            HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                     nullptr, OPEN_EXISTING, 0, nullptr);
            if (nul != INVALID_HANDLE_VALUE)
                SetHandleInformation(nul, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
            STARTUPINFOW si;
            ZeroMemory(&si, sizeof(si));
            si.cb = sizeof(si);
            si.dwFlags = STARTF_USESTDHANDLES;
            si.hStdInput = si.hStdOutput = si.hStdError = nul;
            PROCESS_INFORMATION pi;
            ZeroMemory(&pi, sizeof(pi));
            const DWORD base = CREATE_NEW_PROCESS_GROUP | DETACHED_PROCESS;
            BOOL ok = CreateProcessW(wexe.c_str(), &wcmd[0], nullptr, nullptr, nul != INVALID_HANDLE_VALUE,
                                     base | CREATE_BREAKAWAY_FROM_JOB, nullptr, nullptr, &si, &pi);
            if (!ok) // the parent job may not allow breakaway
                ok = CreateProcessW(wexe.c_str(), &wcmd[0], nullptr, nullptr, nul != INVALID_HANDLE_VALUE,
                                    base, nullptr, nullptr, &si, &pi);
            if (nul != INVALID_HANDLE_VALUE)
                CloseHandle(nul);
            XMap m;
            m.set("command", args[0]);
            if (ok)
            {
                m.set("pid", XObject::makeInt((int64_t)pi.dwProcessId));
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
            else
                m.set("pid", XObject::makeInt(0));
            return XObject::makeMap(std::move(m));
#else
            ProcessOptions popts;
            popts.captureStdout = true;
            popts.captureStderr = false;
            popts.stdinMode = "closed";
            std::string pidStr;
            try
            {
                auto res = ShellRunner::run(
                    [&]
                    {
                        // sh starts the command (in the default shell) detached
                        // and prints its pid.
                        std::vector<std::string> argv = {"/bin/sh", "-c", "nohup \"$@\" > /dev/null 2>&1 & echo $!", "sh"};
                        for (auto &a : defaultShellArgv(args[0].asString()))
                            argv.push_back(a);
                        return argv;
                    }(),
                    popts, line);
                pidStr = res.stdoutStr;
            }
            catch (...)
            {
            }
            XMap m;
            m.set("command", args[0]);
            try
            {
                m.set("pid", XObject::makeInt(std::stoll(pidStr)));
            }
            catch (...)
            {
                m.set("pid", XObject::makeInt(0));
            }
            return XObject::makeMap(std::move(m));
#endif
        };

        // =================================================================
        // nice(cmd, level=10) — run with adjusted priority
        // =================================================================
        t["nice"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 1 || args.size() > 2)
                throw ArityError("nice", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("nice() expects a string command", line);
            int level = 10;
            if (args.size() == 2)
            {
                if (!args[1].isInt())
                    throw TypeError("nice() level must be an integer", line);
                level = (int)args[1].asInt();
            }
#ifdef _WIN32
            // No nice levels on Windows: run it at normal priority, through
            // the POSIX shell like everywhere else.
            (void)level;
            ProcessOptions popts;
            popts.captureStdout = false;
            popts.captureStderr = false;
            popts.stdinMode = "inherit";
            try
            {
                return XObject::makeInt((int64_t)runShellScript(resolveShell("", line), args[0].asString(), popts, line).exitCode);
            }
            catch (...)
            {
                return XObject::makeInt(1);
            }
#else
            ProcessOptions popts;
            popts.captureStdout = false;
            popts.captureStderr = false;
            popts.stdinMode = "inherit";
            try
            {
                std::vector<std::string> argv = {"nice", "-n", std::to_string(level)};
                for (auto &a : defaultShellArgv(args[0].asString()))
                    argv.push_back(a);
                auto res = ShellRunner::run(argv, popts, line);
                return XObject::makeInt((int64_t)res.exitCode);
            }
            catch (...)
            {
                return XObject::makeInt(1);
            }
#endif
        };

        // =================================================================
        // wait_pid(pid) — wait for process to finish, return exit status
        // =================================================================
        t["wait_pid"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("wait_pid", 1, (int)args.size(), line);
            if (!args[0].isInt())
                throw TypeError("wait_pid() expects an integer PID", line);
            int64_t pid64 = args[0].asInt();
            if (pid64 <= 0)
                throw ValueError("wait_pid() PID must be positive", line);
#ifdef _WIN32
            HANDLE h = nullptr;
            {
                std::lock_guard<std::mutex> lock(spawned::mu());
                auto it = spawned::handles().find(pid64);
                if (it != spawned::handles().end())
                {
                    h = it->second;
                    spawned::handles().erase(it);
                }
            }
            if (!h)
            {
                // Not ours: wait for it if it still exists (like POSIX).
                h = OpenProcess(SYNCHRONIZE, FALSE, (DWORD)pid64);
                if (!h)
                    return XObject::makeInt(0);
                WaitForSingleObject(h, INFINITE);
                CloseHandle(h);
                return XObject::makeInt(0);
            }
            WaitForSingleObject(h, INFINITE);
            DWORD code = 0;
            GetExitCodeProcess(h, &code);
            CloseHandle(h);
            return XObject::makeInt((int64_t)code);
#else
            int status = 0;
            pid_t result = waitpid((pid_t)pid64, &status, 0);
            if (result == -1)
            {
                // Process may not be a child — poll with kill(0)
                while (::kill((pid_t)pid64, 0) == 0)
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                return XObject::makeInt(0);
            }
            return XObject::makeInt((int64_t)(WIFEXITED(status) ? WEXITSTATUS(status) : -1));
#endif
        };

        // =================================================================
        // ppid() — parent process ID
        // =================================================================
        t["ppid"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("ppid", 0, (int)args.size(), line);
            return XObject::makeInt(os::parentPid());
        };

        // =================================================================
        // spawn(cmd) — spawn subprocess, return PID immediately
        // =================================================================
        t["spawn"] = [shellState](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("spawn", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("spawn() expects a string command", line);
#ifdef _WIN32
            // The default shell, as for every command string.
            auto shArgv = defaultShellArgv(args[0].asString());
            std::string exe = shArgv[0];
            std::string cmdline = winproc::commandLine(exe, shArgv);
            std::wstring wexe = winproc::widen(exe), wcmd = winproc::widen(cmdline);
            STARTUPINFOW si;
            PROCESS_INFORMATION pi;
            ZeroMemory(&si, sizeof(si));
            si.cb = sizeof(si);
            ZeroMemory(&pi, sizeof(pi));
            if (!CreateProcessW(wexe.c_str(), &wcmd[0], NULL, NULL, FALSE,
                                CREATE_NEW_PROCESS_GROUP, NULL, NULL, &si, &pi))
                throw ProcessError("spawn(): failed to create process", line);
            int64_t pid = (int64_t)pi.dwProcessId;
            CloseHandle(pi.hThread);
            {
                std::lock_guard<std::mutex> lock(spawned::mu());
                spawned::handles()[pid] = pi.hProcess;
            }
            if (shellState)
            {
                std::lock_guard<std::mutex> lock(shellState->mu);
                shellState->bgJobs.emplace_back(pid, args[0].asString());
            }
            return XObject::makeInt(pid);
#else
            // Prune finished background jobs and reap any other finished children
            if (shellState)
            {
                std::lock_guard<std::mutex> lock(shellState->mu);
                auto &jobs = shellState->bgJobs;
                for (auto it = jobs.begin(); it != jobs.end();)
                {
                    int st = 0;
                    if (waitpid(static_cast<pid_t>(it->first), &st, WNOHANG) == 0)
                        ++it;
                    else
                        it = jobs.erase(it);
                }
            }
            while (waitpid(-1, nullptr, WNOHANG) > 0)
            {
            }
            pid_t child = fork();
            if (child < 0)
                throw ProcessError("spawn(): fork failed", line);
            if (child == 0)
            {
                // Child process
                setsid(); // detach from parent
                execl("/bin/sh", "sh", "-c", args[0].asString().c_str(), nullptr);
                _exit(127);
            }
            if (shellState)
            {
                std::lock_guard<std::mutex> lock(shellState->mu);
                shellState->bgJobs.emplace_back(static_cast<int64_t>(child), args[0].asString());
            }
            return XObject::makeInt((int64_t)child);
#endif
        };

        // =================================================================
        // run_timeout(cmd, timeout_ms) — run command with timeout
        // Returns map {exit_code, timed_out, stdout}
        // =================================================================
        t["run_timeout"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("run_timeout", 2, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("run_timeout() expects a string command", line);
            if (!args[1].isInt())
                throw TypeError("run_timeout() timeout must be integer (ms)", line);
            int64_t timeoutMs = args[1].asInt();
            if (timeoutMs < 0)
                throw ValueError("run_timeout() timeout must be non-negative", line);

            // Default shell; the whole process tree is killed on timeout.
            ProcessOptions popts;
            popts.captureStdout = true;
            popts.captureStderr = false;
            popts.stdinMode = "closed";
            popts.hasMaxOutputLimit = false;
            popts.timeoutSeconds = timeoutMs > 0 ? timeoutMs / 1000.0 : 0.001;
            auto res = runShellScript(resolveShell("", line), args[0].asString(), popts, line);
            XMap m;
            m.set("timed_out", XObject::makeBool(res.timedOut));
            m.set("exit_code", XObject::makeInt(res.timedOut || res.signalNum != 0 ? -1 : (int64_t)res.exitCode));
            m.set("stdout", XObject::makeString(std::move(res.stdoutStr)));
            return XObject::makeMap(std::move(m));
        };

        // =================================================================
        // getuid() — get user ID (Unix only, returns 0 on Windows)
        // =================================================================
        t["getuid"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("getuid", 0, (int)args.size(), line);
#ifdef _WIN32
            return XObject::makeInt(0);
#else
            return XObject::makeInt((int64_t)::getuid());
#endif
        };

        // =================================================================
        // is_root() — check if running as root/admin
        // =================================================================
        t["is_root"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("is_root", 0, (int)args.size(), line);
#ifdef _WIN32
            // Elevated (administrator) token = root.
            bool elevated = false;
            HANDLE tok = nullptr;
            if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok))
            {
                TOKEN_ELEVATION e{};
                DWORD n = 0;
                if (GetTokenInformation(tok, TokenElevation, &e, sizeof(e), &n))
                    elevated = e.TokenIsElevated != 0;
                CloseHandle(tok);
            }
            return XObject::makeBool(elevated);
#else
            return XObject::makeBool(::getuid() == 0);
#endif
        };

        // =================================================================
        // id() — return map with uid, gid, groups
        // =================================================================
        t["id"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("id", 0, (int)args.size(), line);
#ifdef _WIN32
            XMap m;
            m.set("uid", XObject::makeInt(0));
            m.set("gid", XObject::makeInt(0));
            m.set("user", XObject::makeString("unknown"));
            m.set("groups", XObject::makeList({}));
            return XObject::makeMap(std::move(m));
#else
            XMap m;
            m.set("uid", XObject::makeInt((int64_t)::getuid()));
            m.set("gid", XObject::makeInt((int64_t)::getgid()));
            struct passwd pwdBuf, *pw = nullptr;
            char pwStr[1024];
            getpwuid_r(::getuid(), &pwdBuf, pwStr, sizeof(pwStr), &pw);
            m.set("user", XObject::makeString(pw ? pw->pw_name : "unknown"));

            // Get supplementary groups using actual count returned by getgroups()
            int ngroups = getgroups(0, nullptr);
            if (ngroups > 0)
            {
                std::vector<gid_t> groups(static_cast<size_t>(ngroups));
                int actual = getgroups(ngroups, groups.data());
                std::vector<XObject> grpList;
                for (int i = 0; i < actual; i++)
                {
                    struct group grpBuf, *gr = nullptr;
                    char grStr[1024];
                    if (getgrgid_r(groups[i], &grpBuf, grStr, sizeof(grStr), &gr) == 0 && gr)
                        grpList.push_back(XObject::makeString(gr->gr_name));
                }
                m.set("groups", XObject::makeList(std::move(grpList)));
            }
            else
            {
                m.set("groups", XObject::makeList({}));
            }
            return XObject::makeMap(std::move(m));
#endif
        };

        // =================================================================
        // whoami() — current username
        // =================================================================
        t["whoami"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("whoami", 0, (int)args.size(), line);
#ifdef _WIN32
            char buf[256];
            DWORD size = sizeof(buf);
            if (GetUserNameA(buf, &size))
                return XObject::makeString(std::string(buf));
            return XObject::makeString("unknown");
#else
            struct passwd pwdBuf, *pw = nullptr;
            char pwStr[1024];
            getpwuid_r(::getuid(), &pwdBuf, pwStr, sizeof(pwStr), &pw);
            return XObject::makeString(pw ? pw->pw_name : "unknown");
#endif
        };

        // =================================================================
        // hostname() — machine hostname
        // =================================================================
        t["hostname"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("hostname", 0, (int)args.size(), line);
            char buf[256];
#ifdef _WIN32
            DWORD size = sizeof(buf);
            if (GetComputerNameA(buf, &size))
                return XObject::makeString(std::string(buf));
            return XObject::makeString("unknown");
#else
            if (gethostname(buf, sizeof(buf)) == 0)
                return XObject::makeString(std::string(buf));
            return XObject::makeString("unknown");
#endif
        };

        // =================================================================
        // uname() — OS and kernel info → map
        // =================================================================
        t["uname"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("uname", 0, (int)args.size(), line);
            XMap m;
#ifdef _WIN32
            SYSTEM_INFO si;
            GetNativeSystemInfo(&si);
            const char *machine = si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64   ? "arm64"
                                  : si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ? "x86_64"
                                                                                              : "unknown";
            m.set("sysname", XObject::makeString("Windows"));
            m.set("nodename", XObject::makeString(os::hostName()));
            m.set("release", XObject::makeString(os::kernelRelease()));
            m.set("version", XObject::makeString(os::kernelRelease()));
            m.set("machine", XObject::makeString(machine));
#else
            struct utsname u;
            if (::uname(&u) == 0)
            {
                m.set("sysname", XObject::makeString(u.sysname));
                m.set("nodename", XObject::makeString(u.nodename));
                m.set("release", XObject::makeString(u.release));
                m.set("version", XObject::makeString(u.version));
                m.set("machine", XObject::makeString(u.machine));
            }
#endif
            return XObject::makeMap(std::move(m));
        };

        // =================================================================
        // uptime() — system uptime in seconds
        // =================================================================
        t["uptime"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("uptime", 0, (int)args.size(), line);
            return XObject::makeInt(os::uptimeSeconds());
        };

        // =================================================================
        // time_cmd(cmd) — measure command execution time
        // Returns map {elapsed_ms, exit_code}
        // =================================================================
        t["time_cmd"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("time_cmd", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("time_cmd() expects a string command", line);
            auto start = std::chrono::steady_clock::now();
            int exitCode = 1;
            ProcessOptions popts;
            popts.captureStdout = false;
            popts.captureStderr = false;
            popts.stdinMode = "inherit";
            try
            {
                auto res = runShellScript(resolveShell("", line), args[0].asString(), popts, line);
                exitCode = res.exitCode;
            }
            catch (...)
            {
            }
            auto end = std::chrono::steady_clock::now();
            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
            XMap m;
            m.set("elapsed_ms", XObject::makeInt((int64_t)ms));
            m.set("exit_code", XObject::makeInt((int64_t)exitCode));
            return XObject::makeMap(std::move(m));
        };

        // =================================================================
        // watch(cmd, interval_secs=2, count=1) — repeat command
        // Returns list of outputs
        // =================================================================
        t["watch"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 1 || args.size() > 3)
                throw ArityError("watch", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("watch() expects a string command", line);
            int64_t intervalSecs = 2;
            int64_t count = 1;
            if (args.size() >= 2)
            {
                if (!args[1].isInt())
                    throw TypeError("watch() interval_secs must be an integer", line);
                intervalSecs = args[1].asInt();
                if (intervalSecs < 0)
                    throw ValueError("watch() interval_secs must be non-negative", line);
            }
            if (args.size() >= 3)
            {
                if (!args[2].isInt())
                    throw TypeError("watch() count must be an integer", line);
                count = args[2].asInt();
                if (count < 0)
                    throw ValueError("watch() count must be non-negative", line);
            }

            std::vector<XObject> results;
            for (int64_t i = 0; i < count; i++)
            {
                if (i > 0)
                    std::this_thread::sleep_for(std::chrono::seconds(intervalSecs));
                ProcessOptions popts;
                popts.captureStdout = true;
                popts.captureStderr = false;
                popts.stdinMode = "closed";
                try
                {
                    auto res = runShellScript(resolveShell("", line), args[0].asString(), popts, line);
                    std::string out = res.stdoutStr;
                    while (!out.empty() && (out.back() == '\n' || out.back() == '\r'))
                        out.pop_back();
                    results.push_back(XObject::makeString(out));
                }
                catch (...)
                {
                    results.push_back(XObject::makeString(""));
                }
            }
            return XObject::makeList(std::move(results));
        };

        // =================================================================
        // strace(cmd) — trace system calls (Unix only, wraps strace)
        // Returns the strace output as string
        // =================================================================
        t["strace"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("strace", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("strace() expects a string command", line);
#ifdef _WIN32
            throw RuntimeError("strace() is not available on Windows", line);
#else
            ProcessOptions popts;
            popts.captureStdout = true;
            popts.captureStderr = true;
            popts.stdinMode = "closed";
            try
            {
                std::vector<std::string> argv = {"strace", "-c"};
                for (auto &a : defaultShellArgv(args[0].asString()))
                    argv.push_back(a);
                auto res = ShellRunner::run(argv, popts, line);
                std::string out = res.stdoutStr + res.stderrStr;
                while (!out.empty() && (out.back() == '\n' || out.back() == '\r'))
                    out.pop_back();
                return XObject::makeString(out);
            }
            catch (...)
            {
                return XObject::makeString("");
            }
#endif
        };

        // =================================================================
        // lsof() — list open files
        // =================================================================
        t["lsof"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("lsof", 0, (int)args.size(), line);
#ifdef _WIN32
            return XObject::makeString(captureSystem(std::vector<std::string>{"handle"}));
#else
            return XObject::makeString(captureSystem("lsof -p " + std::to_string(getpid()) + " 2>/dev/null"));
#endif
        };

        // =================================================================
        // sys_info() — map of OS name, version, architecture
        // =================================================================
        t["sys_info"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("sys_info", 0, (int)args.size(), line);
            XMap m;
#ifdef _WIN32
            m.set("os", XObject::makeString("windows"));
            SYSTEM_INFO si;
            GetNativeSystemInfo(&si);
            switch (si.wProcessorArchitecture)
            {
            case PROCESSOR_ARCHITECTURE_AMD64:
                m.set("arch", XObject::makeString("x86_64"));
                break;
            case PROCESSOR_ARCHITECTURE_ARM64:
                m.set("arch", XObject::makeString("arm64"));
                break;
            default:
                m.set("arch", XObject::makeString("unknown"));
            }
            m.set("kernel", XObject::makeString(os::kernelRelease()));
            m.set("hostname", XObject::makeString(os::hostName()));
#else
            struct utsname u;
            if (::uname(&u) == 0)
            {
                std::string sysname = u.sysname;
                std::transform(sysname.begin(), sysname.end(), sysname.begin(), ::tolower);
                m.set("os", XObject::makeString(sysname));
                m.set("arch", XObject::makeString(u.machine));
                m.set("kernel", XObject::makeString(u.release));
                m.set("hostname", XObject::makeString(u.nodename));
            }
#endif
            m.set("cpu_count", XObject::makeInt(os::cpuCount()));
            return XObject::makeMap(std::move(m));
        };

        // =================================================================
        // os_name() — "linux", "windows", or "macos"
        // =================================================================
        t["os_name"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("os_name", 0, (int)args.size(), line);
#ifdef _WIN32
            return XObject::makeString("windows");
#elif __APPLE__
            return XObject::makeString("macos");
#else
            return XObject::makeString("linux");
#endif
        };

        // =================================================================
        // arch() — "x86_64", "arm64", etc.
        // =================================================================
        t["arch"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("arch", 0, (int)args.size(), line);
#ifdef _WIN32
            SYSTEM_INFO si;
            GetNativeSystemInfo(&si);
            switch (si.wProcessorArchitecture)
            {
            case PROCESSOR_ARCHITECTURE_AMD64:
                return XObject::makeString("x86_64");
            case PROCESSOR_ARCHITECTURE_ARM64:
                return XObject::makeString("arm64");
            case PROCESSOR_ARCHITECTURE_INTEL:
                return XObject::makeString("x86");
            default:
                return XObject::makeString("unknown");
            }
#else
            struct utsname u;
            if (::uname(&u) == 0)
                return XObject::makeString(u.machine);
            return XObject::makeString("unknown");
#endif
        };

        // =================================================================
        // exec_proc(path, args_list) — replace process with exec (Unix)
        // =================================================================
        t["exec_proc"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 1 || args.size() > 2)
                throw ArityError("exec_proc", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("exec_proc() expects a string path", line);
#ifdef _WIN32
            throw RuntimeError("exec_proc() is not available on Windows", line);
#else
            std::string path = args[0].asString();
            std::vector<std::string> argStrs;
            argStrs.push_back(path);
            if (args.size() == 2)
            {
                if (!args[1].isList())
                    throw TypeError("exec_proc() second argument must be a list of strings", line);
                for (auto &a : args[1].asList())
                    argStrs.push_back(a.isString() ? a.asString() : a.toString());
            }
            std::vector<char *> argv;
            for (auto &s : argStrs)
                argv.push_back(const_cast<char *>(s.c_str()));
            argv.push_back(nullptr);
            execv(path.c_str(), argv.data());
            // If we get here, exec failed
            throw ProcessError("exec_proc(): exec failed for " + path, line);
#endif
        };

        // =================================================================
        // signal_send(pid, signal) — send a specific signal
        // =================================================================
        t["signal_send"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("signal_send", 2, (int)args.size(), line);
            if (!args[0].isInt() || !args[1].isInt())
                throw TypeError("signal_send() expects (pid, signal) as integers", line);
            if (args[0].asInt() <= 0 || args[0].asInt() > INT32_MAX)
                return XObject::makeBool(false); // a group / every process on POSIX
#ifdef _WIN32
            return XObject::makeBool(false);
#else
            int ret = ::kill((pid_t)args[0].asInt(), (int)args[1].asInt());
            return XObject::makeBool(ret == 0);
#endif
        };
    }

} // namespace xell
