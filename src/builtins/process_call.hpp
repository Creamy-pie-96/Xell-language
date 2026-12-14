#pragma once

// =============================================================================
// process_call.hpp — Options and results shared by run(), run_capture(),
// $cmd and shell{} blocks
// =============================================================================
// Every way Xell starts a process goes through ShellRunner (the one engine)
// and resolveShell() (the one shell table). This header holds what they share
// on the language side, so an option means the same thing everywhere:
//
//   shell:      shell name or path ("bash", "pwsh", "cmd", "python", ...);
//               default: $XELL_SHELL, else /bin/sh (Unix) / cmd.exe (Windows)
//   timeout:    seconds (number); the whole process tree is killed after it
//   cwd:        working directory
//   env:        map of extra environment variables (not XELL_*)
//   max_output: byte cap for captured output (default 16 MiB)
//   input:      string/bytes written to stdin, which is then closed
//   check:      raise ShellProcessError on a non-zero exit
//   stderr:     "capture" | "merge" (into stdout) | "inherit" | "null"
//   binary:     return captured output as bytes (no UTF-8 decoding)
//   stdin:      "closed" | "inherit" (when no input: is given)
// =============================================================================

#include "../interpreter/xobject.hpp"
#include "../lib/errors/error.hpp"
#include "../shell/shell_resolver.hpp"

#include <filesystem>
#include <string>

namespace xell
{
    struct ProcessCall
    {
        ProcessOptions opts;
        std::string shell;           // "" = default shell
        bool check = false;
        bool binary = false;
        std::string stderrMode;      // "" = the caller's default
        double timeoutSeconds = 0.0; // copied into opts; kept for messages

        /// Applies one `name: value` option. Returns false for an unknown name.
        bool apply(const std::string &name, const XObject &val, int line, const std::string &who)
        {
            if (name == "shell")
            {
                if (!val.isString())
                    throw TypeError(who + ": shell must be a string (a shell name or path)", line);
                shell = val.asString();
            }
            else if (name == "timeout")
            {
                if (!val.isInt() && !val.isFloat())
                    throw TypeError(who + ": timeout must be a number of seconds", line);
                timeoutSeconds = val.asNumber();
                if (timeoutSeconds < 0.0)
                    throw ValueError(who + ": timeout must be non-negative", line);
                opts.timeoutSeconds = timeoutSeconds;
            }
            else if (name == "max_output")
            {
                if (!val.isInt())
                    throw TypeError(who + ": max_output must be an integer (bytes)", line);
                if (val.asInt() < 0)
                    throw ValueError(who + ": max_output must be non-negative", line);
                opts.hasMaxOutputLimit = true;
                opts.maxOutputBytes = static_cast<size_t>(val.asInt());
            }
            else if (name == "cwd")
            {
                if (!val.isString())
                    throw TypeError(who + ": cwd must be a string", line);
                std::error_code ec;
                if (!std::filesystem::is_directory(val.asString(), ec))
                    throw ProcessError("cwd directory does not exist: " + val.asString(), line);
                opts.cwd = val.asString();
            }
            else if (name == "env")
            {
                if (!val.isMap())
                    throw TypeError(who + ": env must be a map", line);
                for (auto it = val.asMap().begin(); it.valid(); it.next())
                {
                    std::string k = it.key().isString() ? it.key().asString() : it.key().toString();
                    if (k.rfind("XELL_", 0) == 0)
                        throw ValueError("User env cannot define variables starting with 'XELL_'", line);
                    opts.env[k] = it.value().isString() ? it.value().asString() : it.value().toString();
                }
            }
            else if (name == "input")
            {
                if (val.isString())
                    opts.input = val.asString();
                else if (val.isBytes())
                    opts.input.assign(val.asBytes().data.begin(), val.asBytes().data.end());
                else
                    throw TypeError(who + ": input must be a string or bytes", line);
                opts.hasInput = true;
            }
            else if (name == "check")
            {
                if (!val.isBool())
                    throw TypeError(who + ": check must be a boolean", line);
                check = val.asBool();
            }
            else if (name == "stderr")
            {
                if (!val.isString())
                    throw TypeError(who + ": stderr must be \"capture\", \"merge\", \"inherit\" or \"null\"", line);
                std::string m = val.asString();
                if (m != "capture" && m != "merge" && m != "inherit" && m != "null")
                    throw ValueError(who + ": stderr must be \"capture\", \"merge\", \"inherit\" or \"null\", got '" + m + "'",
                                     line);
                stderrMode = m;
            }
            else if (name == "binary")
            {
                if (!val.isBool())
                    throw TypeError(who + ": binary must be a boolean", line);
                binary = val.asBool();
                opts.rawOutput = binary;
            }
            else if (name == "stdin")
            {
                if (!val.isString() || (val.asString() != "closed" && val.asString() != "inherit"))
                    throw ValueError(who + ": stdin must be \"closed\" or \"inherit\"", line);
                opts.stdinMode = val.asString();
            }
            else
                return false;
            return true;
        }

        /// Sets the stdout/stderr plumbing. `captureOut`: stdout is captured.
        void finishStreams(bool captureOut, const std::string &defaultStderr)
        {
            std::string m = stderrMode.empty() ? defaultStderr : stderrMode;
            opts.captureStdout = captureOut;
            opts.captureStderr = m == "capture";
            opts.mergeStderr = m == "merge";
            opts.discardStderr = m == "null";
        }

        /// Captured text as a Xell value: a string, or bytes when binary.
        XObject value(const std::string &data) const
        {
            return binary ? XObject::makeBytes(data) : XObject::makeString(data);
        }

        /// Raises the error for a timed-out, over-limit, or (with check:)
        /// failed run. `label` names the thing that ran ("run()", "Shell block").
        void raiseIfFailed(const ProcessExecutionResult &r, const std::string &label, int line,
                           int shellLine = -1) const
        {
            if (r.timedOut)
                throw ShellTimeoutError(label + " timed out after " + formatSeconds(timeoutSeconds) + "s", line,
                                        r.stdoutStr, r.stderrStr);
            if (r.outputLimitExceeded)
                throw ShellOutputLimitError(label + " output limit exceeded (" + std::to_string(opts.maxOutputBytes) +
                                                " bytes)",
                                            line, r.stdoutStr, r.stderrStr);
            if (!check || r.exitCode == 0)
                return;
            std::string reason = r.signalNum > 0 ? label + " killed by signal " + std::to_string(r.signalNum)
                                                 : label + " failed with exit code " + std::to_string(r.exitCode);
            if (shellLine > 0)
                reason += " (shell line " + std::to_string(shellLine) + ")";
            std::string firstErr = r.stderrStr.substr(0, r.stderrStr.find('\n'));
            size_t a = firstErr.find_first_not_of(" \t\r\n"), b = firstErr.find_last_not_of(" \t\r\n");
            if (!binary && a != std::string::npos)
                reason += ": " + firstErr.substr(a, b - a + 1);
            throw ShellProcessError(reason, line, r.stdoutStr, r.stderrStr, r.exitCode, r.signalNum, shellLine);
        }

        static std::string formatSeconds(double s)
        {
            std::string t = std::to_string(s);
            t.erase(t.find_last_not_of('0') + 1);
            if (!t.empty() && t.back() == '.')
                t.pop_back();
            return t;
        }
    };
} // namespace xell
