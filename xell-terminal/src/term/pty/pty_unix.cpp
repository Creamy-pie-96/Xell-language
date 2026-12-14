// =============================================================================
// term/pty/pty_unix.cpp — POSIX PTY using forkpty()
// =============================================================================

#ifndef _WIN32

#include "pty.hpp"
#include <unistd.h>
#ifdef __APPLE__
#include <util.h>
#else
#include <pty.h>
#endif
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/wait.h>

namespace xterm::term
{

    namespace
    {
        class UnixPty final : public IPty
        {
        public:
            ~UnixPty() override { kill(); }

            bool spawn(const SpawnOptions &o) override
            {
                kill();

                struct winsize ws;
                std::memset(&ws, 0, sizeof(ws));
                ws.ws_row = static_cast<unsigned short>(o.rows > 0 ? o.rows : 24);
                ws.ws_col = static_cast<unsigned short>(o.cols > 0 ? o.cols : 80);

                // Build argv before forking (no allocation in the child).
                std::vector<const char *> argv;
                argv.push_back(o.program.c_str());
                for (const auto &a : o.args)
                    argv.push_back(a.c_str());
                argv.push_back(nullptr);

                pid_t pid = forkpty(&master_, nullptr, nullptr, &ws);
                if (pid < 0)
                {
                    master_ = -1;
                    return false;
                }

                if (pid == 0)
                {
                    // ---- child ----
                    // Restore default signal dispositions the parent may have changed.
                    std::signal(SIGPIPE, SIG_DFL);
                    std::signal(SIGINT, SIG_DFL);
                    std::signal(SIGQUIT, SIG_DFL);
                    std::signal(SIGCHLD, SIG_DFL);

                    setenv("TERM", "xterm-256color", 1);
                    setenv("COLORTERM", "truecolor", 1);
                    setenv("TERM_PROGRAM", "xell-terminal", 1);
                    for (const auto &kv : o.env)
                        setenv(kv.first.c_str(), kv.second.c_str(), 1);
                    if (!o.cwd.empty() && chdir(o.cwd.c_str()) != 0)
                    {
                        // fall through: start in the inherited directory
                    }

                    execvp(o.program.c_str(), const_cast<char *const *>(argv.data()));
                    std::fprintf(stderr, "xell-terminal: cannot run '%s': %s\r\n", o.program.c_str(), std::strerror(errno));
                    _exit(127);
                }

                // ---- parent ----
                pid_ = pid;
                exitCode_ = -1;
                int flags = fcntl(master_, F_GETFL);
                if (flags != -1)
                    fcntl(master_, F_SETFL, flags | O_NONBLOCK);
                fcntl(master_, F_SETFD, FD_CLOEXEC);
                return true;
            }

            void write(const char *data, size_t len) override
            {
                if (master_ < 0)
                    return;
                size_t done = 0;
                int retries = 0;
                while (done < len)
                {
                    ssize_t n = ::write(master_, data + done, len - done);
                    if (n < 0)
                    {
                        if (errno == EINTR)
                            continue;
                        if (errno == EAGAIN || errno == EWOULDBLOCK)
                        {
                            if (++retries > 100)
                                break; // child is not reading; drop rather than hang the UI
                            struct pollfd pfd{master_, POLLOUT, 0};
                            ::poll(&pfd, 1, 20);
                            continue;
                        }
                        break;
                    }
                    retries = 0;
                    done += static_cast<size_t>(n);
                }
            }

            std::string read(int timeoutMs) override
            {
                if (master_ < 0)
                    return {};
                if (timeoutMs != 0)
                {
                    struct pollfd pfd{master_, POLLIN, 0};
                    int r = ::poll(&pfd, 1, timeoutMs);
                    if (r <= 0 || !(pfd.revents & (POLLIN | POLLHUP | POLLERR)))
                        return {};
                }
                std::string out;
                char buf[16384];
                while (out.size() < (1u << 20)) // cap one batch at 1 MiB
                {
                    ssize_t n = ::read(master_, buf, sizeof(buf));
                    if (n > 0)
                    {
                        out.append(buf, static_cast<size_t>(n));
                        continue;
                    }
                    if (n < 0 && errno == EINTR)
                        continue;
                    break; // EAGAIN (drained), EOF or EIO (child gone)
                }
                return out;
            }

            void resize(int rows, int cols) override
            {
                if (master_ < 0)
                    return;
                struct winsize ws;
                std::memset(&ws, 0, sizeof(ws));
                ws.ws_row = static_cast<unsigned short>(rows);
                ws.ws_col = static_cast<unsigned short>(cols);
                ioctl(master_, TIOCSWINSZ, &ws); // kernel sends SIGWINCH
            }

            bool isAlive() const override
            {
                if (pid_ <= 0)
                    return false;
                int status = 0;
                pid_t r = waitpid(pid_, &status, WNOHANG);
                if (r == 0)
                    return true;
                if (r == pid_)
                    exitCode_ = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
                pid_ = -1;
                return false;
            }

            int exitCode() const override { return exitCode_; }

            void kill() override
            {
                if (pid_ > 0)
                {
                    ::kill(pid_, SIGHUP); // like closing a terminal window
                    int status = 0;
                    for (int i = 0; i < 10; ++i)
                    {
                        if (waitpid(pid_, &status, WNOHANG) != 0)
                        {
                            pid_ = -1;
                            break;
                        }
                        usleep(10000);
                    }
                    if (pid_ > 0)
                    {
                        ::kill(pid_, SIGKILL);
                        waitpid(pid_, &status, 0);
                        pid_ = -1;
                    }
                }
                if (master_ >= 0)
                {
                    close(master_);
                    master_ = -1;
                }
            }

            int childPid() const override { return pid_; }

            bool hasForegroundChild() const override
            {
                if (master_ < 0 || pid_ <= 0)
                    return false;
                pid_t fg = tcgetpgrp(master_);
                if (fg > 0 && fg != pid_)
                    return true;
#ifdef __linux__
                std::string path = "/proc/" + std::to_string(pid_) + "/task/" + std::to_string(pid_) + "/children";
                if (FILE *fp = std::fopen(path.c_str(), "r"))
                {
                    char buf[64]{};
                    bool has = std::fgets(buf, sizeof(buf), fp) != nullptr && buf[0] != '\0';
                    std::fclose(fp);
                    return has;
                }
#endif
                return false;
            }

            std::string foregroundProcessName() const override
            {
                if (master_ < 0 || pid_ <= 0)
                    return {};
#ifdef __linux__
                pid_t target = tcgetpgrp(master_);
                if (target <= 0)
                    target = pid_;
                auto readComm = [](pid_t p) -> std::string
                {
                    std::string path = "/proc/" + std::to_string(p) + "/comm";
                    FILE *fp = std::fopen(path.c_str(), "r");
                    if (!fp)
                        return {};
                    char buf[128]{};
                    std::string name;
                    if (std::fgets(buf, sizeof(buf), fp))
                        name = buf;
                    std::fclose(fp);
                    while (!name.empty() && (name.back() == '\n' || name.back() == '\r'))
                        name.pop_back();
                    return name;
                };
                std::string n = readComm(target);
                return n.empty() ? readComm(pid_) : n;
#else
                return {};
#endif
            }

        private:
            int master_ = -1;
            mutable pid_t pid_ = -1;
            mutable int exitCode_ = -1;
        };
    } // namespace

    std::unique_ptr<IPty> createPty() { return std::make_unique<UnixPty>(); }

} // namespace xterm::term

#endif // !_WIN32
