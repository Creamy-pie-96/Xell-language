#pragma once

// =============================================================================
// Shell Utility builtins — shell-like convenience functions
// =============================================================================
//
// These complement the existing OS/IO builtins with shell-style utilities:
//
// Output:      error(msg)        — print to stderr
// Terminal:    clear(), reset()
// Session:     logout()
// Aliases:     alias(name, cmd), unalias(name)
// Environment: export_env(name, val), env_list(), printenv(name?),
//              set_env(name, val)
// Lookup:      which(cmd), whereis(cmd), type_cmd(cmd)
// Help:        man(topic)
// History:     history()
// Misc:        yes_cmd(text?), true_val(), false_val()
//
// Already exist (NOT duplicated here):
//   print (IO), exit (IO), type/typeof (Type),
//   env_get/env_set/env_unset/env_has (OS), run/run_capture (OS), pid (OS)
//   source/bring (interpreter)
//
// =============================================================================

#include "builtin_registry.hpp"
#include "../lib/errors/error.hpp"
#include "../os/os.hpp"
#include "../shell/shell_runner.hpp"
#include "../interpreter/shell_state.hpp"
#include <filesystem>
#include <iostream>
#include <mutex>
#include <cctype>
#include <string>
#include <vector>
#include <unordered_map>
#include <cstdlib>
#include <cstdio>
#include <sstream>
#include <algorithm>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
extern char **environ;
#endif

namespace xell
{

    // Helper: capture shell command output (shared pattern)
    static inline std::string captureShellCmd(const std::string &cmd)
    {
        std::string result;
        FILE *fp = popen(cmd.c_str(), "r");
        if (!fp)
            return "";
        char buf[4096];
        while (fgets(buf, sizeof(buf), fp))
            result += buf;
        pclose(fp);
        // Trim trailing newline(s)
        while (!result.empty() && (result.back() == '\n' || result.back() == '\r'))
            result.pop_back();
        return result;
    }

#ifdef _WIN32
    // Windows variable names are case-insensitive ("Path"); list them in
    // upper case, as Python's os.environ does, so env_list()["PATH"] works
    // the same on every OS.
    inline std::string windowsEnvKey(std::string k)
    {
        for (char &c : k)
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return k;
    }
#endif

    inline void registerShellBuiltins(BuiltinTable &t, std::vector<std::string> &output, ShellState *shellState = nullptr)
    {
        // =================================================================
        //  Alias table & history buffer — backed by ShellState when provided
        // =================================================================
        auto localAliases = std::make_shared<std::unordered_map<std::string, std::string>>();
        auto localHistory = std::make_shared<std::vector<std::string>>();
        auto localMu = std::make_shared<std::mutex>();
        auto getAliases = [shellState, localAliases]() -> std::unordered_map<std::string, std::string> &
        {
            return shellState ? shellState->aliases : *localAliases;
        };
        auto getHistory = [shellState, localHistory]() -> std::vector<std::string> &
        {
            return shellState ? shellState->history : *localHistory;
        };
        auto getMu = [shellState, localMu]() -> std::mutex &
        {
            return shellState ? shellState->mu : *localMu;
        };

        // ---- error(msg...) — print to stderr --------------------------------
        t["error"] = [](std::vector<XObject> &args, int /*line*/) -> XObject
        {
            std::string msg;
            for (size_t i = 0; i < args.size(); ++i)
            {
                if (i > 0)
                    msg += " ";
                msg += args[i].toString();
            }
            std::cerr << msg << std::endl;
            return XObject::makeInt(0);
        };

        // ---- clear() — clear terminal screen --------------------------------
        t["clear"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw TypeError("clear() takes no arguments; to empty a collection use wipe(x)", line);
#ifdef _WIN32
            std::system("cls");
#else
            // ANSI escape: clear screen + move cursor to top-left
            std::cout << "\033[2J\033[H" << std::flush;
#endif
            return XObject::makeNone();
        };

        // ---- reset() — reset terminal state ---------------------------------
        t["reset"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("reset", 0, (int)args.size(), line);
#ifdef _WIN32
            std::system("cls");
#else
            // Full terminal reset
            std::cout << "\033c" << std::flush;
#endif
            return XObject::makeNone();
        };

        // ---- logout() — exit with code 0 ------------------------------------
        t["logout"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("logout", 0, (int)args.size(), line);
            throw ExitSignal{0};
        };

        // ---- alias(name, cmd) — define a shell alias ------------------------
        t["alias"] = [getAliases, getMu](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() == 0)
            {
                // List all aliases → return as map
                std::lock_guard<std::mutex> lock(getMu());
                auto &aliases = getAliases();
                XMap map;
                for (auto &[name, cmd] : aliases)
                    map.set(name, XObject::makeString(cmd));
                return XObject::makeMap(std::move(map));
            }
            if (args.size() == 2)
            {
                if (!args[0].isString())
                    throw TypeError("alias() name must be a string", line);
                if (!args[1].isString())
                    throw TypeError("alias() command must be a string", line);
                std::lock_guard<std::mutex> lock(getMu());
                getAliases()[args[0].asString()] = args[1].asString();
                return XObject::makeNone();
            }
            throw ArityError("alias", 2, (int)args.size(), line);
        };

        // ---- unalias(name) — remove an alias --------------------------------
        t["unalias"] = [getAliases, getMu](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("unalias", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("unalias() expects a string name", line);
            std::lock_guard<std::mutex> lock(getMu());
            auto &aliases = getAliases();
            auto it = aliases.find(args[0].asString());
            if (it == aliases.end())
                throw RuntimeError("unalias: no such alias: " + args[0].asString(), line);
            aliases.erase(it);
            return XObject::makeNone();
        };

        // ---- export_env(name, val) — set env var (exported to children) -----
        t["export_env"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("export_env", 2, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("export_env() name must be a string", line);
            if (!args[1].isString())
                throw TypeError("export_env() value must be a string", line);
            os::env_set(args[0].asString(), args[1].asString());
            return XObject::makeNone();
        };

        // ---- env_list() — list all environment variables → map --------------
        t["env_list"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("env_list", 0, (int)args.size(), line);
            XMap map;
#ifdef _WIN32
            char *env = GetEnvironmentStringsA();
            if (env)
            {
                for (char *p = env; *p; p += strlen(p) + 1)
                {
                    std::string entry(p);
                    size_t eq = entry.find('=');
                    if (eq != std::string::npos && eq > 0)
                        map.set(windowsEnvKey(entry.substr(0, eq)),
                                XObject::makeString(entry.substr(eq + 1)));
                }
                FreeEnvironmentStringsA(env);
            }
#else
            for (char **e = ::environ; *e; ++e)
            {
                std::string entry(*e);
                size_t eq = entry.find('=');
                if (eq != std::string::npos)
                {
                    map.set(entry.substr(0, eq),
                            XObject::makeString(entry.substr(eq + 1)));
                }
            }
#endif
            return XObject::makeMap(std::move(map));
        };

        // ---- printenv(name?) — get specific env var or all ------------------
        t["printenv"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() > 1)
                throw ArityError("printenv", 1, (int)args.size(), line);
            if (args.size() == 1)
            {
                if (!args[0].isString())
                    throw TypeError("printenv() expects a string name", line);
                const char *val = std::getenv(args[0].asString().c_str());
                if (!val)
                    return XObject::makeNone();
                return XObject::makeString(val);
            }
            // No args → return all as map
            XMap map;
#ifdef _WIN32
            char *env = GetEnvironmentStringsA();
            if (env)
            {
                for (char *p = env; *p; p += strlen(p) + 1)
                {
                    std::string entry(p);
                    size_t eq = entry.find('=');
                    if (eq != std::string::npos && eq > 0)
                        map.set(windowsEnvKey(entry.substr(0, eq)),
                                XObject::makeString(entry.substr(eq + 1)));
                }
                FreeEnvironmentStringsA(env);
            }
#else
            for (char **e = ::environ; *e; ++e)
            {
                std::string entry(*e);
                size_t eq = entry.find('=');
                if (eq != std::string::npos)
                    map.set(entry.substr(0, eq),
                            XObject::makeString(entry.substr(eq + 1)));
            }
#endif
            return XObject::makeMap(std::move(map));
        };

        // ---- set_env(name, val) — alias for export_env ----------------------
        t["set_env"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("set_env", 2, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("set_env() name must be a string", line);
            if (!args[1].isString())
                throw TypeError("set_env() value must be a string", line);
            os::env_set(args[0].asString(), args[1].asString());
            return XObject::makeNone();
        };

        // ---- which(cmd) — find executable path ------------------------------
        t["which"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("which", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("which() expects a string command name", line);
#ifdef _WIN32
            std::string result = captureShellCmd("where " + args[0].asString() + " 2>nul");
#else
            ProcessOptions popts;
            popts.captureStdout = true;
            popts.captureStderr = false;
            popts.stdinMode = "closed";
            std::string result;
            try
            {
                auto res = ShellRunner::run({"which", "--", args[0].asString()}, popts, line);
                if (res.exitCode == 0)
                {
                    result = res.stdoutStr;
                    while (!result.empty() && (result.back() == '\n' || result.back() == '\r'))
                        result.pop_back();
                }
            }
            catch (...)
            {
                return XObject::makeNone();
            }
#endif
            if (result.empty())
                return XObject::makeNone();
            return XObject::makeString(result);
        };

        // ---- whereis(cmd) — find binary, source, man page -------------------
        t["whereis"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("whereis", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("whereis() expects a string command name", line);
#ifdef _WIN32
            std::string result = captureShellCmd("where " + args[0].asString() + " 2>nul");
#else
            ProcessOptions popts;
            popts.captureStdout = true;
            popts.captureStderr = false;
            popts.stdinMode = "closed";
            std::string result;
            try
            {
                auto res = ShellRunner::run({"whereis", args[0].asString()}, popts, line);
                if (res.exitCode == 0)
                {
                    result = res.stdoutStr;
                    while (!result.empty() && (result.back() == '\n' || result.back() == '\r'))
                        result.pop_back();
                }
            }
            catch (...)
            {
                return XObject::makeNone();
            }
#endif
            if (result.empty())
                return XObject::makeNone();
            return XObject::makeString(result);
        };

        // ---- type_cmd(cmd) — describe command type (alias, builtin, etc.) ---
        t["type_cmd"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("type_cmd", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("type_cmd() expects a string command name", line);
#ifdef _WIN32
            // Windows: use where
            std::string result = captureShellCmd("where " + args[0].asString() + " 2>nul");
            if (result.empty())
                return XObject::makeString(args[0].asString() + ": not found");
            return XObject::makeString(args[0].asString() + " is " + result);
#else
            ProcessOptions popts;
            popts.captureStdout = true;
            popts.captureStderr = false;
            popts.stdinMode = "closed";
            std::string result;
            try
            {
                auto res = ShellRunner::run({"/bin/sh", "-c", "type -- \"$1\" 2>/dev/null", "sh", args[0].asString()}, popts, line);
                if (res.exitCode == 0)
                {
                    result = res.stdoutStr;
                    while (!result.empty() && (result.back() == '\n' || result.back() == '\r'))
                        result.pop_back();
                }
            }
            catch (...)
            {
            }
            if (result.empty())
                return XObject::makeString(args[0].asString() + ": not found");
            return XObject::makeString(result);
#endif
        };

        // ---- man(topic) — show manual page (returns text) -------------------
        t["man"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("man", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("man() expects a string topic", line);
#ifdef _WIN32
            // Windows: use help
            std::string result = captureShellCmd("help " + args[0].asString() + " 2>nul");
#else
            ProcessOptions popts;
            popts.captureStdout = true;
            popts.captureStderr = false;
            popts.stdinMode = "closed";
            std::string result;
            try
            {
                auto res = ShellRunner::run({"man", "--", args[0].asString()}, popts, line);
                if (res.exitCode == 0)
                {
                    // Strip backspace overstrikes (equivalent to `col -bx`)
                    result.reserve(res.stdoutStr.size());
                    for (char ch : res.stdoutStr)
                    {
                        if (ch == '\b')
                        {
                            if (!result.empty())
                                result.pop_back();
                        }
                        else
                        {
                            result.push_back(ch);
                        }
                    }
                    while (!result.empty() && (result.back() == '\n' || result.back() == '\r'))
                        result.pop_back();
                }
            }
            catch (...)
            {
            }
#endif
            if (result.empty())
                return XObject::makeString("No manual entry for " + args[0].asString());
            return XObject::makeString(result);
        };

        // ---- history() — return list of recorded commands -------------------
        t["history"] = [getHistory, getMu](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("history", 0, (int)args.size(), line);
            std::lock_guard<std::mutex> lock(getMu());
            const auto &hist = getHistory();
            std::vector<XObject> result;
            result.reserve(hist.size());
            for (size_t i = 0; i < hist.size(); ++i)
            {
                XMap entry;
                entry.set("index", XObject::makeInt((int64_t)(i + 1)));
                entry.set("command", XObject::makeString(hist[i]));
                result.push_back(XObject::makeMap(std::move(entry)));
            }
            return XObject::makeList(std::move(result));
        };

        // ---- history_add(cmd) — add entry to history (internal helper) ------
        t["history_add"] = [getHistory, getMu](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("history_add", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("history_add() expects a string", line);
            std::lock_guard<std::mutex> lock(getMu());
            getHistory().push_back(args[0].asString());
            return XObject::makeNone();
        };

        // ---- yes_cmd(text?) — return repeated text (not infinite; N lines) --
        t["yes_cmd"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() > 2)
                throw ArityError("yes_cmd", 1, (int)args.size(), line);
            std::string text = "y";
            int count = 100; // sensible default — not infinite
            if (args.size() >= 1)
            {
                if (!args[0].isString())
                    throw TypeError("yes_cmd() text must be a string", line);
                text = args[0].asString();
            }
            if (args.size() == 2)
            {
                if (!args[1].isInt())
                    throw TypeError("yes_cmd() count must be an integer", line);
                count = (int)args[1].asInt();
                if (count < 0)
                    count = 0;
            }
            std::string result;
            for (int i = 0; i < count; ++i)
            {
                if (i > 0)
                    result += "\n";
                result += text;
            }
            return XObject::makeString(result);
        };

        // ---- true_val() — return true ---------------------------------------
        t["true_val"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("true_val", 0, (int)args.size(), line);
            return XObject::makeBool(true);
        };

        // ---- false_val() — return false -------------------------------------
        t["false_val"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("false_val", 0, (int)args.size(), line);
            return XObject::makeBool(false);
        };

        // ---- source_file(path) — read and return file contents ---------------
        // Different from interpreter's `source`/`bring` which execute code.
        // This just reads the file as text (like bash's `source` for config files).
        t["source_file"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("source_file", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("source_file() expects a file path string", line);
            if (std::filesystem::is_directory(args[0].asString()))
                throw IOError("source_file(): path is a directory: " + args[0].asString(), line);
            std::ifstream file(args[0].asString());
            if (!file.is_open())
                throw FileNotFoundError(args[0].asString(), line);
            std::ostringstream ss;
            ss << file.rdbuf();
            return XObject::makeString(ss.str());
        };
    }

} // namespace xell
