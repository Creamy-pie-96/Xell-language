#pragma once

// =============================================================================
// test_ipc.hpp — portable helpers for tests that drive a child `xell` process.
//
//   TestChild — start a program with its stderr captured; check/kill it.
//   TestConn  — client side of the debugger IPC: a Unix socket on POSIX,
//               a named pipe (\\.\pipe\...) on Windows.
// =============================================================================

#include <chrono>
#include <cstddef>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace xtest
{
    inline void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

    class TestChild
    {
    public:
        ~TestChild() { kill(); }

        // stdout goes to the null device, stderr is readable with readErr().
        bool launch(const std::vector<std::string> &argv)
        {
#ifdef _WIN32
            SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
            HANDLE errW = nullptr;
            if (!CreatePipe(&errR_, &errW, &sa, 0))
                return false;
            SetHandleInformation(errR_, HANDLE_FLAG_INHERIT, 0);
            HANDLE nul = CreateFileA("NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                                     OPEN_EXISTING, 0, nullptr);
            std::string cmd;
            for (auto &a : argv)
                cmd += (cmd.empty() ? "" : " ") + quote(a);
            STARTUPINFOA si{};
            si.cb = sizeof(si);
            si.dwFlags = STARTF_USESTDHANDLES;
            si.hStdInput = nul;
            si.hStdOutput = nul;
            si.hStdError = errW;
            PROCESS_INFORMATION pi{};
            job_ = CreateJobObjectA(nullptr, nullptr);
            BOOL ok = CreateProcessA(nullptr, &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED,
                                     nullptr, nullptr, &si, &pi);
            CloseHandle(errW);
            CloseHandle(nul);
            if (!ok)
                return false;
            if (job_)
                AssignProcessToJobObject(job_, pi.hProcess);
            ResumeThread(pi.hThread);
            CloseHandle(pi.hThread);
            proc_ = pi.hProcess;
            return true;
#else
            int p[2];
            if (::pipe(p) != 0)
                return false;
            pid_t pid = ::fork();
            if (pid < 0)
                return false;
            if (pid == 0)
            {
                ::setsid();
                ::dup2(p[1], STDERR_FILENO);
                ::close(p[0]);
                ::close(p[1]);
                int devnull = ::open("/dev/null", O_RDWR);
                if (devnull >= 0)
                {
                    ::dup2(devnull, STDOUT_FILENO);
                    ::dup2(devnull, STDIN_FILENO);
                    ::close(devnull);
                }
                std::vector<char *> args;
                for (auto &a : argv)
                    args.push_back(const_cast<char *>(a.c_str()));
                args.push_back(nullptr);
                ::execvp(args[0], args.data());
                _exit(127);
            }
            ::close(p[1]);
            errFd_ = p[0];
            ::fcntl(errFd_, F_SETFL, ::fcntl(errFd_, F_GETFL, 0) | O_NONBLOCK);
            pid_ = pid;
            return true;
#endif
        }

        // Bytes from stderr: >0 read, 0 nothing yet, -1 closed.
        int readErr(char *buf, std::size_t len)
        {
#ifdef _WIN32
            if (!errR_)
                return -1;
            DWORD avail = 0;
            if (!PeekNamedPipe(errR_, nullptr, 0, nullptr, &avail, nullptr))
                return -1;
            if (avail == 0)
                return 0;
            DWORD n = 0;
            if (!ReadFile(errR_, buf, static_cast<DWORD>(len < avail ? len : avail), &n, nullptr))
                return -1;
            return static_cast<int>(n);
#else
            if (errFd_ < 0)
                return -1;
            ssize_t n = ::read(errFd_, buf, len);
            if (n > 0)
                return static_cast<int>(n);
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
                return 0;
            return -1;
#endif
        }

        void closeErr()
        {
#ifdef _WIN32
            if (errR_)
                CloseHandle(errR_), errR_ = nullptr;
#else
            if (errFd_ >= 0)
                ::close(errFd_), errFd_ = -1;
#endif
        }

        bool running() const
        {
#ifdef _WIN32
            return proc_ != nullptr;
#else
            return pid_ > 0;
#endif
        }

        // Non-blocking: true (and forgets the child) once it has exited.
        bool reapIfExited()
        {
#ifdef _WIN32
            if (!proc_)
                return true;
            if (WaitForSingleObject(proc_, 0) != WAIT_OBJECT_0)
                return false;
            release();
            return true;
#else
            if (pid_ <= 0)
                return true;
            int status = 0;
            if (::waitpid(pid_, &status, WNOHANG) <= 0)
                return false;
            pid_ = 0;
            return true;
#endif
        }

        void kill()
        {
            closeErr();
#ifdef _WIN32
            if (proc_)
            {
                if (job_)
                    TerminateJobObject(job_, 1);
                TerminateProcess(proc_, 1);
                WaitForSingleObject(proc_, 2000);
            }
            release();
#else
            if (pid_ > 0)
            {
                ::kill(-pid_, SIGTERM);
                ::kill(pid_, SIGTERM);
                sleepMs(50);
                ::kill(-pid_, SIGKILL);
                ::kill(pid_, SIGKILL);
                ::waitpid(pid_, nullptr, 0);
                pid_ = 0;
            }
#endif
        }

    private:
#ifdef _WIN32
        static std::string quote(const std::string &a)
        {
            if (!a.empty() && a.find_first_of(" \t\"") == std::string::npos)
                return a;
            std::string out = "\"";
            std::size_t bs = 0;
            for (char c : a)
            {
                if (c == '\\')
                {
                    ++bs;
                    continue;
                }
                out.append(c == '"' ? bs * 2 + 1 : bs, '\\');
                bs = 0;
                out += c;
            }
            out.append(bs * 2, '\\');
            return out + "\"";
        }
        void release()
        {
            if (proc_)
                CloseHandle(proc_), proc_ = nullptr;
            if (job_)
                CloseHandle(job_), job_ = nullptr;
        }
        HANDLE proc_ = nullptr, job_ = nullptr, errR_ = nullptr;
#else
        pid_t pid_ = 0;
        int errFd_ = -1;
#endif
    };

    class TestConn
    {
    public:
        ~TestConn() { close(); }

        bool connect(const std::string &path, int timeoutMs)
        {
            auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
            while (std::chrono::steady_clock::now() < deadline)
            {
#ifdef _WIN32
                h_ = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
                if (h_ != INVALID_HANDLE_VALUE)
                    return true;
                h_ = nullptr;
#else
                fd_ = ::socket(AF_UNIX, SOCK_STREAM, 0);
                if (fd_ < 0)
                    return false;
                sockaddr_un addr{};
                addr.sun_family = AF_UNIX;
                std::strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);
                if (::connect(fd_, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0)
                    return true;
                ::close(fd_);
                fd_ = -1;
#endif
                sleepMs(50);
            }
            return false;
        }

        bool writeAll(const std::string &data)
        {
            std::size_t total = 0;
            while (total < data.size())
            {
#ifdef _WIN32
                DWORD n = 0;
                if (!h_ || !WriteFile(h_, data.data() + total, static_cast<DWORD>(data.size() - total), &n, nullptr) || n == 0)
                    return false;
#else
                ssize_t n = ::write(fd_, data.data() + total, data.size() - total);
                if (n <= 0)
                    return false;
#endif
                total += static_cast<std::size_t>(n);
            }
            return true;
        }

        // >0 bytes read, 0 nothing within timeoutMs, -1 closed.
        int read(char *buf, std::size_t len, int timeoutMs)
        {
#ifdef _WIN32
            if (!h_)
                return -1;
            auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
            while (true)
            {
                DWORD avail = 0;
                if (!PeekNamedPipe(h_, nullptr, 0, nullptr, &avail, nullptr))
                    return -1;
                if (avail > 0)
                {
                    DWORD n = 0;
                    if (!ReadFile(h_, buf, static_cast<DWORD>(len < avail ? len : avail), &n, nullptr) || n == 0)
                        return -1;
                    return static_cast<int>(n);
                }
                if (std::chrono::steady_clock::now() >= deadline)
                    return 0;
                sleepMs(5);
            }
#else
            if (fd_ < 0)
                return -1;
            pollfd p{fd_, POLLIN, 0};
            int r = ::poll(&p, 1, timeoutMs);
            if (r == 0)
                return 0;
            if (r < 0)
                return errno == EINTR ? 0 : -1;
            ssize_t n = ::read(fd_, buf, len);
            return n > 0 ? static_cast<int>(n) : -1;
#endif
        }

        void close()
        {
#ifdef _WIN32
            if (h_)
                CloseHandle(h_), h_ = nullptr;
#else
            if (fd_ >= 0)
                ::close(fd_), fd_ = -1;
#endif
        }

    private:
#ifdef _WIN32
        HANDLE h_ = nullptr;
#else
        int fd_ = -1;
#endif
    };
} // namespace xtest
