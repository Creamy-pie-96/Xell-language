#pragma once

#include <string>
#include <cstdlib>
#ifndef _WIN32
#include <unistd.h>
#endif
#include "../lexer/token.hpp"
#include "shell_runner.hpp"

namespace xell
{
    class ShellAdapter
    {
    public:
        static std::string findShellExecutable()
        {
#ifdef _WIN32
            // Shell blocks are POSIX sh scripts on every OS: Git for Windows'
            // sh, found by findPosixShell(). "sh" makes ShellRunner report a
            // clear error when none is installed.
            std::string sh = findPosixShell();
            return sh.empty() ? std::string("sh") : sh;
#else
            const char *shellEnv = std::getenv("SHELL");
            if (shellEnv && *shellEnv != '\0' && isPosixShell(shellEnv))
            {
                if (access(shellEnv, X_OK) == 0)
                    return shellEnv;
            }
            if (access("/bin/sh", X_OK) == 0)
                return "/bin/sh";
            return "sh";
#endif
        }

        static bool isPosixShell(const std::string &shellPath)
        {
            // Extract basename
            size_t slash = shellPath.find_last_of("/\\");
            std::string base = (slash == std::string::npos) ? shellPath : shellPath.substr(slash + 1);
            for (auto &c : base)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (base.size() > 4 && base.compare(base.size() - 4, 4, ".exe") == 0)
                base.resize(base.size() - 4);

            if (base == "sh" || base == "bash" || base == "zsh" ||
                base == "dash" || base == "ash" || base == "ksh" ||
                base == "busybox")
            {
                return true;
            }
            return false;
        }

        static std::string getFailFastPrefix(const std::string &shellPath)
        {
            if (isPosixShell(shellPath))
            {
                return "set -e\n";
            }
            return "";
        }

        static std::string formatVarRef(const std::string &varName, ShellQuoteContext quoteContext)
        {
            if (quoteContext == ShellQuoteContext::UNQUOTED)
            {
                return "\"$" + varName + "\"";
            }
            else if (quoteContext == ShellQuoteContext::DOUBLE_QUOTES)
            {
                return "$" + varName;
            }
            return "$" + varName;
        }
    };
} // namespace xell
