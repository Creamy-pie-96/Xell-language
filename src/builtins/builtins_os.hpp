#pragma once

// =============================================================================
// OS builtins — filesystem, environment, and process built-in functions
// =============================================================================
//
// Maps Xell function names to xell::os:: C++ implementations.
// These give Xell scripts the power of bash/powershell for task automation.
//
// Filesystem:  mkdir, rmdir, cp, mv, exists, is_file, is_dir,
//              ls, read, write, append, file_size,
//              cwd, cd, abspath, basename, dirname, ext
//
// Environment: env_get, env_set, env_unset, env_has
//
// Process:     run, run_capture, pid
//
// =============================================================================

#include "builtin_registry.hpp"
#include "process_call.hpp"
#include "../os/os.hpp"
#include "../shell/shell_runner.hpp"
#include "../interpreter/shell_state.hpp"
#include <filesystem>
#include <fstream>
#ifndef _WIN32
#include <unistd.h>
#endif

namespace xell
{

    inline void registerOSBuiltins(BuiltinTable &t, ShellState &shellState)
    {
        // =================================================================
        // Filesystem builtins
        // =================================================================

        // ---- mkdir(path) ---------------------------------------------------
        t["mkdir"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("mkdir", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("mkdir() expects a string path", line);
            try
            {
                os::make_dir(args[0].asString());
            }
            catch (const XellError &)
            {
                throw; // re-throw Xell errors as-is
            }
            return XObject::makeNone();
        };

        // ---- rmdir(path) / rm(path) ----------------------------------------
        t["rm"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("rm", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("rm() expects a string path", line);
            try
            {
                os::remove_path(args[0].asString());
            }
            catch (const FileNotFoundError &)
            {
                throw FileNotFoundError(args[0].asString(), line);
            }
            catch (const XellError &)
            {
                throw;
            }
            return XObject::makeNone();
        };

        // ---- cp(src, dst) --------------------------------------------------
        t["cp"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("cp", 2, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isString())
                throw TypeError("cp() expects two string paths", line);
            try
            {
                os::copy_path(args[0].asString(), args[1].asString());
            }
            catch (const FileNotFoundError &)
            {
                throw FileNotFoundError(args[0].asString(), line);
            }
            catch (const XellError &)
            {
                throw;
            }
            return XObject::makeNone();
        };

        // ---- mv(src, dst) --------------------------------------------------
        t["mv"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("mv", 2, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isString())
                throw TypeError("mv() expects two string paths", line);
            try
            {
                os::move_path(args[0].asString(), args[1].asString());
            }
            catch (const FileNotFoundError &)
            {
                throw FileNotFoundError(args[0].asString(), line);
            }
            catch (const XellError &)
            {
                throw;
            }
            return XObject::makeNone();
        };

        // ---- exists(path) --------------------------------------------------
        t["exists"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("exists", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("exists() expects a string path", line);
            return XObject::makeBool(os::path_exists(args[0].asString()));
        };

        // ---- is_file(path) -------------------------------------------------
        t["is_file"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("is_file", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("is_file() expects a string path", line);
            return XObject::makeBool(os::is_file(args[0].asString()));
        };

        // ---- is_dir(path) --------------------------------------------------
        t["is_dir"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("is_dir", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("is_dir() expects a string path", line);
            return XObject::makeBool(os::is_dir(args[0].asString()));
        };

        // ---- ls(path) — returns list of child names -------------------------
        t["ls"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("ls", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("ls() expects a string path", line);
            try
            {
                auto entries = os::list_dir(args[0].asString());
                XList result;
                result.reserve(entries.size());
                for (auto &e : entries)
                    result.push_back(XObject::makeString(std::move(e)));
                return XObject::makeList(std::move(result));
            }
            catch (const FileNotFoundError &)
            {
                throw FileNotFoundError(args[0].asString(), line);
            }
            catch (const XellError &)
            {
                throw;
            }
        };

        // ---- read(path) — returns file contents as string -------------------
        t["read"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("read", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("read() expects a string path", line);
            try
            {
                return XObject::makeString(os::read_file(args[0].asString()));
            }
            catch (const FileNotFoundError &)
            {
                throw FileNotFoundError(args[0].asString(), line);
            }
            catch (const XellError &)
            {
                throw;
            }
        };

        // ---- write(path, content) -------------------------------------------
        t["write"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("write", 2, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("write() expects a string path as first arg", line);
            if (!args[1].isString())
                throw TypeError("write() expects a string content as second arg", line);
            try
            {
                os::write_file(args[0].asString(), args[1].asString());
            }
            catch (const XellError &)
            {
                throw;
            }
            return XObject::makeNone();
        };

        // ---- append(path, content) ------------------------------------------
        t["append"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("append", 2, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("append() expects a string path as first arg", line);
            if (!args[1].isString())
                throw TypeError("append() expects a string content as second arg", line);
            try
            {
                os::append_file(args[0].asString(), args[1].asString());
            }
            catch (const XellError &)
            {
                throw;
            }
            return XObject::makeNone();
        };

        // ---- file_size(path) — returns number of bytes ----------------------
        t["file_size"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("file_size", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("file_size() expects a string path", line);
            try
            {
                return XObject::makeInt(static_cast<int64_t>(os::file_size(args[0].asString())));
            }
            catch (const FileNotFoundError &)
            {
                throw FileNotFoundError(args[0].asString(), line);
            }
            catch (const XellError &)
            {
                throw;
            }
        };

        // ---- cwd() — returns current working directory ----------------------
        t["cwd"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("cwd", 0, (int)args.size(), line);
            return XObject::makeString(os::cwd());
        };

        // ---- pwd() — alias for cwd() (print working directory) --------------
        t["pwd"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("pwd", 0, (int)args.size(), line);
            return XObject::makeString(os::cwd());
        };

        // ---- cd(path) — change working directory ----------------------------
        t["cd"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("cd", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("cd() expects a string path", line);
            try
            {
                os::change_dir(args[0].asString());
            }
            catch (const FileNotFoundError &)
            {
                throw FileNotFoundError(args[0].asString(), line);
            }
            catch (const XellError &)
            {
                throw;
            }
            return XObject::makeNone();
        };

        // ---- abspath(path) — resolve to absolute ----------------------------
        t["abspath"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("abspath", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("abspath() expects a string path", line);
            return XObject::makeString(os::absolute_path(args[0].asString()));
        };

        // ---- basename(path) — filename component ----------------------------
        t["basename"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("basename", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("basename() expects a string path", line);
            return XObject::makeString(os::file_name(args[0].asString()));
        };

        // ---- dirname(path) — parent directory component ---------------------
        t["dirname"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("dirname", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("dirname() expects a string path", line);
            return XObject::makeString(os::parent_path(args[0].asString()));
        };

        // ---- ext(path) — file extension -------------------------------------
        t["ext"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("ext", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("ext() expects a string path", line);
            return XObject::makeString(os::extension(args[0].asString()));
        };

        // =================================================================
        // Environment builtins
        // =================================================================

        // ---- env_get(name) --------------------------------------------------
        t["env_get"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("env_get", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("env_get() expects a string name", line);
            return XObject::makeString(os::env_get(args[0].asString()));
        };

        // ---- env_set(name, value) -------------------------------------------
        t["env_set"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("env_set", 2, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isString())
                throw TypeError("env_set() expects two string arguments", line);
            os::env_set(args[0].asString(), args[1].asString());
            return XObject::makeNone();
        };

        // ---- env_unset(name) ------------------------------------------------
        t["env_unset"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("env_unset", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("env_unset() expects a string name", line);
            os::env_unset(args[0].asString());
            return XObject::makeNone();
        };

        // ---- env_has(name) --------------------------------------------------
        t["env_has"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("env_has", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("env_has() expects a string name", line);
            return XObject::makeBool(os::env_has(args[0].asString()));
        };

        // =================================================================
        // Process builtins
        // =================================================================

        // ---- run / run_capture: one implementation --------------------------
        // command: a string (run by a shell: shell:, default the OS shell) or a
        // list of strings (the program runs directly, no shell, no quoting).
        auto runCommand = [&shellState](std::vector<XObject> &args, int line, bool capture) -> XObject
        {
            const std::string who = capture ? "run_capture()" : "run()";
            if (args.size() != 1)
                throw ArityError(capture ? "run_capture" : "run", 1, (int)args.size(), line);

            ProcessCall call;
            call.opts.stdinMode = "inherit";
            call.opts.hasMaxOutputLimit = capture; // 16 MiB default for captures
            for (auto &kv : BuiltinKwargs::take(capture ? "run_capture" : "run",
                                                {"shell", "timeout", "cwd", "env", "max_output", "input", "check",
                                                 "stderr", "binary", "stdin"},
                                                line))
                call.apply(kv.first, kv.second, line, who);
            if (!capture && (call.binary || call.stderrMode == "capture"))
                throw ValueError("run() does not capture output; use run_capture() for binary: or stderr: \"capture\"",
                                 line);
            call.finishStreams(capture, capture ? "capture" : "inherit");

            ProcessExecutionResult r;
            std::string label;
            if (args[0].isList())
            {
                if (!call.shell.empty())
                    throw ValueError(who + ": shell: cannot be used with an argument list (a list runs without a shell)",
                                     line);
                std::vector<std::string> argv;
                {
                    auto lk = args[0].lock();
                    for (const auto &item : args[0].asList())
                    {
                        if (!item.isString())
                            throw TypeError(who + ": every element of the argument list must be a string", line);
                        argv.push_back(item.asString());
                    }
                }
                if (argv.empty())
                    throw ValueError(who + ": the argument list cannot be empty", line);
                label = argv[0];
                r = ShellRunner::run(argv, call.opts, line);
            }
            else if (args[0].isString())
            {
                label = shellState.expandAlias(args[0].asString());
                r = runShellScript(resolveShell(call.shell, line), label, call.opts, line);
            }
            else
                throw TypeError(who + " expects a command string or a list of arguments", line);

            call.raiseIfFailed(r, who, line);
            shellState.lastExitCode = r.exitCode;
            if (shellState.exitOnError && r.exitCode != 0)
                throw CommandFailedError(label, r.exitCode, line);
            if (!capture)
                return XObject::makeInt(static_cast<int64_t>(r.exitCode));
            XMap m;
            m.set("exit_code", XObject::makeInt(static_cast<int64_t>(r.exitCode)));
            m.set("stdout", call.value(r.stdoutStr));
            m.set("stderr", call.value(r.stderrStr));
            m.set("signal", XObject::makeInt(static_cast<int64_t>(r.signalNum)));
            return XObject::makeMap(std::move(m));
        };

        // ---- run(command) — returns exit code --------------------------------
        t["run"] = [runCommand](std::vector<XObject> &args, int line) -> XObject
        {
            return runCommand(args, line, false);
        };

        // ---- run_capture(command) — returns map {exit_code, stdout, stderr} --
        t["run_capture"] = [runCommand](std::vector<XObject> &args, int line) -> XObject
        {
            return runCommand(args, line, true);
        };

        // ---- pid() — returns current process ID -----------------------------
        t["pid"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("pid", 0, (int)args.size(), line);
            return XObject::makeInt(static_cast<int64_t>(os::get_pid()));
        };

        // =================================================================
        // Shell control builtins
        // =================================================================

        // ---- set_e() — enable exit-on-error mode (like bash set -e) --------
        t["set_e"] = [&shellState](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("set_e", 0, (int)args.size(), line);
            shellState.exitOnError = true;
            return XObject::makeNone();
        };

        // ---- unset_e() — disable exit-on-error mode -------------------------
        t["unset_e"] = [&shellState](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("unset_e", 0, (int)args.size(), line);
            shellState.exitOnError = false;
            return XObject::makeNone();
        };

        // ---- exit_code() — returns the last command's exit code -------------
        t["exit_code"] = [&shellState](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("exit_code", 0, (int)args.size(), line);
            return XObject::makeInt(static_cast<int64_t>(shellState.lastExitCode));
        };

        // ---- read_bytes(path) — read binary file as bytes -------------------
        t["read_bytes"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("read_bytes", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("read_bytes() expects a string path", line);
            std::filesystem::path p(args[0].asString());
            std::error_code ec;
            if (!std::filesystem::exists(p, ec))
                throw FileNotFoundError(args[0].asString(), line);
            if (std::filesystem::is_directory(p, ec))
                throw IOError("read_bytes(): path is a directory: " + args[0].asString(), line);
            std::ifstream ifs(p, std::ios::binary);
            if (!ifs)
                throw IOError("read_bytes() cannot open: " + args[0].asString(), line);
            std::vector<uint8_t> data;
            char buf[8192];
            while (ifs.read(buf, sizeof(buf)) || ifs.gcount() > 0)
            {
                auto n = static_cast<size_t>(ifs.gcount());
                data.insert(data.end(), reinterpret_cast<const uint8_t *>(buf), reinterpret_cast<const uint8_t *>(buf) + n);
                if (!ifs)
                    break;
            }
            if (ifs.bad())
                throw IOError("read_bytes() failed reading: " + args[0].asString(), line);
            return XObject::makeBytes(std::move(data));
        };

        // ---- write_bytes(path, bytes) — write bytes to binary file ----------
        t["write_bytes"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("write_bytes", 2, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("write_bytes() expects a string path as first argument", line);
            if (!args[1].isBytes())
                throw TypeError("write_bytes() expects bytes as second argument", line);
            std::ofstream ofs(args[0].asString(), std::ios::binary | std::ios::trunc);
            if (!ofs)
                throw IOError("write_bytes() cannot open: " + args[0].asString(), line);
            const auto &data = args[1].asBytes().data;
            if (!data.empty())
                ofs.write(reinterpret_cast<const char *>(data.data()), static_cast<std::streamsize>(data.size()));
            ofs.flush();
            if (!ofs)
                throw IOError("write_bytes() failed writing: " + args[0].asString(), line);
            return XObject::makeNone();
        };

        // ---- mktemp([prefix]) — create unique temporary file and return path -
        t["mktemp"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() > 1)
                throw ArityError("mktemp", 1, (int)args.size(), line);
            std::string prefix = "xell_";
            if (args.size() == 1)
            {
                if (!args[0].isString())
                    throw TypeError("mktemp() prefix must be a string", line);
                prefix = args[0].asString();
                if (prefix.find('/') != std::string::npos ||
                    prefix.find('\\') != std::string::npos ||
                    prefix.find("..") != std::string::npos ||
                    prefix.find('\0') != std::string::npos)
                    throw ValueError("mktemp() prefix must be a filename prefix without path separators", line);
            }
            std::filesystem::path dir = std::filesystem::temp_directory_path();
#ifdef _WIN32
            for (int attempt = 0; attempt < 64; ++attempt)
            {
                auto candidate = dir / (prefix + std::to_string(std::rand()) + "_" + std::to_string(attempt));
                if (!std::filesystem::exists(candidate))
                {
                    std::ofstream ofs(candidate, std::ios::binary);
                    if (ofs)
                        return XObject::makeString(candidate.generic_string());
                }
            }
            throw IOError("mktemp() failed to create temporary file", line);
#else
            std::string tmpl = (dir / (prefix + "XXXXXX")).string();
            std::vector<char> buf(tmpl.begin(), tmpl.end());
            buf.push_back('\0');
            int fd = ::mkstemp(buf.data());
            if (fd < 0)
                throw IOError("mktemp() failed to create temporary file", line);
            ::close(fd);
            return XObject::makeString(std::string(buf.data()));
#endif
        };

        // ---- run_argv(list) — run command without shell, return {exit_code, stdout, stderr}
        t["run_argv"] = [&shellState](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("run_argv", 1, (int)args.size(), line);
            if (!args[0].isList())
                throw TypeError("run_argv() expects a list of string arguments", line);
            std::vector<std::string> argv;
            {
                auto lk = args[0].lock();
                const auto &lst = args[0].asList();
                if (lst.empty())
                    throw ValueError("run_argv() argument list cannot be empty", line);
                argv.reserve(lst.size());
                for (const auto &item : lst)
                {
                    if (!item.isString())
                        throw TypeError("run_argv() all elements must be strings", line);
                    argv.push_back(item.asString());
                }
            }
            ProcessOptions popts;
            popts.captureStdout = true;
            popts.captureStderr = true;
            popts.stdinMode = "closed";
            auto res = ShellRunner::run(argv, popts, line);
            shellState.lastExitCode = res.exitCode;
            XMap m;
            m.set("exit_code", XObject::makeInt(static_cast<int64_t>(res.exitCode)));
            m.set("stdout", XObject::makeString(std::move(res.stdoutStr)));
            m.set("stderr", XObject::makeString(std::move(res.stderrStr)));
            if (shellState.exitOnError && res.exitCode != 0)
                throw CommandFailedError(argv[0], res.exitCode, line);
            return XObject::makeMap(std::move(m));
        };

        // ---- run_in_dir(cmd, dir) — run shell command in specified directory
        t["run_in_dir"] = [&shellState](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("run_in_dir", 2, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isString())
                throw TypeError("run_in_dir() expects (cmd: string, dir: string)", line);
            std::error_code ec;
            if (!std::filesystem::is_directory(args[1].asString(), ec))
                throw IOError("run_in_dir(): not a directory: " + args[1].asString(), line);
            std::string cmd = shellState.expandAlias(args[0].asString());
            ProcessOptions popts;
            popts.cwd = args[1].asString();
            popts.stdinMode = "inherit";
            popts.captureStdout = false;
            popts.captureStderr = false;
            auto res = runShellScript(resolveShell("", line), cmd, popts, line);
            shellState.lastExitCode = res.exitCode;
            if (shellState.exitOnError && res.exitCode != 0)
                throw CommandFailedError(cmd, res.exitCode, line);
            return XObject::makeInt(static_cast<int64_t>(res.exitCode));
        };
    }

} // namespace xell
