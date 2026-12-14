// =============================================================================
// term/pty/pty_win.cpp — Windows PTY using ConPTY (Windows 10 1809+)
// =============================================================================

#ifdef _WIN32

#include "pty.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cwctype>
#include <map>
#include <thread>

namespace xterm::term
{

    namespace
    {
        std::wstring widen(const std::string &s)
        {
            if (s.empty())
                return {};
            int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
            std::wstring w(static_cast<size_t>(n), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
            return w;
        }

        /// Quote one argument per the MSVCRT CommandLineToArgvW rules.
        std::wstring quoteArg(const std::wstring &a)
        {
            if (!a.empty() && a.find_first_of(L" \t\n\v\"") == std::wstring::npos)
                return a;
            std::wstring out = L"\"";
            size_t backslashes = 0;
            for (wchar_t c : a)
            {
                if (c == L'\\')
                {
                    ++backslashes;
                    continue;
                }
                if (c == L'"')
                    out.append(backslashes * 2 + 1, L'\\');
                else
                    out.append(backslashes, L'\\');
                backslashes = 0;
                out.push_back(c);
            }
            out.append(backslashes * 2, L'\\');
            out.push_back(L'"');
            return out;
        }

        /// Current environment + overrides, as a sorted UTF-16 block.
        std::wstring buildEnvBlock(const std::vector<std::pair<std::string, std::string>> &extra)
        {
            auto upper = [](std::wstring s)
            {
                for (auto &c : s)
                    c = static_cast<wchar_t>(std::towupper(c));
                return s;
            };
            std::map<std::wstring, std::pair<std::wstring, std::wstring>> vars; // UPPER → (name, value)
            if (LPWCH env = GetEnvironmentStringsW())
            {
                for (LPWCH p = env; *p; p += wcslen(p) + 1)
                {
                    std::wstring kv(p);
                    size_t eq = kv.find(L'=', 1); // entries like "=C:=C:\" start with '='
                    if (eq == std::wstring::npos)
                        continue;
                    std::wstring k = kv.substr(0, eq);
                    vars[upper(k)] = {k, kv.substr(eq + 1)};
                }
                FreeEnvironmentStringsW(env);
            }
            auto set = [&](const std::string &k, const std::string &v)
            {
                std::wstring wk = widen(k);
                vars[upper(wk)] = {wk, widen(v)};
            };
            set("TERM", "xterm-256color");
            set("COLORTERM", "truecolor");
            set("TERM_PROGRAM", "xell-terminal");
            for (const auto &kv : extra)
                set(kv.first, kv.second);

            std::wstring block;
            for (const auto &e : vars)
            {
                block += e.second.first + L"=" + e.second.second;
                block.push_back(L'\0');
            }
            block.push_back(L'\0');
            return block;
        }

        class WinPty final : public IPty
        {
        public:
            ~WinPty() override { kill(); }

            bool spawn(const SpawnOptions &o) override
            {
                kill();

                HANDLE inRead = nullptr, inWrite = nullptr, outRead = nullptr, outWrite = nullptr;
                if (!CreatePipe(&inRead, &inWrite, nullptr, 0))
                    return false;
                if (!CreatePipe(&outRead, &outWrite, nullptr, 0))
                {
                    CloseHandle(inRead);
                    CloseHandle(inWrite);
                    return false;
                }

                COORD size{static_cast<SHORT>(o.cols > 0 ? o.cols : 80), static_cast<SHORT>(o.rows > 0 ? o.rows : 24)};
                HPCON hpc = nullptr;
                if (FAILED(CreatePseudoConsole(size, inRead, outWrite, 0, &hpc)))
                {
                    CloseHandle(inRead);
                    CloseHandle(inWrite);
                    CloseHandle(outRead);
                    CloseHandle(outWrite);
                    return false;
                }
                CloseHandle(inRead); // owned by the pseudo console now
                CloseHandle(outWrite);
                hpc_ = hpc;
                in_ = inWrite;
                out_ = outRead;

                SIZE_T attrSize = 0;
                InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
                std::vector<BYTE> attrBuf(attrSize);
                auto attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
                if (!InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize) ||
                    !UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, hpc, sizeof(HPCON), nullptr, nullptr))
                {
                    kill();
                    return false;
                }

                STARTUPINFOEXW si{};
                si.StartupInfo.cb = sizeof(STARTUPINFOEXW);
                si.lpAttributeList = attrs;
                // Without this the child inherits *our* std handles when they
                // are redirected (CI, launched from a script) and writes
                // there instead of to the pseudo console.
                si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
                si.StartupInfo.hStdInput = nullptr;
                si.StartupInfo.hStdOutput = nullptr;
                si.StartupInfo.hStdError = nullptr;

                std::wstring cmd = quoteArg(widen(o.program));
                for (const auto &a : o.args)
                    cmd += L" " + quoteArg(widen(a));
                std::wstring env = buildEnvBlock(o.env);
                std::wstring cwd = widen(o.cwd);

                PROCESS_INFORMATION pi{};
                BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE,
                                         EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT,
                                         env.data(), cwd.empty() ? nullptr : cwd.c_str(),
                                         &si.StartupInfo, &pi);
                DeleteProcThreadAttributeList(attrs);
                if (!ok)
                {
                    kill();
                    return false;
                }
                CloseHandle(pi.hThread);
                process_ = pi.hProcess;
                pid_ = static_cast<int>(pi.dwProcessId);
                exitCode_ = -1;
                return true;
            }

            void write(const char *data, size_t len) override
            {
                if (!in_)
                    return;
                while (len > 0)
                {
                    DWORD written = 0;
                    if (!WriteFile(in_, data, static_cast<DWORD>(len), &written, nullptr))
                        break;
                    data += written;
                    len -= written;
                }
            }

            std::string read(int timeoutMs) override
            {
                if (!out_)
                    return {};
                // Anonymous pipes cannot be waited on; poll PeekNamedPipe.
                DWORD avail = 0;
                int waited = 0;
                while (true)
                {
                    if (!PeekNamedPipe(out_, nullptr, 0, nullptr, &avail, nullptr))
                        return {}; // broken pipe: child gone
                    if (avail > 0 || timeoutMs == 0 || (timeoutMs > 0 && waited >= timeoutMs))
                        break;
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                    waited += 5;
                }
                std::string out;
                while (avail > 0 && out.size() < (1u << 20))
                {
                    char buf[16384];
                    DWORD n = 0;
                    if (!ReadFile(out_, buf, std::min<DWORD>(avail, sizeof(buf)), &n, nullptr) || n == 0)
                        break;
                    out.append(buf, n);
                    if (!PeekNamedPipe(out_, nullptr, 0, nullptr, &avail, nullptr))
                        break;
                }
                return out;
            }

            void resize(int rows, int cols) override
            {
                if (hpc_)
                    ResizePseudoConsole(hpc_, COORD{static_cast<SHORT>(cols), static_cast<SHORT>(rows)});
            }

            bool isAlive() const override
            {
                if (!process_)
                    return false;
                DWORD code = 0;
                if (GetExitCodeProcess(process_, &code) && code == STILL_ACTIVE)
                    return true;
                exitCode_ = static_cast<int>(code);
                return false;
            }

            int exitCode() const override { return exitCode_; }

            void kill() override
            {
                if (process_)
                {
                    DWORD code = 0;
                    if (GetExitCodeProcess(process_, &code) && code == STILL_ACTIVE)
                        TerminateProcess(process_, 1);
                    CloseHandle(process_);
                    process_ = nullptr;
                }
                if (hpc_)
                {
                    ClosePseudoConsole(hpc_);
                    hpc_ = nullptr;
                }
                if (in_)
                {
                    CloseHandle(in_);
                    in_ = nullptr;
                }
                if (out_)
                {
                    CloseHandle(out_);
                    out_ = nullptr;
                }
                pid_ = -1;
            }

            int childPid() const override { return pid_; }
            bool hasForegroundChild() const override { return false; }
            std::string foregroundProcessName() const override { return {}; }

        private:
            HPCON hpc_ = nullptr;
            HANDLE in_ = nullptr;
            HANDLE out_ = nullptr;
            HANDLE process_ = nullptr;
            int pid_ = -1;
            mutable int exitCode_ = -1;
        };
    } // namespace

    std::unique_ptr<IPty> createPty() { return std::make_unique<WinPty>(); }

} // namespace xterm::term

#endif // _WIN32
