// =============================================================================
// pty_unix.cpp — Unix PTY implementation using forkpty()
// =============================================================================
// Uses POSIX forkpty() to create a pseudo-terminal pair, fork the child
// process, and exec the shell. The parent reads/writes via master_fd.
// =============================================================================

#ifndef _WIN32

#include "pty.hpp"
#include <unistd.h>
#ifdef __APPLE__
#include <util.h> // macOS forkpty()
#else
#include <pty.h> // Linux forkpty()
#endif
#include <sys/wait.h>
#include <sys/ioctl.h>
#include <signal.h>
#include <fcntl.h>
#include <poll.h>
#include <cstring>
#include <cerrno>
#include <vector>

namespace xterm
{

    PTY::~PTY()
    {
        kill();
    }

    bool PTY::spawn(const std::string &shell_path, int rows, int cols,
                    const std::vector<std::string> &args)
    {
        if (master_fd_ >= 0 || child_pid_ > 0)
            kill();

        // Set up the initial window size
        struct winsize ws;
        std::memset(&ws, 0, sizeof(ws));
        ws.ws_row = static_cast<unsigned short>(rows);
        ws.ws_col = static_cast<unsigned short>(cols);

        // forkpty creates a PTY pair and forks:
        //   - In the child: stdin/stdout/stderr are wired to the slave PTY
        //   - In the parent: master_fd_ can be used to read/write to the child
        pid_t pid = forkpty(&master_fd_, nullptr, nullptr, &ws);

        if (pid < 0)
        {
            // fork failed
            return false;
        }

        if (pid == 0)
        {
            // ---- CHILD PROCESS ----

            // Build argv array for execvp
            std::vector<const char *> argv;
            argv.push_back(shell_path.c_str());
            for (const auto &arg : args)
                argv.push_back(arg.c_str());
            argv.push_back(nullptr);

            // Set TERM so programs know we support basic VT100
            setenv("TERM", "xterm-256color", 1);

            // Tell the Xell REPL it's running inside the Xell Terminal.
            // This enables shell-like behavior: user@host:cwd prompt,
            // single-Enter execution, etc.
            setenv("XELL_TERMINAL", "1", 1);
            setenv("XELL_GUI_TERMINAL", "1", 1);

            // Provide COLORTERM for true-color support detection
            setenv("COLORTERM", "truecolor", 1);

            // Replace child process with the shell
            execvp(shell_path.c_str(), const_cast<char *const *>(argv.data()));

            // If execvp returns, something went wrong
            _exit(127);
        }

        // ---- PARENT PROCESS ----
        child_pid_ = pid;

        // Set master_fd to non-blocking so read() doesn't hang the main loop
        int flags = fcntl(master_fd_, F_GETFL);
        if (flags != -1)
            fcntl(master_fd_, F_SETFL, flags | O_NONBLOCK);

        return true;
    }

    void PTY::write(const std::string &data)
    {
        if (master_fd_ < 0)
            return;

        // Write all bytes (handle partial writes)
        size_t written = 0;
        int eagain_retries = 0;
        while (written < data.size())
        {
            ssize_t n = ::write(master_fd_, data.data() + written, data.size() - written);
            if (n < 0)
            {
                if (errno == EINTR)
                    continue;
                if (errno == EAGAIN || errno == EWOULDBLOCK)
                {
                    if (++eagain_retries > 40)
                        break;
                    struct pollfd pfd;
                    pfd.fd = master_fd_;
                    pfd.events = POLLOUT;
                    pfd.revents = 0;
                    int pret = ::poll(&pfd, 1, 50);
                    if (pret < 0 && errno != EINTR)
                        break;
                    continue;
                }
                break; // pipe broken or error
            }
            eagain_retries = 0;
            written += static_cast<size_t>(n);
        }
    }

    std::string PTY::read(int timeout_ms)
    {
        if (master_fd_ < 0)
            return {};

        if (timeout_ms != 0)
        {
            struct pollfd pfd;
            pfd.fd = master_fd_;
            pfd.events = POLLIN;
            pfd.revents = 0;

            int ret = ::poll(&pfd, 1, timeout_ms);
            if (ret <= 0)
            {
                // Timeout or interrupted by signal
                return {};
            }

            if (!(pfd.revents & (POLLIN | POLLHUP | POLLERR)))
            {
                return {};
            }
        }

        char buf[4096];
        std::string result;

        // Drain available bytes from master_fd
        while (true)
        {
            ssize_t n = ::read(master_fd_, buf, sizeof(buf));
            if (n > 0)
            {
                result.append(buf, static_cast<size_t>(n));
            }
            else if (n == 0)
            {
                // EOF — child closed its side
                break;
            }
            else
            {
                // n < 0
                if (errno == EAGAIN || errno == EWOULDBLOCK)
                    break; // drained all available bytes
                if (errno == EINTR)
                    continue;
                break; // real error
            }
        }

        return result;
    }

    void PTY::resize(int rows, int cols)
    {
        if (master_fd_ < 0)
            return;

        struct winsize ws;
        std::memset(&ws, 0, sizeof(ws));
        ws.ws_row = static_cast<unsigned short>(rows);
        ws.ws_col = static_cast<unsigned short>(cols);

        // TIOCSWINSZ tells the kernel to update the PTY size
        // This also sends SIGWINCH to the child process
        ioctl(master_fd_, TIOCSWINSZ, &ws);
    }

    bool PTY::is_alive() const
    {
        if (child_pid_ <= 0)
            return false;

        // waitpid with WNOHANG: check without blocking
        int status;
        pid_t result = waitpid(child_pid_, &status, WNOHANG);
        if (result == 0)
            return true; // still running
        if (result == child_pid_ || (result == -1 && errno == ECHILD))
            child_pid_ = -1;
        return false;    // exited or error
    }

    void PTY::kill()
    {
        if (child_pid_ > 0)
        {
            ::kill(child_pid_, SIGTERM);

            // Give it a moment, then force kill
            usleep(50000); // 50ms
            int status;
            if (waitpid(child_pid_, &status, WNOHANG) == 0)
            {
                ::kill(child_pid_, SIGKILL);
                waitpid(child_pid_, &status, 0);
            }
            child_pid_ = -1;
        }

        if (master_fd_ >= 0)
        {
            close(master_fd_);
            master_fd_ = -1;
        }
    }

    int PTY::childPid() const
    {
        return child_pid_;
    }

    bool PTY::hasForegroundChild() const
    {
        if (master_fd_ < 0 || child_pid_ <= 0)
            return false;

        pid_t fg = tcgetpgrp(master_fd_);
        if (fg > 0 && fg != child_pid_)
            return true;

        std::string childrenPath = "/proc/" + std::to_string(child_pid_) + "/task/" +
                                   std::to_string(child_pid_) + "/children";
        FILE *fp = std::fopen(childrenPath.c_str(), "r");
        if (fp)
        {
            char buf[64]{};
            bool hasChildren = (std::fgets(buf, sizeof(buf), fp) != nullptr && buf[0] != '\0');
            std::fclose(fp);
            if (hasChildren)
                return true;
        }
        return false;
    }

    std::string PTY::foregroundProcessName() const
    {
        if (master_fd_ < 0 || child_pid_ <= 0)
            return "";

        pid_t target = tcgetpgrp(master_fd_);
        if (target <= 0)
            target = child_pid_;

        std::string commPath = "/proc/" + std::to_string(target) + "/comm";
        FILE *fp = std::fopen(commPath.c_str(), "r");
        if (!fp && target != child_pid_)
        {
            commPath = "/proc/" + std::to_string(child_pid_) + "/comm";
            fp = std::fopen(commPath.c_str(), "r");
        }
        if (!fp)
            return "";

        char buf[128]{};
        std::string name;
        if (std::fgets(buf, sizeof(buf), fp))
        {
            name = buf;
            while (!name.empty() && (name.back() == '\n' || name.back() == '\r'))
                name.pop_back();
        }
        std::fclose(fp);
        return name;
    }

} // namespace xterm

#endif // !_WIN32
