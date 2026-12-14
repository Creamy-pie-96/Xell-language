#include "jsonrpc_transport.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "shell/shell_runner.hpp" // xell::winproc: quoting, PATH/PATHEXT lookup
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace xterm
{

    // =========================================================================
    // SubprocessPipe
    // =========================================================================

    bool SubprocessPipe::start(const std::vector<std::string> &argv,
                               const std::string &cwd,
                               bool captureStderr)
    {
        stop();
        if (argv.empty() || argv[0].empty())
            return false;

#ifdef _WIN32
        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = TRUE;

        HANDLE inR = nullptr, inW = nullptr;
        HANDLE outR = nullptr, outW = nullptr;
        HANDLE errR = nullptr, errW = nullptr;

        if (!CreatePipe(&inR, &inW, &sa, 0) || !CreatePipe(&outR, &outW, &sa, 0))
            return false;
        SetHandleInformation(inW, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);

        if (captureStderr)
        {
            if (!CreatePipe(&errR, &errW, &sa, 0))
            {
                CloseHandle(inR); CloseHandle(inW);
                CloseHandle(outR); CloseHandle(outW);
                return false;
            }
            SetHandleInformation(errR, HANDLE_FLAG_INHERIT, 0);
        }

        // Resolve through PATH + PATHEXT (npm-installed servers are .cmd
        // files, which CreateProcess cannot start by bare name) and quote
        // each argument by the MSVC rules.
        using namespace xell::winproc;
        std::string pathVar = std::getenv("PATH") ? std::getenv("PATH") : "";
        std::string exe = resolveProgram(argv[0], pathVar);
        if (exe.empty())
            exe = argv[0];
        std::string cmdLine;
        std::string ext = lower(std::filesystem::path(exe).extension().string());
        if (ext == ".cmd" || ext == ".bat")
        {
            std::string inner = quoteArg(exe);
            for (size_t i = 1; i < argv.size(); ++i)
                inner += " " + quoteArg(argv[i]);
            const char *comspec = std::getenv("COMSPEC");
            exe = comspec && *comspec ? comspec : "cmd.exe";
            cmdLine = quoteArg(exe) + " /d /s /c \"" + inner + "\"";
        }
        else
        {
            cmdLine = quoteArg(exe);
            for (size_t i = 1; i < argv.size(); ++i)
                cmdLine += " " + quoteArg(argv[i]);
        }
        std::wstring wcmd = widen(cmdLine), wexe = widen(exe), wcwd = widen(cwd);

        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = inR;
        si.hStdOutput = outW;
        si.hStdError = captureStderr ? errW : GetStdHandle(STD_ERROR_HANDLE);

        PROCESS_INFORMATION pi{};
        BOOL ok = CreateProcessW(wexe.c_str(), &wcmd[0], nullptr, nullptr, TRUE,
                                 CREATE_NO_WINDOW, nullptr,
                                 wcwd.empty() ? nullptr : wcwd.c_str(), &si, &pi);

        CloseHandle(inR);
        CloseHandle(outW);
        if (captureStderr) CloseHandle(errW);

        if (!ok)
        {
            CloseHandle(inW);
            CloseHandle(outR);
            if (captureStderr) CloseHandle(errR);
            return false;
        }

        CloseHandle(pi.hThread);
        processHandle_ = pi.hProcess;
        stdinWrite_ = inW;
        stdoutRead_ = outR;
        stderrRead_ = errR;
        running_.store(true);
        return true;
#else
        int inPipe[2] = {-1, -1};
        int outPipe[2] = {-1, -1};
        int errPipe[2] = {-1, -1};

        if (::pipe(inPipe) != 0 || ::pipe(outPipe) != 0)
        {
            if (inPipe[0] >= 0) { ::close(inPipe[0]); ::close(inPipe[1]); }
            return false;
        }
        if (captureStderr && ::pipe(errPipe) != 0)
        {
            ::close(inPipe[0]); ::close(inPipe[1]);
            ::close(outPipe[0]); ::close(outPipe[1]);
            return false;
        }

        pid_t pid = ::fork();
        if (pid < 0)
        {
            ::close(inPipe[0]); ::close(inPipe[1]);
            ::close(outPipe[0]); ::close(outPipe[1]);
            if (captureStderr) { ::close(errPipe[0]); ::close(errPipe[1]); }
            return false;
        }

        if (pid == 0)
        {
            // Child process
            ::setpgid(0, 0);
            ::dup2(inPipe[0], STDIN_FILENO);
            ::dup2(outPipe[1], STDOUT_FILENO);
            if (captureStderr)
                ::dup2(errPipe[1], STDERR_FILENO);

            ::close(inPipe[0]); ::close(inPipe[1]);
            ::close(outPipe[0]); ::close(outPipe[1]);
            if (captureStderr) { ::close(errPipe[0]); ::close(errPipe[1]); }

            if (!cwd.empty())
            {
                if (::chdir(cwd.c_str()) != 0)
                    _exit(127);
            }

            std::vector<char *> cArgs;
            cArgs.reserve(argv.size() + 1);
            for (const auto &s : argv)
                cArgs.push_back(const_cast<char *>(s.c_str()));
            cArgs.push_back(nullptr);

            ::execvp(cArgs[0], cArgs.data());
            _exit(127);
        }

        // Parent process
        ::close(inPipe[0]);
        ::close(outPipe[1]);
        if (captureStderr) ::close(errPipe[1]);

        pid_ = pid;
        stdinFd_ = inPipe[1];
        stdoutFd_ = outPipe[0];
        stderrFd_ = captureStderr ? errPipe[0] : -1;
        running_.store(true);
        return true;
#endif
    }

    void SubprocessPipe::closeStdin()
    {
        std::lock_guard<std::mutex> lock(writeMutex_);
#ifdef _WIN32
        if (stdinWrite_)
        {
            CloseHandle(static_cast<HANDLE>(stdinWrite_));
            stdinWrite_ = nullptr;
        }
#else
        if (stdinFd_ >= 0)
        {
            ::close(stdinFd_);
            stdinFd_ = -1;
        }
#endif
    }

    void SubprocessPipe::stop()
    {
        running_.store(false);
        closeStdin();

#ifdef _WIN32
        if (stdoutRead_) { CloseHandle(static_cast<HANDLE>(stdoutRead_)); stdoutRead_ = nullptr; }
        if (stderrRead_) { CloseHandle(static_cast<HANDLE>(stderrRead_)); stderrRead_ = nullptr; }
        if (processHandle_)
        {
            HANDLE h = static_cast<HANDLE>(processHandle_);
            if (WaitForSingleObject(h, 150) == WAIT_TIMEOUT)
                TerminateProcess(h, 1);
            CloseHandle(h);
            processHandle_ = nullptr;
        }
#else
        if (stdoutFd_ >= 0) { ::close(stdoutFd_); stdoutFd_ = -1; }
        if (stderrFd_ >= 0) { ::close(stderrFd_); stderrFd_ = -1; }
        if (pid_ > 0)
        {
            int status = 0;
            if (::waitpid(pid_, &status, WNOHANG) == 0)
            {
                ::kill(-pid_, SIGTERM);
                ::kill(pid_, SIGTERM);
                ::usleep(50000);
                if (::waitpid(pid_, &status, WNOHANG) == 0)
                {
                    ::kill(-pid_, SIGKILL);
                    ::kill(pid_, SIGKILL);
                    ::waitpid(pid_, &status, 0);
                }
            }
            pid_ = -1;
        }
#endif
    }

    bool SubprocessPipe::writeAll(const char *data, size_t len)
    {
        std::lock_guard<std::mutex> lock(writeMutex_);
#ifdef _WIN32
        if (!stdinWrite_)
            return false;
        size_t writtenTotal = 0;
        while (writtenTotal < len)
        {
            DWORD w = 0;
            if (!WriteFile(static_cast<HANDLE>(stdinWrite_),
                           data + writtenTotal,
                           static_cast<DWORD>(len - writtenTotal), &w, nullptr) || w == 0)
                return false;
            writtenTotal += w;
        }
        return true;
#else
        if (stdinFd_ < 0)
            return false;
        size_t writtenTotal = 0;
        while (writtenTotal < len)
        {
            ssize_t w = ::write(stdinFd_, data + writtenTotal, len - writtenTotal);
            if (w < 0)
            {
                if (errno == EINTR)
                    continue;
                return false;
            }
            writtenTotal += static_cast<size_t>(w);
        }
        return true;
#endif
    }

    ptrdiff_t SubprocessPipe::readStdout(char *buf, size_t maxLen)
    {
#ifdef _WIN32
        if (!stdoutRead_)
            return -1;
        DWORD r = 0;
        if (!ReadFile(static_cast<HANDLE>(stdoutRead_), buf, static_cast<DWORD>(maxLen), &r, nullptr))
            return 0;
        return static_cast<ptrdiff_t>(r);
#else
        if (stdoutFd_ < 0)
            return -1;
        while (true)
        {
            ssize_t r = ::read(stdoutFd_, buf, maxLen);
            if (r < 0 && errno == EINTR)
                continue;
            return static_cast<ptrdiff_t>(r);
        }
#endif
    }

    ptrdiff_t SubprocessPipe::readStderr(char *buf, size_t maxLen)
    {
#ifdef _WIN32
        if (!stderrRead_)
            return -1;
        DWORD r = 0;
        if (!ReadFile(static_cast<HANDLE>(stderrRead_), buf, static_cast<DWORD>(maxLen), &r, nullptr))
            return 0;
        return static_cast<ptrdiff_t>(r);
#else
        if (stderrFd_ < 0)
            return -1;
        while (true)
        {
            ssize_t r = ::read(stderrFd_, buf, maxLen);
            if (r < 0 && errno == EINTR)
                continue;
            return static_cast<ptrdiff_t>(r);
        }
#endif
    }

    int SubprocessPipe::waitForExit()
    {
        running_.store(false);
#ifdef _WIN32
        if (!processHandle_)
            return -1;
        HANDLE h = static_cast<HANDLE>(processHandle_);
        WaitForSingleObject(h, INFINITE);
        DWORD code = 0;
        GetExitCodeProcess(h, &code);
        CloseHandle(h);
        processHandle_ = nullptr;
        return static_cast<int>(code);
#else
        if (pid_ <= 0)
            return -1;
        int status = 0;
        ::waitpid(pid_, &status, 0);
        pid_ = -1;
        if (WIFEXITED(status))
            return WEXITSTATUS(status);
        return -1;
#endif
    }

    bool SubprocessPipe::runAndCapture(const std::vector<std::string> &argv,
                                       const std::string &stdinData,
                                       std::string &stdoutOut,
                                       std::string &stderrOut,
                                       int &exitCode,
                                       const std::string &cwd)
    {
        stdoutOut.clear();
        stderrOut.clear();
        exitCode = -1;

        SubprocessPipe proc;
        if (!proc.start(argv, cwd, true))
            return false;

        // Write stdin on a helper thread to avoid deadlock if stdout buffer fills
        std::thread writer([&proc, &stdinData]() {
            if (!stdinData.empty())
                proc.writeAll(stdinData);
            proc.closeStdin();
        });

        std::thread errReader([&proc, &stderrOut]() {
            char buf[4096];
            while (true)
            {
                ptrdiff_t n = proc.readStderr(buf, sizeof(buf));
                if (n <= 0)
                    break;
                stderrOut.append(buf, static_cast<size_t>(n));
            }
        });

        char buf[4096];
        while (true)
        {
            ptrdiff_t n = proc.readStdout(buf, sizeof(buf));
            if (n <= 0)
                break;
            stdoutOut.append(buf, static_cast<size_t>(n));
        }

        writer.join();
        errReader.join();
        exitCode = proc.waitForExit();
        return true;
    }

    // =========================================================================
    // JsonRpcTransport
    // =========================================================================

    bool JsonRpcTransport::start(const std::vector<std::string> &argv, const std::string &cwd)
    {
        stop();
        stopRequested_.store(false);
        disconnectedEventPending_.store(false);

        if (!pipe_.start(argv, cwd, false))
            return false;

        readerThread_ = std::thread(&JsonRpcTransport::readerLoop, this);
        return true;
    }

    void JsonRpcTransport::stop()
    {
        stopRequested_.store(true);
        pipe_.stop();
        if (readerThread_.joinable())
            readerThread_.join();

        {
            std::lock_guard<std::mutex> lock(pendingMutex_);
            pendingRequests_.clear();
        }
        {
            std::lock_guard<std::mutex> lock(queueMutex_);
            incomingQueue_.clear();
        }
    }

    bool JsonRpcTransport::sendRaw(const xell::json::Value &msg)
    {
        std::string body = xell::json::stringify(msg, 0);
        std::string frame = "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
        return pipe_.writeAll(frame);
    }

    int64_t JsonRpcTransport::sendRequest(const std::string &method,
                                          const xell::json::Value &params,
                                          ResponseCallback cb)
    {
        int64_t id = nextId_.fetch_add(1);

        xell::json::Value req;
        req["jsonrpc"] = std::string("2.0");
        req["id"] = id;
        req["method"] = method;
        if (!params.isNull())
            req["params"] = params;

        if (cb)
        {
            std::lock_guard<std::mutex> lock(pendingMutex_);
            pendingRequests_[id] = std::move(cb);
        }

        if (!sendRaw(req))
        {
            if (cb)
            {
                std::lock_guard<std::mutex> lock(pendingMutex_);
                pendingRequests_.erase(id);
            }
            return -1;
        }
        return id;
    }

    bool JsonRpcTransport::sendNotification(const std::string &method,
                                            const xell::json::Value &params)
    {
        xell::json::Value note;
        note["jsonrpc"] = std::string("2.0");
        note["method"] = method;
        if (!params.isNull())
            note["params"] = params;
        return sendRaw(note);
    }

    bool JsonRpcTransport::sendResponse(const xell::json::Value &id,
                                        const xell::json::Value &result)
    {
        xell::json::Value resp;
        resp["jsonrpc"] = std::string("2.0");
        resp["id"] = id;
        resp["result"] = result;
        return sendRaw(resp);
    }

    bool JsonRpcTransport::sendErrorResponse(const xell::json::Value &id,
                                             int code,
                                             const std::string &message)
    {
        xell::json::Value resp;
        resp["jsonrpc"] = std::string("2.0");
        resp["id"] = id;
        xell::json::Value err;
        err["code"] = static_cast<int64_t>(code);
        err["message"] = message;
        resp["error"] = std::move(err);
        return sendRaw(resp);
    }

    size_t JsonRpcTransport::poll()
    {
        std::deque<xell::json::Value> batch;
        {
            std::lock_guard<std::mutex> lock(queueMutex_);
            batch.swap(incomingQueue_);
        }

        size_t processed = batch.size();
        for (const auto &msg : batch)
        {
            if (onRawMessage_)
            {
                onRawMessage_(msg);
                continue;
            }

            bool hasId = msg.has("id") && !msg["id"].isNull();
            bool hasMethod = msg.has("method") && msg["method"].isString();

            if (hasId && !hasMethod)
            {
                // Response to our request
                int64_t id = msg["id"].isInt() ? msg["id"].asInt() : -1;
                ResponseCallback cb;
                {
                    std::lock_guard<std::mutex> lock(pendingMutex_);
                    auto it = pendingRequests_.find(id);
                    if (it != pendingRequests_.end())
                    {
                        cb = std::move(it->second);
                        pendingRequests_.erase(it);
                    }
                }
                if (cb)
                    cb(msg["result"], msg["error"]);
            }
            else if (hasId && hasMethod)
            {
                // Server-initiated request
                if (onServerRequest_)
                    onServerRequest_(msg["id"], msg["method"].asString(), msg["params"]);
                else
                    sendErrorResponse(msg["id"], -32601, "Method not supported");
            }
            else if (hasMethod)
            {
                // Notification
                if (onNotification_)
                    onNotification_(msg["method"].asString(), msg["params"]);
            }
        }

        if (disconnectedEventPending_.exchange(false) && onDisconnect_)
            onDisconnect_();

        return processed;
    }

    void JsonRpcTransport::readerLoop()
    {
        std::string buffer;
        char chunk[8192];

        while (!stopRequested_.load())
        {
            ptrdiff_t n = pipe_.readStdout(chunk, sizeof(chunk));
            if (n <= 0)
                break;

            buffer.append(chunk, static_cast<size_t>(n));

            // Parse all complete Content-Length frames in buffer
            while (true)
            {
                size_t headerEnd = buffer.find("\r\n\r\n");
                size_t sepLen = 4;
                if (headerEnd == std::string::npos)
                {
                    headerEnd = buffer.find("\n\n");
                    sepLen = 2;
                }
                if (headerEnd == std::string::npos)
                    break;

                std::string headers = buffer.substr(0, headerEnd);
                size_t contentLength = 0;
                bool foundLen = false;

                size_t pos = 0;
                while (pos < headers.size())
                {
                    size_t eol = headers.find('\n', pos);
                    if (eol == std::string::npos)
                        eol = headers.size();
                    std::string line = headers.substr(pos, eol - pos);
                    if (!line.empty() && line.back() == '\r')
                        line.pop_back();

                    std::string lower = line;
                    std::transform(lower.begin(), lower.end(), lower.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

                    const std::string key = "content-length:";
                    if (lower.rfind(key, 0) == 0)
                    {
                        std::string numStr = line.substr(key.size());
                        size_t first = numStr.find_first_not_of(" \t");
                        if (first != std::string::npos)
                        {
                            try
                            {
                                contentLength = static_cast<size_t>(std::stoull(numStr.substr(first)));
                                foundLen = true;
                            }
                            catch (...)
                            {
                                foundLen = false;
                            }
                        }
                    }
                    pos = eol + 1;
                }

                if (!foundLen)
                {
                    // Malformed header — discard up to headerEnd + sepLen
                    buffer.erase(0, headerEnd + sepLen);
                    continue;
                }

                size_t bodyStart = headerEnd + sepLen;
                if (buffer.size() < bodyStart + contentLength)
                    break; // Wait for more bytes

                std::string body = buffer.substr(bodyStart, contentLength);
                buffer.erase(0, bodyStart + contentLength);

                try
                {
                    xell::json::Value msg = xell::json::parse(body);
                    std::lock_guard<std::mutex> lock(queueMutex_);
                    incomingQueue_.push_back(std::move(msg));
                }
                catch (...)
                {
                    // Ignore invalid JSON payload
                }
            }
        }

        if (!stopRequested_.load())
            disconnectedEventPending_.store(true);
    }

} // namespace xterm
