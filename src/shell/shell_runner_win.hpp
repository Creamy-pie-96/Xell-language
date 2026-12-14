#pragma once

// =============================================================================
// shell_runner_win.hpp — Windows implementation of ShellRunner::run.
//
// Same contract as the POSIX version in shell_runner.hpp:
//   * argv[0] resolved through PATH (+ PATHEXT); .bat/.cmd go through cmd.exe
//   * "/bin/sh" or "sh" means the POSIX shell (Git for Windows sh/bash), so
//     command strings mean the same thing on every OS
//   * stdin "closed" (NUL) or "inherit"; stdout/stderr captured or inherited
//   * timeout and output limit kill the whole process tree (job object) and
//     report it like SIGTERM does on POSIX (signalNum 15, exit code 143)
//   * error messages match the POSIX strerror() wording
// Included only from shell_runner.hpp.
// =============================================================================

namespace xell
{
    namespace winproc
    {
        inline std::wstring widen(const std::string &s)
        {
            if (s.empty())
                return {};
            int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
            std::wstring w(n, L'\0');
            MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
            return w;
        }

        inline std::string narrow(const std::wstring &w)
        {
            if (w.empty())
                return {};
            int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
            std::string s(n, '\0');
            WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
            return s;
        }

        inline std::string lower(std::string s)
        {
            for (auto &c : s)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }

        // CommandLineToArgvW / MSVC CRT quoting rules.
        inline std::string quoteArg(const std::string &a)
        {
            if (!a.empty() && a.find_first_of(" \t\n\v\"") == std::string::npos)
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

        // strerror()-style text for the common CreateProcess failures, so
        // messages read the same as on POSIX.
        inline std::string errorText(DWORD err)
        {
            switch (err)
            {
            case ERROR_FILE_NOT_FOUND:
            case ERROR_PATH_NOT_FOUND:
            case ERROR_INVALID_NAME:
                return "No such file or directory";
            case ERROR_ACCESS_DENIED:
                return "Permission denied";
            case ERROR_BAD_EXE_FORMAT:
                return "Exec format error";
            default:
                break;
            }
            wchar_t *msg = nullptr;
            FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                           nullptr, err, 0, reinterpret_cast<LPWSTR>(&msg), 0, nullptr);
            std::string text = msg ? narrow(msg) : ("error " + std::to_string(err));
            if (msg)
                LocalFree(msg);
            while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == '.'))
                text.pop_back();
            return text;
        }

        inline bool isFile(const std::string &p)
        {
            DWORD a = GetFileAttributesW(widen(p).c_str());
            return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
        }

        // Resolve a program name the way a shell would: as-is when it has a
        // directory part, else through PATH; try PATHEXT when no extension.
        inline std::string resolveProgram(const std::string &name, const std::string &pathVar)
        {
            std::string pathext = "";
            if (const char *pe = std::getenv("PATHEXT"))
                pathext = pe;
            if (pathext.empty())
                pathext = ".COM;.EXE;.BAT;.CMD";
            std::vector<std::string> exts{""};
            bool hasExt = std::filesystem::path(name).has_extension();
            if (!hasExt)
            {
                exts.clear();
                size_t pos = 0;
                while (pos <= pathext.size())
                {
                    size_t sep = pathext.find(';', pos);
                    if (sep == std::string::npos)
                        sep = pathext.size();
                    if (sep > pos)
                        exts.push_back(pathext.substr(pos, sep - pos));
                    pos = sep + 1;
                }
                exts.push_back(""); // extensionless files last
            }
            auto tryBase = [&](const std::string &base) -> std::string
            {
                for (auto &e : exts)
                    if (isFile(base + e))
                        return base + e;
                return {};
            };
            if (name.find_first_of("/\\:") != std::string::npos)
            {
                std::string r = tryBase(name);
                return r.empty() ? name : r;
            }
            size_t pos = 0;
            while (pos <= pathVar.size())
            {
                size_t sep = pathVar.find(';', pos);
                if (sep == std::string::npos)
                    sep = pathVar.size();
                std::string dir = pathVar.substr(pos, sep - pos);
                if (!dir.empty())
                {
                    if (dir.size() >= 2 && dir.front() == '"' && dir.back() == '"')
                        dir = dir.substr(1, dir.size() - 2);
                    std::string r = tryBase(dir + "\\" + name);
                    if (!r.empty())
                        return r;
                }
                pos = sep + 1;
            }
            return {};
        }
        /// The command line for CreateProcess: MSVC quoting rules, except
        /// for cmd.exe, which takes everything after /c verbatim inside one
        /// pair of quotes (its own parser; backslash escapes would change it).
        inline std::string commandLine(const std::string &exe, const std::vector<std::string> &argv)
        {
            std::string cmdline = quoteArg(exe);
            bool isCmd = lower(std::filesystem::path(exe).filename().string()) == "cmd.exe";
            size_t i = 1;
            if (isCmd)
            {
                bool hasC = false;
                for (size_t k = 1; k < argv.size(); ++k)
                    hasC = hasC || lower(argv[k]) == "/c" || lower(argv[k]) == "/k";
                if (hasC)
                {
                    for (; i < argv.size(); ++i)
                    {
                        cmdline += " " + argv[i];
                        if (lower(argv[i]) == "/c" || lower(argv[i]) == "/k")
                        {
                            ++i;
                            break;
                        }
                    }
                    std::string rest;
                    for (; i < argv.size(); ++i)
                        rest += (rest.empty() ? "" : " ") + argv[i];
                    return cmdline + " \"" + rest + "\"";
                }
            }
            for (; i < argv.size(); ++i)
                cmdline += " " + quoteArg(argv[i]);
            return cmdline;
        }
    } // namespace winproc

    // True if the file starts with "#!" (a script, not an executable image).
    inline bool isShebangScript(const std::string &path)
    {
        FILE *f = _wfopen(winproc::widen(path).c_str(), L"rb");
        if (!f)
            return false;
        char head[2] = {};
        size_t n = fread(head, 1, 2, f);
        fclose(f);
        return n == 2 && head[0] == '#' && head[1] == '!';
    }

    // The POSIX shell used for command strings ("sh -c ..."): XELL_POSIX_SHELL,
    // else sh/bash from Git for Windows (on PATH or next to git.exe). Never the
    // System32 bash.exe, which launches WSL instead of running a script here.
    inline std::string findPosixShell()
    {
        static std::string cached = []() -> std::string
        {
            if (const char *e = std::getenv("XELL_POSIX_SHELL"))
                if (*e && winproc::isFile(e))
                    return e;
            std::string path = std::getenv("PATH") ? std::getenv("PATH") : "";
            for (const char *n : {"sh.exe", "bash.exe"})
            {
                std::string r = winproc::resolveProgram(n, path);
                if (!r.empty() && winproc::lower(r).find("\\windows\\system32\\") == std::string::npos)
                    return r;
            }
            std::vector<std::string> roots;
            std::string git = winproc::resolveProgram("git.exe", path);
            if (!git.empty())
            {
                std::filesystem::path g(git);
                roots.push_back(g.parent_path().parent_path().string()); // <root>\cmd\git.exe
                roots.push_back(g.parent_path().parent_path().parent_path().string()); // <root>\mingw64\bin
            }
            for (const char *v : {"ProgramFiles", "ProgramW6432", "ProgramFiles(x86)", "LOCALAPPDATA"})
                if (const char *pf = std::getenv(v))
                {
                    roots.push_back(std::string(pf) + "\\Git");
                    roots.push_back(std::string(pf) + "\\Programs\\Git");
                }
            for (auto &r : roots)
                for (const char *rel : {"\\bin\\sh.exe", "\\usr\\bin\\sh.exe", "\\bin\\bash.exe"})
                    if (winproc::isFile(r + rel))
                        return r + rel;
            return {};
        }();
        return cached;
    }

    // Git for Windows' tool folder (<root>\usr\bin: gzip, xz, unzip, ...).
    // The POSIX shell puts it on its own PATH, so direct program calls fall
    // back to it too: both ways find the same tools. "" if unknown.
    inline std::string posixToolDir()
    {
        static std::string cached = []() -> std::string
        {
            std::string sh = findPosixShell();
            if (sh.empty())
                return {};
            std::filesystem::path dir = std::filesystem::path(sh).parent_path();
            std::string leaf = winproc::lower(dir.filename().string());
            std::filesystem::path root = dir.parent_path();
            if (leaf == "bin" && winproc::lower(root.filename().string()) == "usr")
                root = root.parent_path();
            std::filesystem::path usrBin = root / "usr" / "bin";
            std::error_code ec;
            return std::filesystem::is_directory(usrBin, ec) ? usrBin.string() : std::string();
        }();
        return cached;
    }

    class ShellRunner
    {
    public:
        static ProcessExecutionResult run(const std::vector<std::string> &argvIn,
                                          const ProcessOptions &opts,
                                          int line = 0)
        {
            using namespace winproc;
            if (argvIn.empty())
                throw ProcessError("Cannot execute empty command", line);

            if (!opts.cwd.empty())
            {
                DWORD a = GetFileAttributesW(widen(opts.cwd).c_str());
                if (a == INVALID_FILE_ATTRIBUTES)
                    throw ProcessError("cwd directory does not exist: " + opts.cwd, line);
            }

            std::vector<std::string> argv = argvIn;

            // ---- environment: current env + overrides (names case-insensitive)
            std::vector<std::pair<std::string, std::string>> env;
            if (wchar_t *block = GetEnvironmentStringsW())
            {
                for (wchar_t *p = block; *p; p += wcslen(p) + 1)
                {
                    std::string entry = narrow(p);
                    size_t eq = entry.find('=', 1); // "=C:=C:\..." entries start with '='
                    if (eq != std::string::npos)
                        env.emplace_back(entry.substr(0, eq), entry.substr(eq + 1));
                }
                FreeEnvironmentStringsW(block);
            }
            for (const auto &kv : opts.env)
            {
                bool replaced = false;
                for (auto &e : env)
                    if (lower(e.first) == lower(kv.first))
                    {
                        e.second = kv.second;
                        replaced = true;
                    }
                if (!replaced)
                    env.emplace_back(kv.first, kv.second);
            }
            std::sort(env.begin(), env.end(), [](const auto &a, const auto &b)
                      { return lower(a.first) < lower(b.first); });
            std::string pathVar;
            for (auto &e : env)
                if (lower(e.first) == "path")
                    pathVar = e.second;

            // ---- program
            std::string prog = argv[0];
            std::string progLower = lower(prog);
            if (progLower == "/bin/sh" || progLower == "sh" || progLower == "/bin/bash" || progLower == "/usr/bin/env")
            {
                if (progLower == "/usr/bin/env")
                {
                    argv.erase(argv.begin()); // "env prog args" -> "prog args"
                    if (argv.empty())
                        throw ProcessError("Cannot execute empty command", line);
                    return run(argv, opts, line);
                }
                std::string sh = findPosixShell();
                if (sh.empty())
                    throw ProcessError("Failed to execute '" + argv[0] +
                                           "': no POSIX shell found (install Git for Windows or set XELL_POSIX_SHELL)",
                                       line);
                prog = sh;
            }
            std::string exe = resolveProgram(prog, pathVar);
            if (exe.empty() && !posixToolDir().empty())
                exe = resolveProgram(prog, posixToolDir());
            if (exe.empty())
                throw ProcessError("Failed to execute '" + argv[0] + "': No such file or directory", line);

            // Programs from the POSIX shell's folder (Git's usr\bin) use the
            // MSYS exit-status convention for signals.
            bool msysProgram = false;
            {
                std::string sh = findPosixShell();
                std::string dir = lower(std::filesystem::path(exe).parent_path().string());
                if (!sh.empty())
                    msysProgram = dir == lower(std::filesystem::path(sh).parent_path().string()) ||
                                  (!posixToolDir().empty() && dir == lower(posixToolDir()));
            }

            std::string cmdline;
            std::string ext = lower(std::filesystem::path(exe).extension().string());
            if (ext == ".bat" || ext == ".cmd")
            {
                // Batch files run through cmd.exe, which re-parses the line.
                std::string inner = quoteArg(exe);
                for (size_t i = 1; i < argv.size(); ++i)
                    inner += " " + quoteArg(argv[i]);
                const char *comspec = std::getenv("COMSPEC");
                std::string cmdExe = comspec && *comspec ? comspec : "cmd.exe";
                cmdline = quoteArg(cmdExe) + " /d /s /c \"" + inner + "\"";
                exe = cmdExe;
            }
            else if (ext != ".exe" && ext != ".com" && isShebangScript(exe) && !findPosixShell().empty())
            {
                // "#!" scripts (gunzip, zgrep, ... in Git's usr\bin) can't be
                // started by CreateProcess: run them with the POSIX shell,
                // as exec() would on POSIX.
                std::string sh = findPosixShell();
                cmdline = quoteArg(sh) + " " + quoteArg(exe);
                for (size_t i = 1; i < argv.size(); ++i)
                    cmdline += " " + quoteArg(argv[i]);
                exe = sh;
                msysProgram = true;
            }
            else
                cmdline = commandLine(exe, argv);

            // ---- std handles
            SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
            HANDLE inRead = INVALID_HANDLE_VALUE, inWrite = nullptr;
            HANDLE outRead = nullptr, outWrite = nullptr, errRead = nullptr, errWrite = nullptr;
            const bool wantOut = opts.captureStdout;
            const bool wantErr = opts.captureStderr && !opts.mergeStderr;
            std::vector<HANDLE> toClose;
            auto cleanup = [&]()
            {
                for (HANDLE h : toClose)
                    if (h && h != INVALID_HANDLE_VALUE)
                        CloseHandle(h);
                toClose.clear();
            };

            auto nullHandle = [&]() -> HANDLE
            {
                HANDLE h = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                                       OPEN_EXISTING, 0, nullptr);
                toClose.push_back(h);
                return h == INVALID_HANDLE_VALUE ? nullptr : h;
            };

            if (opts.hasInput)
            {
                if (!CreatePipe(&inRead, &inWrite, &sa, 0))
                {
                    cleanup();
                    throw ProcessError("Failed to create stdin pipe: " + errorText(GetLastError()), line);
                }
                SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);
                toClose.push_back(inRead);
            }
            else if (opts.stdinMode == "closed")
            {
                inRead = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
                toClose.push_back(inRead);
            }
            else
            {
                HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
                if (h && h != INVALID_HANDLE_VALUE &&
                    DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &inRead, 0, TRUE, DUPLICATE_SAME_ACCESS))
                    toClose.push_back(inRead);
                else
                    inRead = nullptr;
            }

            auto inheritStd = [&](DWORD which) -> HANDLE
            {
                HANDLE h = GetStdHandle(which), dup = nullptr;
                if (h && h != INVALID_HANDLE_VALUE &&
                    DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &dup, 0, TRUE, DUPLICATE_SAME_ACCESS))
                {
                    toClose.push_back(dup);
                    return dup;
                }
                return nullptr;
            };

            if (wantOut)
            {
                if (!CreatePipe(&outRead, &outWrite, &sa, 0))
                {
                    if (inWrite)
                        CloseHandle(inWrite);
                    cleanup();
                    throw ProcessError("Failed to create stdout pipe: " + errorText(GetLastError()), line);
                }
                SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
                toClose.push_back(outWrite);
            }
            else
                outWrite = opts.discardStdout ? nullHandle() : inheritStd(STD_OUTPUT_HANDLE);

            if (wantErr)
            {
                if (!CreatePipe(&errRead, &errWrite, &sa, 0))
                {
                    if (outRead)
                        CloseHandle(outRead);
                    if (inWrite)
                        CloseHandle(inWrite);
                    cleanup();
                    throw ProcessError("Failed to create stderr pipe: " + errorText(GetLastError()), line);
                }
                SetHandleInformation(errRead, HANDLE_FLAG_INHERIT, 0);
                toClose.push_back(errWrite);
            }
            else if (opts.mergeStderr)
                errWrite = outWrite; // 2>&1
            else
                errWrite = opts.discardStderr ? nullHandle() : inheritStd(STD_ERROR_HANDLE);

            // Only these handles are inherited.
            std::vector<HANDLE> inherit;
            for (HANDLE h : {inRead, outWrite, errWrite})
                if (h && h != INVALID_HANDLE_VALUE && std::find(inherit.begin(), inherit.end(), h) == inherit.end())
                    inherit.push_back(h);
            SIZE_T attrSize = 0;
            InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
            std::vector<unsigned char> attrBuf(attrSize);
            auto attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
            bool haveAttrs = InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize) &&
                             (inherit.empty() ||
                              UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit.data(),
                                                        inherit.size() * sizeof(HANDLE), nullptr, nullptr));

            STARTUPINFOEXW si{};
            si.StartupInfo.cb = sizeof(si);
            si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
            si.StartupInfo.hStdInput = inRead == INVALID_HANDLE_VALUE ? nullptr : inRead;
            si.StartupInfo.hStdOutput = outWrite;
            si.StartupInfo.hStdError = errWrite;
            if (haveAttrs)
                si.lpAttributeList = attrs;

            std::wstring envBlock;
            for (auto &e : env)
            {
                envBlock += widen(e.first + "=" + e.second);
                envBlock.push_back(L'\0');
            }
            envBlock.push_back(L'\0');

            std::wstring wcmd = widen(cmdline);
            std::wstring wexe = widen(exe);
            std::wstring wcwd = widen(opts.cwd);

            HANDLE job = CreateJobObjectW(nullptr, nullptr);
            PROCESS_INFORMATION pi{};
            DWORD flags = CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED | (haveAttrs ? EXTENDED_STARTUPINFO_PRESENT : 0);
            BOOL ok = CreateProcessW(wexe.c_str(), &wcmd[0], nullptr, nullptr, !inherit.empty(), flags,
                                     &envBlock[0], wcwd.empty() ? nullptr : wcwd.c_str(),
                                     &si.StartupInfo, &pi);
            DWORD createErr = ok ? 0 : GetLastError();
            if (haveAttrs)
                DeleteProcThreadAttributeList(attrs);
            cleanup(); // child has its copies now
            if (!ok)
            {
                if (inWrite)
                    CloseHandle(inWrite);
                if (outRead)
                    CloseHandle(outRead);
                if (errRead)
                    CloseHandle(errRead);
                if (job)
                    CloseHandle(job);
                throw ProcessError("Failed to execute '" + argvIn[0] + "': " + errorText(createErr), line);
            }
            if (job)
                AssignProcessToJobObject(job, pi.hProcess);
            ResumeThread(pi.hThread);
            CloseHandle(pi.hThread);

            // ---- collect output on reader threads
            std::string rawStdout, rawStderr;
            std::atomic<size_t> totalBytes{0};
            std::atomic<bool> limitHit{false};
            auto reader = [&](HANDLE h, std::string &dst)
            {
                char buf[4096];
                DWORD n = 0;
                while (ReadFile(h, buf, sizeof(buf), &n, nullptr) && n > 0)
                {
                    if (limitHit.load())
                        continue; // keep draining so the child is not blocked
                    dst.append(buf, n);
                    if (opts.hasMaxOutputLimit && (totalBytes += n) > opts.maxOutputBytes)
                        limitHit = true;
                }
            };
            std::thread tOut, tErr, tIn;
            if (inWrite)
            {
                // Feed the input, then close: the program sees end of file.
                // A program that stops reading just ends the write.
                tIn = std::thread([&opts, inWrite]()
                                  {
                    size_t off = 0;
                    while (off < opts.input.size())
                    {
                        DWORD chunk = static_cast<DWORD>(std::min<size_t>(opts.input.size() - off, 1 << 16));
                        DWORD n = 0;
                        if (!WriteFile(inWrite, opts.input.data() + off, chunk, &n, nullptr) || n == 0)
                            break;
                        off += n;
                    }
                    CloseHandle(inWrite); });
            }
            if (outRead)
                tOut = std::thread(reader, outRead, std::ref(rawStdout));
            if (errRead)
                tErr = std::thread(reader, errRead, std::ref(rawStderr));

            bool timedOut = false;
            bool killed = false;
            auto deadline = std::chrono::steady_clock::now() + std::chrono::duration<double>(opts.timeoutSeconds);
            while (true)
            {
                DWORD w = WaitForSingleObject(pi.hProcess, 10);
                if (w == WAIT_OBJECT_0)
                    break;
                if (limitHit.load() ||
                    (opts.timeoutSeconds > 0.0 && std::chrono::steady_clock::now() >= deadline))
                {
                    timedOut = !limitHit.load();
                    killed = true;
                    if (job)
                        TerminateJobObject(job, 143);
                    TerminateProcess(pi.hProcess, 143);
                    WaitForSingleObject(pi.hProcess, 5000);
                    break;
                }
            }
            // After a kill, the pipes close once the whole tree is gone.
            if (killed && job)
                TerminateJobObject(job, 143);
            if (tIn.joinable())
                tIn.join(); // the pipe broke when the process ended
            if (tOut.joinable())
                tOut.join();
            if (tErr.joinable())
                tErr.join();
            if (outRead)
                CloseHandle(outRead);
            if (errRead)
                CloseHandle(errRead);

            DWORD code = 0;
            GetExitCodeProcess(pi.hProcess, &code);
            CloseHandle(pi.hProcess);
            if (job)
                CloseHandle(job);

            ProcessExecutionResult result;
            result.stdoutStr = opts.rawOutput ? std::move(rawStdout) : decodeUtf8Lossy(rawStdout);
            result.stderrStr = opts.rawOutput ? std::move(rawStderr) : decodeUtf8Lossy(rawStderr);
            result.timedOut = timedOut;
            result.outputLimitExceeded = limitHit.load();
            if (killed)
            {
                result.signalNum = 15; // what SIGTERM reports on POSIX
                result.exitCode = 128 + 15;
                result.success = false;
            }
            else if (msysProgram && code >= 0x100 && code <= 0xffff && (code & 0xff) == 0 &&
                     ((code >> 8) & 0x7f) >= 1 && ((code >> 8) & 0x7f) <= 64)
            {
                // An MSYS/Cygwin program killed by a signal exits with the
                // wait status byte-swapped (signal << 8, 0x80 = core dump).
                // Report it the way POSIX does.
                result.signalNum = static_cast<int>((code >> 8) & 0x7f);
                result.exitCode = 128 + result.signalNum;
                result.success = false;
            }
            else
            {
                result.exitCode = static_cast<int>(code);
                result.success = result.exitCode == 0;
            }
            return result;
        }
    };
} // namespace xell
