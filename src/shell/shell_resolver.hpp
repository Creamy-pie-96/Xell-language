#pragma once

// =============================================================================
// shell_resolver.hpp — Which program runs a command string or a shell{} body
// =============================================================================
// One place that turns a shell name ("bash", "pwsh", "cmd", "python", a path,
// or "" for the default) into:
//   * the argv that runs a script with it      (argvFor)
//   * how @{...} values are referenced safely  (varRef — values travel in
//     environment variables, never spliced into the script text)
//   * the fail-fast prelude for shell{} blocks (failFastPrefix)
//
// Default shell (""): $XELL_SHELL if set, else the OS's own shell —
// /bin/sh on Unix, cmd.exe (%COMSPEC%) on Windows — like Python's
// subprocess(shell=True). "sh"/"bash" on Windows mean Git for Windows'
// sh.exe/bash.exe, with a clear error when it is not installed.
// =============================================================================

#include "shell_runner.hpp"

#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace xell
{
    struct ShellSpec
    {
        enum class Kind
        {
            Posix,       // sh, bash, zsh, dash, ksh, ...: -c, $VAR, set -e
            PowerShell,  // pwsh, powershell: -EncodedCommand, ${env:VAR}
            Cmd,         // cmd.exe: /d /s /c (multi-line: a temp .cmd file)
            Interpreter, // python -c, node -e, fish -c, ...: no interpolation
        };

        std::string name;    // normalized name ("bash", "pwsh", "cmd", ...)
        std::string program; // what to execute (a path, or a name on PATH)
        Kind kind = Kind::Posix;
        std::string scriptFlag = "-c"; // Interpreter kind: flag before the code

        bool supportsInterpolation() const { return kind == Kind::Posix || kind == Kind::PowerShell; }

        /// How the script refers to the environment variable `var` holding an
        /// interpolated value. `unquoted`: the reference stands outside any
        /// quotes in the script, so POSIX shells need it quoted (no splitting).
        std::string varRef(const std::string &var, bool unquoted) const
        {
            if (kind == Kind::PowerShell)
                return "${env:" + var + "}"; // never split; braces end the name
            return unquoted ? "\"${" + var + "}\"" : "${" + var + "}";
        }

        /// Prelude that makes a shell{} block stop at the first failure.
        std::string failFastPrefix() const
        {
            if (kind == Kind::Posix)
                return "set -e\n";
            if (kind == Kind::PowerShell)
                return "$ErrorActionPreference = 'Stop'\n";
            return "";
        }

        /// argv that runs `script`. A cmd.exe script with several lines is
        /// written to a temporary .cmd file; its path goes to `tempPath` and
        /// the caller deletes it after the run.
        std::vector<std::string> argvFor(const std::string &script, std::string &tempPath, int line = 0) const
        {
            tempPath.clear();
            switch (kind)
            {
            case Kind::PowerShell:
                // Base64 UTF-16LE: no quoting layer can change the script.
                return {program, "-NoProfile", "-NonInteractive", "-EncodedCommand", encodePowerShell(script)};
            case Kind::Cmd:
                if (script.find('\n') == std::string::npos)
                    return {program, "/d", "/s", "/c", script};
                tempPath = writeTempScript(script, line);
                return {program, "/d", "/s", "/c", "\"" + tempPath + "\""};
            case Kind::Interpreter:
                return {program, scriptFlag, script};
            case Kind::Posix:
            default:
                return {program, "-c", script};
            }
        }

    private:
        static std::string encodePowerShell(const std::string &utf8)
        {
            // UTF-8 -> UTF-16LE bytes
            std::string bytes;
            bytes.reserve(utf8.size() * 2);
            auto put16 = [&](uint32_t u)
            {
                bytes.push_back(static_cast<char>(u & 0xFF));
                bytes.push_back(static_cast<char>((u >> 8) & 0xFF));
            };
            for (size_t i = 0; i < utf8.size();)
            {
                unsigned char c = static_cast<unsigned char>(utf8[i]);
                uint32_t cp = 0xFFFD;
                size_t len = 1;
                if (c < 0x80)
                    cp = c;
                else if ((c >> 5) == 0x6 && i + 1 < utf8.size())
                    cp = ((c & 0x1F) << 6) | (utf8[i + 1] & 0x3F), len = 2;
                else if ((c >> 4) == 0xE && i + 2 < utf8.size())
                    cp = ((c & 0x0F) << 12) | ((utf8[i + 1] & 0x3F) << 6) | (utf8[i + 2] & 0x3F), len = 3;
                else if ((c >> 3) == 0x1E && i + 3 < utf8.size())
                    cp = ((c & 0x07) << 18) | ((utf8[i + 1] & 0x3F) << 12) | ((utf8[i + 2] & 0x3F) << 6) |
                         (utf8[i + 3] & 0x3F),
                    len = 4;
                i += len;
                if (cp >= 0x10000)
                {
                    cp -= 0x10000;
                    put16(0xD800 + (cp >> 10));
                    put16(0xDC00 + (cp & 0x3FF));
                }
                else
                    put16(cp);
            }
            static const char *tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            std::string out;
            size_t i = 0;
            for (; i + 2 < bytes.size(); i += 3)
            {
                uint32_t v = (uint8_t(bytes[i]) << 16) | (uint8_t(bytes[i + 1]) << 8) | uint8_t(bytes[i + 2]);
                out += tbl[(v >> 18) & 63];
                out += tbl[(v >> 12) & 63];
                out += tbl[(v >> 6) & 63];
                out += tbl[v & 63];
            }
            if (i < bytes.size())
            {
                uint32_t v = uint8_t(bytes[i]) << 16;
                if (i + 1 < bytes.size())
                    v |= uint8_t(bytes[i + 1]) << 8;
                out += tbl[(v >> 18) & 63];
                out += tbl[(v >> 12) & 63];
                out += i + 1 < bytes.size() ? tbl[(v >> 6) & 63] : '=';
                out += '=';
            }
            return out;
        }

        static std::string writeTempScript(const std::string &script, int line)
        {
            static std::atomic<unsigned> counter{0};
            std::error_code ec;
            auto dir = std::filesystem::temp_directory_path(ec);
            if (ec)
                throw ProcessError("cannot find a temporary folder for the cmd script", line);
            auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
            auto path = dir / ("xell-" + std::to_string(stamp) + "-" + std::to_string(counter++) + ".cmd");
            std::ofstream f(path, std::ios::binary);
            if (!f)
                throw ProcessError("cannot write the temporary cmd script " + path.string(), line);
            f << "@echo off\r\n";
            for (char c : script)
            {
                if (c == '\n')
                    f << "\r\n";
                else if (c != '\r')
                    f << c;
            }
            f << "\r\n";
            return path.string();
        }
    };

    namespace shellresolve
    {
        inline std::string baseName(const std::string &nameOrPath)
        {
            std::string b = nameOrPath;
            size_t slash = b.find_last_of("/\\");
            if (slash != std::string::npos)
                b = b.substr(slash + 1);
            for (char &c : b)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (b.size() > 4 && b.compare(b.size() - 4, 4, ".exe") == 0)
                b.resize(b.size() - 4);
            return b;
        }

        inline bool hasDir(const std::string &s) { return s.find_first_of("/\\") != std::string::npos; }

        /// Program on PATH ("" if not found).
        inline std::string onPath(const std::string &name)
        {
            const char *p = std::getenv("PATH");
#ifdef _WIN32
            return winproc::resolveProgram(name, p ? p : "");
#else
            std::string path = p ? p : "";
            size_t pos = 0;
            while (pos <= path.size())
            {
                size_t sep = path.find(':', pos);
                if (sep == std::string::npos)
                    sep = path.size();
                std::string dir = path.substr(pos, sep - pos);
                std::string full = (dir.empty() ? "." : dir) + "/" + name;
                if (access(full.c_str(), X_OK) == 0)
                    return full;
                if (sep == path.size())
                    break;
                pos = sep + 1;
            }
            return {};
#endif
        }

#ifdef _WIN32
        // Git for Windows' bash.exe (next to its sh.exe), never System32's
        // WSL launcher.
        inline std::string gitBash()
        {
            std::string sh = findPosixShell();
            if (sh.empty())
                return {};
            std::filesystem::path dir = std::filesystem::path(sh).parent_path();
            for (auto cand : {dir / "bash.exe", dir.parent_path() / "bin" / "bash.exe",
                              dir.parent_path().parent_path() / "bin" / "bash.exe",
                              dir.parent_path() / "usr" / "bin" / "bash.exe"})
                if (winproc::isFile(cand.string()))
                    return cand.string();
            return {};
        }
#endif
    } // namespace shellresolve

    /// Resolve a shell by name or path ("" = the default shell).
    inline ShellSpec resolveShell(const std::string &nameOrPath, int line = 0)
    {
        using namespace shellresolve;
        std::string want = nameOrPath;
        if (want.empty())
        {
            const char *env = std::getenv("XELL_SHELL");
            if (env && *env)
                want = env;
        }

        ShellSpec s;
        if (want.empty())
        {
#ifdef _WIN32
            const char *comspec = std::getenv("COMSPEC");
            s.name = "cmd";
            s.program = (comspec && *comspec) ? comspec : "cmd.exe";
            s.kind = ShellSpec::Kind::Cmd;
#else
            s.name = "sh";
            s.program = "/bin/sh";
            s.kind = ShellSpec::Kind::Posix;
#endif
            return s;
        }

        s.name = baseName(want);
        const std::string &n = s.name;
        if (n == "sh" || n == "bash" || n == "zsh" || n == "dash" || n == "ash" || n == "ksh" || n == "mksh" ||
            n == "busybox")
            s.kind = ShellSpec::Kind::Posix;
        else if (n == "pwsh" || n == "powershell")
            s.kind = ShellSpec::Kind::PowerShell;
        else if (n == "cmd")
            s.kind = ShellSpec::Kind::Cmd;
        else
        {
            s.kind = ShellSpec::Kind::Interpreter;
            if (n == "node" || n == "ruby" || n == "perl" || n == "lua")
                s.scriptFlag = "-e";
            else if (n == "php")
                s.scriptFlag = "-r";
            else
                s.scriptFlag = "-c"; // python, python3, py, fish, ...
        }

        if (hasDir(want))
        {
            std::error_code ec;
            if (!std::filesystem::exists(want, ec))
                throw ProcessError("shell '" + want + "' does not exist", line);
            s.program = want;
            return s;
        }

#ifdef _WIN32
        if (n == "sh")
            s.program = findPosixShell();
        else if (n == "bash")
            s.program = gitBash();
        else if (n == "cmd")
        {
            const char *comspec = std::getenv("COMSPEC");
            s.program = (comspec && *comspec) ? comspec : onPath("cmd.exe");
        }
        else
            s.program = onPath(want);
        if (s.program.empty())
        {
            if (n == "sh" || n == "bash")
                throw ProcessError("shell '" + want + "' needs Git for Windows (" + n +
                                       ".exe not found); install it or set XELL_POSIX_SHELL",
                                   line);
            throw ProcessError("shell '" + want + "' not found on PATH", line);
        }
#else
        if (n == "cmd")
            throw ProcessError("shell 'cmd' is only available on Windows", line);
        s.program = (n == "sh") ? std::string("/bin/sh") : onPath(want);
        if (s.program.empty())
            throw ProcessError("shell '" + want + "' not found on PATH", line);
#endif
        return s;
    }

    /// argv that runs a one-line command with the default shell (builtins).
    inline std::vector<std::string> defaultShellArgv(const std::string &cmd)
    {
        std::string temp;
        return resolveShell("").argvFor(cmd, temp); // one line: never a temp file
    }

    /// Runs `script` with `spec`; removes the temp script file afterwards.
    inline ProcessExecutionResult runShellScript(const ShellSpec &spec, const std::string &script,
                                                 const ProcessOptions &opts, int line = 0)
    {
        std::string temp;
        auto argv = spec.argvFor(script, temp, line);
        struct Remove
        {
            std::string p;
            ~Remove()
            {
                if (!p.empty())
                {
                    std::error_code ec;
                    std::filesystem::remove(p, ec);
                }
            }
        } remover{temp};
        return ShellRunner::run(argv, opts, line);
    }

    /// Stdout of a fixed system command written for the OS's own shell
    /// (/bin/sh, cmd.exe; not $XELL_SHELL), or of an argv run without a
    /// shell; trailing newlines trimmed, "" if it can't run. For built-ins
    /// that wrap system tools: never put user input in `cmd`, pass an argv.
    inline std::string captureSystem(const std::vector<std::string> &argv)
    {
        ProcessOptions o;
        o.captureStdout = true;
        o.captureStderr = false;
        o.discardStderr = true;
        o.stdinMode = "closed";
        std::string out;
        try
        {
            out = ShellRunner::run(argv, o).stdoutStr;
        }
        catch (const std::exception &)
        {
            return "";
        }
        while (!out.empty() && (out.back() == '\n' || out.back() == '\r'))
            out.pop_back();
        return out;
    }

    inline std::string captureSystem(const std::string &cmd)
    {
#ifdef _WIN32
        std::string temp; // one line: never a temp file
        return captureSystem(resolveShell("cmd").argvFor(cmd, temp));
#else
        return captureSystem(std::vector<std::string>{"/bin/sh", "-c", cmd});
#endif
    }

} // namespace xell
