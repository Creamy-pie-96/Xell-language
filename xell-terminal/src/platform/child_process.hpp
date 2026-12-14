#pragma once

// =============================================================================
// child_process.hpp — a child program with pipes, on every OS.
//
// Used by the IDE to run Xell programs and helper commands (REPL panel output,
// debugger launch). POSIX: fork/exec in a new process group. Windows:
// CreateProcessW in a job object, so killTree() ends the program and anything
// it started, as killpg() does on POSIX.
//
// Shell commands (shellArgv) run through the POSIX shell on every OS (Git for
// Windows' sh on Windows), so a command line means the same thing everywhere.
// =============================================================================

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace xterm
{
    class ChildProcess
    {
    public:
        struct Options
        {
            std::vector<std::string> argv;
            std::string cwd;
            bool pipeStdin = true;     // false: stdin is the null device
            bool captureStdout = true; // false: stdout goes to the null device
            bool mergeStderr = true;   // stderr joins stdout (readOut)
            bool captureStderr = true; // when not merged: readErr, else null device
        };

        ChildProcess();
        ~ChildProcess();
        ChildProcess(const ChildProcess &) = delete;
        ChildProcess &operator=(const ChildProcess &) = delete;

        bool start(const Options &opts);

        // Read from stdout / stderr, waiting up to timeoutMs (-1: forever).
        // Returns bytes read (>0), 0 when nothing arrived in time, -1 at EOF.
        std::ptrdiff_t readOut(char *buf, std::size_t len, int timeoutMs);
        std::ptrdiff_t readErr(char *buf, std::size_t len, int timeoutMs);

        // Stop caring about stderr: keep draining it in the background so the
        // program never blocks on a full pipe.
        void discardErr();

        bool writeIn(const char *data, std::size_t len);
        bool writeIn(const std::string &s) { return writeIn(s.data(), s.size()); }
        void closeIn();
        bool stdinOpen() const { return stdinOpen_.load(); }

        // Non-blocking: true once the program has exited (code filled in).
        bool tryWait(int &exitCode);
        int wait(); // blocks; exit code (-1 if killed by a signal)

        // Ends the program and everything it started: polite first, then forced.
        void killTree();

        std::int64_t pid() const { return pid_; }
        bool started() const { return started_; }

        static std::int64_t currentPid(); // this process

        // {sh, -c, command} with the POSIX shell for this OS.
        static std::vector<std::string> shellArgv(const std::string &command);

        // Run a shell command to completion. input is written to its stdin.
        // stderr joins stdout when err is null. Returns the exit code
        // (-1 when it could not start).
        static int runShell(const std::string &command, const std::string &input,
                            std::string &out, std::string *err = nullptr,
                            const std::string &cwd = "");

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
        std::int64_t pid_ = 0;
        bool started_ = false;
        bool reaped_ = false;
        int exitCode_ = -1;
        std::atomic<bool> stdinOpen_{false};
        std::mutex inMutex_;
    };
} // namespace xterm
