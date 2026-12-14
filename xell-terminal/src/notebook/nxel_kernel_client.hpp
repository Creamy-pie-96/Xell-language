#pragma once

#include <atomic>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace xterm
{
    enum class KernelState
    {
        Idle,
        Starting,
        Running,
        Error,
        Dead
    };

    struct KernelResponse
    {
        std::string cellId;
        std::string status; // "ok", "error", "reset_ok", "shutdown_ok", "input_request"
        std::string stdoutText;
        std::string stderrText;
        std::string resultText;
        std::string promptText;
        int executionCount = -1;
    };

    class NxelKernelClient
    {
    public:
        NxelKernelClient() = default;
        ~NxelKernelClient();

        NxelKernelClient(const NxelKernelClient &) = delete;
        NxelKernelClient &operator=(const NxelKernelClient &) = delete;

        bool start();
        void stop();
        bool execute(const std::string &cellId, const std::string &code);
        bool sendInputReply(const std::string &text);
        bool reset();
        void interruptAndRestart();

        bool pollResponse(KernelResponse &out);
        KernelState state() const { return state_.load(); }
        bool isRunning() const { return state_.load() == KernelState::Running; }
        std::string lastError() const;

    private:
        std::atomic<KernelState> state_{KernelState::Dead};
        int inFd_ = -1;  // parent writes to child stdin
        int outFd_ = -1; // parent reads from child stdout
        int pid_ = -1;

        std::thread readerThread_;
        std::atomic<bool> stopReader_{false};

        mutable std::mutex queueMutex_;
        std::deque<KernelResponse> responses_;
        std::string lastError_;

        std::mutex writeMutex_;

        void readerLoop();
        bool writeLine(const std::string &line);
        static std::string findXellBinary();
    };
} // namespace xterm
