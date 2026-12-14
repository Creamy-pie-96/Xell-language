#include "nxel_kernel_client.hpp"
#include "nxel_document.hpp"

#include <SDL3/SDL.h>
#include <cstdlib>
#include <filesystem>
#include <vector>

#ifndef _WIN32
#include <cerrno>
#include <csignal>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace xterm
{
    NxelKernelClient::~NxelKernelClient()
    {
        stop();
    }

    std::string NxelKernelClient::lastError() const
    {
        std::lock_guard<std::mutex> lk(queueMutex_);
        return lastError_;
    }

    std::string NxelKernelClient::findXellBinary()
    {
        std::vector<std::string> candidates;
        const char *basePath = SDL_GetBasePath();
        if (basePath && *basePath)
        {
            fs::path exeDir(basePath);
            candidates.push_back((exeDir / "xell").string());
            candidates.push_back((exeDir / ".." / "xell").string());
            candidates.push_back((exeDir / ".." / ".." / "build" / "xell").string());
            candidates.push_back((exeDir / ".." / ".." / "build_release" / "xell").string());
            candidates.push_back((exeDir / ".." / ".." / "xell").string());
        }
        candidates.push_back("./build/xell");
        candidates.push_back("../build/xell");
        candidates.push_back("build/xell");
        candidates.push_back("/usr/local/bin/xell");
        candidates.push_back("/usr/bin/xell");
#ifndef _WIN32
        const char *home = std::getenv("HOME");
        if (home && *home)
            candidates.push_back((fs::path(home) / ".local" / "bin" / "xell").string());
#endif
        std::error_code ec;
        for (const auto &p : candidates)
        {
            if (fs::exists(p, ec) && fs::is_regular_file(p, ec))
            {
#ifndef _WIN32
                if (::access(p.c_str(), X_OK) == 0)
                    return p;
#else
                return p;
#endif
            }
        }
        return "xell"; // fallback to PATH
    }

    bool NxelKernelClient::start()
    {
        if (state_.load() == KernelState::Idle || state_.load() == KernelState::Running)
            return true;

        stop();

#ifdef _WIN32
        {
            std::lock_guard<std::mutex> lk(queueMutex_);
            lastError_ = "xell --kernel process spawning not implemented on Windows";
        }
        state_.store(KernelState::Error);
        return false;
#else
        state_.store(KernelState::Starting);
        int toChild[2]{-1, -1};
        int fromChild[2]{-1, -1};
        if (::pipe(toChild) != 0)
        {
            std::lock_guard<std::mutex> lk(queueMutex_);
            lastError_ = "Failed to create kernel stdin pipe";
            state_.store(KernelState::Error);
            return false;
        }
        if (::pipe(fromChild) != 0)
        {
            ::close(toChild[0]);
            ::close(toChild[1]);
            std::lock_guard<std::mutex> lk(queueMutex_);
            lastError_ = "Failed to create kernel stdout pipe";
            state_.store(KernelState::Error);
            return false;
        }

        std::string xellBin = findXellBinary();
        pid_t pid = ::fork();
        if (pid < 0)
        {
            ::close(toChild[0]);
            ::close(toChild[1]);
            ::close(fromChild[0]);
            ::close(fromChild[1]);
            std::lock_guard<std::mutex> lk(queueMutex_);
            lastError_ = "fork() failed starting xell --kernel";
            state_.store(KernelState::Error);
            return false;
        }

        if (pid == 0)
        {
            ::dup2(toChild[0], STDIN_FILENO);
            ::dup2(fromChild[1], STDOUT_FILENO);
            ::close(toChild[0]);
            ::close(toChild[1]);
            ::close(fromChild[0]);
            ::close(fromChild[1]);

            const char *argv[] = {xellBin.c_str(), "--kernel", nullptr};
            ::execvp(xellBin.c_str(), const_cast<char *const *>(argv));
            ::_exit(127);
        }

        ::close(toChild[0]);
        ::close(fromChild[1]);

        inFd_ = toChild[1];
        outFd_ = fromChild[0];
        pid_ = static_cast<int>(pid);
        stopReader_.store(false);
        state_.store(KernelState::Idle);
        readerThread_ = std::thread(&NxelKernelClient::readerLoop, this);
        return true;
#endif
    }

    void NxelKernelClient::stop()
    {
#ifndef _WIN32
        if (inFd_ >= 0)
        {
            writeLine("{\"action\":\"shutdown\"}");
            ::close(inFd_);
            inFd_ = -1;
        }
        stopReader_.store(true);
        if (outFd_ >= 0)
        {
            ::close(outFd_);
            outFd_ = -1;
        }
        if (pid_ > 0)
        {
            int status = 0;
            pid_t r = ::waitpid(static_cast<pid_t>(pid_), &status, WNOHANG);
            if (r == 0)
            {
                for (int i = 0; i < 15; ++i)
                {
                    ::usleep(10000);
                    r = ::waitpid(static_cast<pid_t>(pid_), &status, WNOHANG);
                    if (r != 0)
                        break;
                }
                if (r == 0)
                {
                    ::kill(static_cast<pid_t>(pid_), SIGKILL);
                    ::waitpid(static_cast<pid_t>(pid_), &status, 0);
                }
            }
            pid_ = -1;
        }
#endif
        if (readerThread_.joinable())
            readerThread_.join();
        state_.store(KernelState::Dead);
    }

    void NxelKernelClient::interruptAndRestart()
    {
#ifndef _WIN32
        if (pid_ > 0)
        {
            ::kill(static_cast<pid_t>(pid_), SIGKILL);
            int status = 0;
            ::waitpid(static_cast<pid_t>(pid_), &status, 0);
            pid_ = -1;
        }
        if (inFd_ >= 0)
        {
            ::close(inFd_);
            inFd_ = -1;
        }
        stopReader_.store(true);
        if (outFd_ >= 0)
        {
            ::close(outFd_);
            outFd_ = -1;
        }
#endif
        if (readerThread_.joinable())
            readerThread_.join();
        {
            std::lock_guard<std::mutex> lk(queueMutex_);
            responses_.clear();
        }
        state_.store(KernelState::Dead);
        start();
    }

    bool NxelKernelClient::writeLine(const std::string &line)
    {
#ifdef _WIN32
        (void)line;
        return false;
#else
        std::lock_guard<std::mutex> lk(writeMutex_);
        if (inFd_ < 0)
            return false;
        std::string payload = line;
        payload.push_back('\n');
        size_t sent = 0;
        while (sent < payload.size())
        {
            ssize_t n = ::write(inFd_, payload.data() + sent, payload.size() - sent);
            if (n < 0)
            {
                if (errno == EINTR)
                    continue;
                return false;
            }
            if (n == 0)
                return false;
            sent += static_cast<size_t>(n);
        }
        return true;
#endif
    }

    bool NxelKernelClient::execute(const std::string &cellId, const std::string &code)
    {
        if (state_.load() == KernelState::Dead || state_.load() == KernelState::Error)
        {
            if (!start())
                return false;
        }
        state_.store(KernelState::Running);
        std::string msg = "{\"action\":\"execute\",\"cell_id\":\"" +
                          NxelDocument::jsonEscape(cellId) + "\",\"code\":\"" +
                          NxelDocument::jsonEscape(code) + "\"}";
        if (!writeLine(msg))
        {
            state_.store(KernelState::Error);
            return false;
        }
        return true;
    }

    bool NxelKernelClient::sendInputReply(const std::string &text)
    {
        std::string msg = "{\"action\":\"input_reply\",\"text\":\"" +
                          NxelDocument::jsonEscape(text) + "\"}";
        return writeLine(msg);
    }

    bool NxelKernelClient::reset()
    {
        if (state_.load() == KernelState::Dead || state_.load() == KernelState::Error)
            return start();
        return writeLine("{\"action\":\"reset\"}");
    }

    bool NxelKernelClient::pollResponse(KernelResponse &out)
    {
        std::lock_guard<std::mutex> lk(queueMutex_);
        if (responses_.empty())
            return false;
        out = std::move(responses_.front());
        responses_.pop_front();
        return true;
    }

    void NxelKernelClient::readerLoop()
    {
#ifndef _WIN32
        std::string buf;
        char chunk[4096];
        while (!stopReader_.load())
        {
            int fd = outFd_;
            if (fd < 0)
                break;
            ssize_t n = ::read(fd, chunk, sizeof(chunk));
            if (n < 0)
            {
                if (errno == EINTR)
                    continue;
                break;
            }
            if (n == 0)
            {
                // EOF — kernel exited
                break;
            }
            buf.append(chunk, static_cast<size_t>(n));
            size_t pos = 0;
            while (true)
            {
                size_t nl = buf.find('\n', pos);
                if (nl == std::string::npos)
                    break;
                std::string line = buf.substr(pos, nl - pos);
                pos = nl + 1;
                if (line.empty())
                    continue;

                KernelResponse resp;
                if (NxelDocument::parseJsonFlatObject(line,
                                                      resp.cellId,
                                                      resp.status,
                                                      resp.stdoutText,
                                                      resp.stderrText,
                                                      resp.resultText,
                                                      resp.executionCount,
                                                      &resp.promptText))
                {
                    if (resp.status == "ok" || resp.status == "error" || resp.status == "reset_ok")
                        state_.store(KernelState::Idle);
                    else if (resp.status == "shutdown_ok")
                        state_.store(KernelState::Dead);
                    else if (resp.status == "input_request")
                        state_.store(KernelState::Running);

                    std::lock_guard<std::mutex> lk(queueMutex_);
                    responses_.push_back(std::move(resp));
                }
            }
            if (pos > 0)
                buf.erase(0, pos);
        }

        if (!stopReader_.load())
        {
            if (state_.load() == KernelState::Running)
                state_.store(KernelState::Error);
            else
                state_.store(KernelState::Dead);
        }
#endif
    }
} // namespace xterm
