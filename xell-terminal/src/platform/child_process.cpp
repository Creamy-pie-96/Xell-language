// child_process.cpp — see child_process.hpp.
#include "child_process.hpp"

#include <chrono>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#include <algorithm>
#include <condition_variable>
#include <deque>
#include "shell/shell_runner.hpp" // xell::findPosixShell, winproc helpers
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace xterm
{
#ifdef _WIN32
    // ---- Windows ------------------------------------------------------------
    // Each output pipe is drained by a thread into a queue; reads wait on it.
    struct PipeQueue
    {
        std::mutex m;
        std::condition_variable cv;
        std::string data;
        bool eof = false;
        std::atomic<bool> discard{false};
        std::thread reader;

        void run(HANDLE h)
        {
            reader = std::thread([this, h]()
                                 {
                char buf[4096];
                DWORD n = 0;
                while (ReadFile(h, buf, sizeof(buf), &n, nullptr) && n > 0)
                {
                    if (discard.load())
                        continue;
                    std::lock_guard<std::mutex> lk(m);
                    data.append(buf, n);
                    cv.notify_all();
                }
                CloseHandle(h);
                std::lock_guard<std::mutex> lk(m);
                eof = true;
                cv.notify_all(); });
        }

        std::ptrdiff_t read(char *out, std::size_t len, int timeoutMs)
        {
            std::unique_lock<std::mutex> lk(m);
            auto ready = [this]
            { return !data.empty() || eof; };
            if (timeoutMs < 0)
                cv.wait(lk, ready);
            else if (!cv.wait_for(lk, std::chrono::milliseconds(timeoutMs), ready))
                return 0;
            if (data.empty())
                return -1; // eof
            std::size_t n = data.size() < len ? data.size() : len;
            data.copy(out, n);
            data.erase(0, n);
            return static_cast<std::ptrdiff_t>(n);
        }

        void join()
        {
            if (reader.joinable())
                reader.join();
        }
    };

    struct ChildProcess::Impl
    {
        HANDLE process = nullptr;
        HANDLE job = nullptr;
        HANDLE stdinWrite = nullptr;
        PipeQueue out, err;
        bool hasOut = false, hasErr = false;
    };

    ChildProcess::~ChildProcess()
    {
        if (!impl_)
            return;
        if (started_ && !reaped_)
            killTree();
        closeIn();
        if (impl_->hasOut)
            impl_->out.join();
        if (impl_->hasErr)
            impl_->err.join();
        if (impl_->process)
            CloseHandle(impl_->process);
        if (impl_->job)
            CloseHandle(impl_->job);
    }

    bool ChildProcess::start(const Options &o)
    {
        using namespace xell::winproc;
        if (started_ || o.argv.empty())
            return false;
        impl_ = std::make_unique<Impl>();

        std::vector<std::string> argv = o.argv;
        std::string low = lower(argv[0]);
        if (low == "/bin/sh" || low == "sh")
        {
            std::string sh = xell::findPosixShell();
            if (sh.empty())
                return false;
            argv[0] = sh;
        }
        std::string path = std::getenv("PATH") ? std::getenv("PATH") : "";
        std::string exe = resolveProgram(argv[0], path);
        if (exe.empty())
            return false;
        std::string cmdline = quoteArg(exe);
        for (std::size_t i = 1; i < argv.size(); ++i)
            cmdline += " " + quoteArg(argv[i]);

        SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        HANDLE inR = nullptr, outW = nullptr, errW = nullptr, outR = nullptr, errR = nullptr;
        std::vector<HANDLE> childEnds;
        auto nul = [&](DWORD access)
        {
            HANDLE h = CreateFileW(L"NUL", access, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
            childEnds.push_back(h);
            return h;
        };
        auto closeAll = [&]()
        {
            for (HANDLE h : childEnds)
                if (h && h != INVALID_HANDLE_VALUE)
                    CloseHandle(h);
            childEnds.clear();
        };

        if (o.pipeStdin)
        {
            CreatePipe(&inR, &impl_->stdinWrite, &sa, 0);
            SetHandleInformation(impl_->stdinWrite, HANDLE_FLAG_INHERIT, 0);
            childEnds.push_back(inR);
        }
        else
            inR = nul(GENERIC_READ);

        if (o.captureStdout)
        {
            CreatePipe(&outR, &outW, &sa, 0);
            SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);
            childEnds.push_back(outW);
        }
        else
            outW = nul(GENERIC_WRITE);

        if (o.mergeStderr && o.captureStdout)
            errW = outW;
        else if (o.captureStderr && !o.mergeStderr)
        {
            CreatePipe(&errR, &errW, &sa, 0);
            SetHandleInformation(errR, HANDLE_FLAG_INHERIT, 0);
            childEnds.push_back(errW);
        }
        else
            errW = nul(GENERIC_WRITE);

        std::vector<HANDLE> inherit;
        for (HANDLE h : {inR, outW, errW})
            if (h && h != INVALID_HANDLE_VALUE && std::find(inherit.begin(), inherit.end(), h) == inherit.end())
                inherit.push_back(h);
        SIZE_T attrSize = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
        std::vector<unsigned char> attrBuf(attrSize);
        auto attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
        bool haveAttrs = InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize) &&
                         UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit.data(),
                                                   inherit.size() * sizeof(HANDLE), nullptr, nullptr);

        STARTUPINFOEXW si{};
        si.StartupInfo.cb = sizeof(si);
        si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput = inR;
        si.StartupInfo.hStdOutput = outW;
        si.StartupInfo.hStdError = errW;
        if (haveAttrs)
            si.lpAttributeList = attrs;

        std::wstring wcmd = widen(cmdline), wexe = widen(exe), wcwd = widen(o.cwd);
        impl_->job = CreateJobObjectW(nullptr, nullptr);
        if (impl_->job)
        {
            // Closing our handle (e.g. the IDE exits) ends the whole tree.
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
            li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(impl_->job, JobObjectExtendedLimitInformation, &li, sizeof(li));
        }
        PROCESS_INFORMATION pi{};
        BOOL ok = CreateProcessW(wexe.c_str(), &wcmd[0], nullptr, nullptr, TRUE,
                                 CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT |
                                     (haveAttrs ? EXTENDED_STARTUPINFO_PRESENT : 0),
                                 nullptr, wcwd.empty() ? nullptr : wcwd.c_str(), &si.StartupInfo, &pi);
        if (haveAttrs)
            DeleteProcThreadAttributeList(attrs);
        closeAll();
        if (!ok)
        {
            if (impl_->stdinWrite)
                CloseHandle(impl_->stdinWrite), impl_->stdinWrite = nullptr;
            if (outR)
                CloseHandle(outR);
            if (errR)
                CloseHandle(errR);
            return false;
        }
        if (impl_->job)
            AssignProcessToJobObject(impl_->job, pi.hProcess);
        ResumeThread(pi.hThread);
        CloseHandle(pi.hThread);
        impl_->process = pi.hProcess;
        pid_ = pi.dwProcessId;
        if (outR)
        {
            impl_->hasOut = true;
            impl_->out.run(outR);
        }
        if (errR)
        {
            impl_->hasErr = true;
            impl_->err.run(errR);
        }
        stdinOpen_ = impl_->stdinWrite != nullptr;
        started_ = true;
        return true;
    }

    std::ptrdiff_t ChildProcess::readOut(char *buf, std::size_t len, int timeoutMs)
    {
        return impl_ && impl_->hasOut ? impl_->out.read(buf, len, timeoutMs) : -1;
    }

    std::ptrdiff_t ChildProcess::readErr(char *buf, std::size_t len, int timeoutMs)
    {
        return impl_ && impl_->hasErr ? impl_->err.read(buf, len, timeoutMs) : -1;
    }

    void ChildProcess::discardErr()
    {
        if (impl_ && impl_->hasErr)
        {
            impl_->err.discard = true;
            std::lock_guard<std::mutex> lk(impl_->err.m);
            impl_->err.data.clear();
        }
    }

    bool ChildProcess::writeIn(const char *data, std::size_t len)
    {
        std::lock_guard<std::mutex> lk(inMutex_);
        if (!impl_ || !impl_->stdinWrite)
            return false;
        while (len > 0)
        {
            DWORD n = 0;
            if (!WriteFile(impl_->stdinWrite, data, static_cast<DWORD>(len), &n, nullptr) || n == 0)
                return false;
            data += n;
            len -= n;
        }
        return true;
    }

    void ChildProcess::closeIn()
    {
        std::lock_guard<std::mutex> lk(inMutex_);
        if (impl_ && impl_->stdinWrite)
        {
            CloseHandle(impl_->stdinWrite);
            impl_->stdinWrite = nullptr;
        }
        stdinOpen_ = false;
    }

    bool ChildProcess::tryWait(int &code)
    {
        if (!started_)
            return false;
        if (!reaped_)
        {
            if (WaitForSingleObject(impl_->process, 0) != WAIT_OBJECT_0)
                return false;
            DWORD c = 0;
            GetExitCodeProcess(impl_->process, &c);
            exitCode_ = static_cast<int>(c);
            reaped_ = true;
        }
        code = exitCode_;
        return true;
    }

    int ChildProcess::wait()
    {
        if (!started_)
            return -1;
        if (!reaped_)
            WaitForSingleObject(impl_->process, INFINITE);
        int code = -1;
        tryWait(code);
        return code;
    }

    void ChildProcess::killTree()
    {
        if (!started_ || reaped_)
            return;
        if (impl_->job)
            TerminateJobObject(impl_->job, 1);
        TerminateProcess(impl_->process, 1);
    }

    std::vector<std::string> ChildProcess::shellArgv(const std::string &command)
    {
        std::string sh = xell::findPosixShell();
        if (!sh.empty())
            return {sh, "-c", command};
        const char *comspec = std::getenv("COMSPEC");
        return {comspec && *comspec ? comspec : "cmd.exe", "/d", "/c", command};
    }

#else
    // ---- POSIX --------------------------------------------------------------
    struct ChildProcess::Impl
    {
        int in = -1, out = -1, err = -1;
        std::thread errDrain; // discardErr()
    };

    ChildProcess::~ChildProcess()
    {
        if (!impl_)
            return;
        if (started_ && !reaped_)
        {
            killTree();
            wait();
        }
        closeIn();
        if (impl_->errDrain.joinable())
            impl_->errDrain.join(); // ends at EOF: the tree is gone
        if (impl_->out >= 0)
            ::close(impl_->out);
        if (impl_->err >= 0)
            ::close(impl_->err);
    }

    bool ChildProcess::start(const Options &o)
    {
        if (started_ || o.argv.empty())
            return false;
        impl_ = std::make_unique<Impl>();
        int inP[2] = {-1, -1}, outP[2] = {-1, -1}, errP[2] = {-1, -1}, execP[2] = {-1, -1};
        auto closeP = [](int p[2])
        {
            for (int i = 0; i < 2; ++i)
                if (p[i] >= 0)
                    ::close(p[i]), p[i] = -1;
        };
        bool ok = (!o.pipeStdin || ::pipe(inP) == 0) && (!o.captureStdout || ::pipe(outP) == 0) &&
                  (o.mergeStderr || !o.captureStderr || ::pipe(errP) == 0) && ::pipe(execP) == 0;
        if (!ok)
        {
            closeP(inP), closeP(outP), closeP(errP), closeP(execP);
            return false;
        }
        ::fcntl(execP[1], F_SETFD, FD_CLOEXEC);

        std::vector<char *> args;
        for (auto &a : o.argv)
            args.push_back(const_cast<char *>(a.c_str()));
        args.push_back(nullptr);

        pid_t pid = ::fork();
        if (pid < 0)
        {
            closeP(inP), closeP(outP), closeP(errP), closeP(execP);
            return false;
        }
        if (pid == 0)
        {
            ::setsid(); // own process group: killTree() reaches descendants
            int devnull = ::open("/dev/null", O_RDWR);
            ::dup2(o.pipeStdin ? inP[0] : devnull, STDIN_FILENO);
            ::dup2(o.captureStdout ? outP[1] : devnull, STDOUT_FILENO);
            if (o.mergeStderr)
                ::dup2(o.captureStdout ? outP[1] : devnull, STDERR_FILENO);
            else
                ::dup2(o.captureStderr ? errP[1] : devnull, STDERR_FILENO);
            closeP(inP), closeP(outP), closeP(errP);
            ::close(execP[0]);
            if (devnull > STDERR_FILENO)
                ::close(devnull);
            if (!o.cwd.empty() && ::chdir(o.cwd.c_str()) != 0)
                _exit(127);
            ::execvp(args[0], args.data());
            int e = errno;
            ssize_t w = ::write(execP[1], &e, sizeof(e));
            (void)w;
            _exit(127);
        }
        ::close(execP[1]);
        int childErr = 0;
        ssize_t n = ::read(execP[0], &childErr, sizeof(childErr));
        ::close(execP[0]);
        if (inP[0] >= 0)
            ::close(inP[0]);
        if (outP[1] >= 0)
            ::close(outP[1]);
        if (errP[1] >= 0)
            ::close(errP[1]);
        impl_->in = inP[1];
        impl_->out = outP[0];
        impl_->err = errP[0];
        pid_ = pid;
        started_ = true;
        stdinOpen_ = impl_->in >= 0;
        if (n == static_cast<ssize_t>(sizeof(childErr)))
        {
            wait(); // exec failed: behave like a missing program
            return false;
        }
        return true;
    }

    static std::ptrdiff_t readFd(int fd, char *buf, std::size_t len, int timeoutMs)
    {
        if (fd < 0)
            return -1;
        pollfd p{fd, POLLIN, 0};
        int r;
        do
            r = ::poll(&p, 1, timeoutMs);
        while (r < 0 && errno == EINTR);
        if (r == 0)
            return 0;
        ssize_t n;
        do
            n = ::read(fd, buf, len);
        while (n < 0 && errno == EINTR);
        return n > 0 ? n : -1;
    }

    std::ptrdiff_t ChildProcess::readOut(char *buf, std::size_t len, int timeoutMs)
    {
        return impl_ ? readFd(impl_->out, buf, len, timeoutMs) : -1;
    }

    std::ptrdiff_t ChildProcess::readErr(char *buf, std::size_t len, int timeoutMs)
    {
        return impl_ ? readFd(impl_->err, buf, len, timeoutMs) : -1;
    }

    void ChildProcess::discardErr()
    {
        if (!impl_ || impl_->err < 0 || impl_->errDrain.joinable())
            return;
        int fd = impl_->err;
        impl_->errDrain = std::thread([fd]()
                                      {
            char b[4096];
            while (readFd(fd, b, sizeof(b), -1) > 0)
            {
            } });
    }

    bool ChildProcess::writeIn(const char *data, std::size_t len)
    {
        std::lock_guard<std::mutex> lk(inMutex_);
        if (!impl_ || impl_->in < 0)
            return false;
        while (len > 0)
        {
            ssize_t n = ::write(impl_->in, data, len);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                return false;
            data += n;
            len -= static_cast<std::size_t>(n);
        }
        return true;
    }

    void ChildProcess::closeIn()
    {
        std::lock_guard<std::mutex> lk(inMutex_);
        if (impl_ && impl_->in >= 0)
        {
            ::close(impl_->in);
            impl_->in = -1;
        }
        stdinOpen_ = false;
    }

    static int decodeStatus(int status)
    {
        return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    }

    bool ChildProcess::tryWait(int &code)
    {
        if (!started_)
            return false;
        if (!reaped_)
        {
            int status = 0;
            pid_t r = ::waitpid(static_cast<pid_t>(pid_), &status, WNOHANG);
            if (r == 0)
                return false;
            exitCode_ = r > 0 ? decodeStatus(status) : -1;
            reaped_ = true;
        }
        code = exitCode_;
        return true;
    }

    int ChildProcess::wait()
    {
        if (!started_)
            return -1;
        if (!reaped_)
        {
            int status = 0;
            pid_t r;
            do
                r = ::waitpid(static_cast<pid_t>(pid_), &status, 0);
            while (r < 0 && errno == EINTR);
            exitCode_ = r > 0 ? decodeStatus(status) : -1;
            reaped_ = true;
        }
        return exitCode_;
    }

    void ChildProcess::killTree()
    {
        if (!started_ || reaped_)
            return;
        pid_t pid = static_cast<pid_t>(pid_);
        ::kill(-pid, SIGTERM);
        ::kill(pid, SIGTERM);
        for (int i = 0; i < 10; ++i) // up to 50ms grace
        {
            int code;
            if (tryWait(code))
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        ::kill(-pid, SIGKILL);
        if (!reaped_)
            ::kill(pid, SIGKILL);
    }

    std::vector<std::string> ChildProcess::shellArgv(const std::string &command)
    {
        return {"/bin/sh", "-c", command};
    }
#endif

    // ---- shared -------------------------------------------------------------
    ChildProcess::ChildProcess() = default;

    std::int64_t ChildProcess::currentPid()
    {
#ifdef _WIN32
        return static_cast<std::int64_t>(GetCurrentProcessId());
#else
        return static_cast<std::int64_t>(::getpid());
#endif
    }

    int ChildProcess::runShell(const std::string &command, const std::string &input,
                               std::string &out, std::string *err, const std::string &cwd)
    {
        out.clear();
        if (err)
            err->clear();
        ChildProcess p;
        Options o;
        o.argv = shellArgv(command);
        o.cwd = cwd;
        o.pipeStdin = true;
        o.mergeStderr = (err == nullptr);
        o.captureStderr = (err != nullptr);
        if (!p.start(o))
            return -1;
        // Feed stdin from a thread so a chatty child can't deadlock us.
        std::thread feeder([&p, &input]()
                           {
            if (!input.empty())
                p.writeIn(input);
            p.closeIn(); });
        std::thread errReader;
        if (err)
            errReader = std::thread([&p, err]()
                                    {
                char b[4096];
                std::ptrdiff_t n;
                while ((n = p.readErr(b, sizeof(b), -1)) > 0)
                    err->append(b, static_cast<std::size_t>(n)); });
        char buf[4096];
        std::ptrdiff_t n;
        while ((n = p.readOut(buf, sizeof(buf), -1)) > 0)
            out.append(buf, static_cast<std::size_t>(n));
        feeder.join();
        if (errReader.joinable())
            errReader.join();
        return p.wait();
    }
} // namespace xterm
