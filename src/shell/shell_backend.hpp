#pragma once

// =============================================================================
// shell_backend.hpp — Which shell runs the REPL's command lines
// =============================================================================
// The Xell REPL owns the prompt, line editing, history, completion, `cd` and
// the environment. A line that is a system command (`git status`, `ls | wc`)
// is handed to a backend shell, one process per command, in the REPL's cwd
// and environment.
//
// Chosen by $XELL_SHELL — a name or a path:
//   sh, bash, zsh, dash, ksh, fish   -> <shell> -c "<line>"
//   pwsh, powershell                 -> <shell> -NoProfile -NoLogo -Command "<line>"
//   cmd                              -> cmd /d /s /c "<line>"
// Default: /bin/sh on Unix, cmd.exe on Windows (unchanged behaviour).
// =============================================================================

#include <cctype>
#include <cstdlib>
#include <string>
#include <vector>

namespace xell
{

    struct ShellBackend
    {
        enum class Kind
        {
            Posix,
            PowerShell,
            Cmd
        };

        std::string program;
        Kind kind = Kind::Posix;

        /// argv that runs `line` with this shell.
        std::vector<std::string> argvFor(const std::string &line) const
        {
            switch (kind)
            {
            case Kind::PowerShell:
                return {program, "-NoProfile", "-NoLogo", "-Command", line};
            case Kind::Cmd:
                return {program, "/d", "/s", "/c", line};
            case Kind::Posix:
            default:
                return {program, "-c", line};
            }
        }

        /// Words in this shell are quoted the POSIX way.
        bool posixQuoting() const { return kind == Kind::Posix; }

        static Kind kindOf(const std::string &programOrName)
        {
            std::string base = programOrName;
            size_t slash = base.find_last_of("/\\");
            if (slash != std::string::npos)
                base = base.substr(slash + 1);
            for (char &c : base)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (base.size() > 4 && base.compare(base.size() - 4, 4, ".exe") == 0)
                base.resize(base.size() - 4);
            if (base == "pwsh" || base == "powershell")
                return Kind::PowerShell;
            if (base == "cmd")
                return Kind::Cmd;
            return Kind::Posix;
        }

        /// The backend from $XELL_SHELL, else the platform default.
        static ShellBackend fromEnvironment()
        {
            ShellBackend b;
            const char *env = std::getenv("XELL_SHELL");
            if (env && *env)
            {
                b.program = env;
                b.kind = kindOf(b.program);
                return b;
            }
#ifdef _WIN32
            const char *comspec = std::getenv("COMSPEC");
            b.program = (comspec && *comspec) ? comspec : "cmd.exe";
            b.kind = Kind::Cmd;
#else
            b.program = "/bin/sh";
            b.kind = Kind::Posix;
#endif
            return b;
        }
    };

} // namespace xell
