// =============================================================================
// process.cpp — Subprocess execution for Xell
// =============================================================================
//
//   run()         — inherits stdin/stdout/stderr, returns exit code
//   run_capture() — captures stdout + stderr into strings
//   run_argv()    — runs a program directly (no shell), inherits std streams
//
// All of them go through the one process engine (ShellRunner) and the one
// shell resolver: command strings use the default shell ($XELL_SHELL, else
// /bin/sh on Unix and cmd.exe on Windows).
// =============================================================================

#include "os.hpp"
#include "../lib/errors/error.hpp"
#include "../shell/shell_resolver.hpp"

#include <cstdlib>
#include <string>
#include <vector>

namespace xell
{
    namespace os
    {
        int run_argv(const std::vector<std::string> &argv)
        {
            if (argv.empty())
                return 127;
            ProcessOptions o;
            o.stdinMode = "inherit";
            o.captureStdout = false;
            o.captureStderr = false;
            o.hasMaxOutputLimit = false;
            try
            {
                return ShellRunner::run(argv, o).exitCode;
            }
            catch (const ProcessError &)
            {
                return 127; // could not start, like a shell's "not found"
            }
        }

        int run(const std::string &command)
        {
            ProcessOptions o;
            o.stdinMode = "inherit";
            o.captureStdout = false;
            o.captureStderr = false;
            o.hasMaxOutputLimit = false;
            return runShellScript(resolveShell(""), command, o).exitCode;
        }

        ProcessResult run_capture(const std::string &command)
        {
            ProcessOptions o;
            o.stdinMode = "inherit";
            o.hasMaxOutputLimit = false;
            auto r = runShellScript(resolveShell(""), command, o);
            return {r.exitCode, std::move(r.stdoutStr), std::move(r.stderrStr)};
        }
    } // namespace os
} // namespace xell

#ifdef _WIN32
// ======================= WINDOWS ============================================
#include <windows.h>

namespace xell
{
    namespace os
    {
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
// ======================== UNIX ==============================================
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#include <unistd.h>

namespace xell
{
    namespace os
    {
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
