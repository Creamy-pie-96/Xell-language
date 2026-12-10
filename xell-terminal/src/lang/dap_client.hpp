#pragma once

// =============================================================================
// dap_client.hpp — Debug Adapter Protocol (DAP) client
// =============================================================================
// Reuses JsonRpcTransport (Content-Length framing) to talk to standard debug
// adapters (codelldb, debugpy, js-debug, dlv, etc.) and stream stack frames,
// variables, and output events into the IDE's CALL STACK, VARIABLES, and
// TIMELINE tabs.
// =============================================================================

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "jsonrpc_transport.hpp"
#include "language_registry.hpp"

namespace xterm
{

    struct DapStackFrame
    {
        int64_t id = 0;
        std::string name;
        std::string sourcePath;
        int line = 0;   // 1-based
        int column = 0; // 1-based
    };

    struct DapVariable
    {
        std::string name;
        std::string value;
        std::string type;
        std::string scope; // e.g. "Locals", "Globals"
        int64_t variablesReference = 0;
    };

    struct DapStoppedState
    {
        std::string reason; // "breakpoint", "step", "entry", etc.
        int64_t threadId = 1;
        std::string filePath;
        int line = 0; // 1-based
        std::vector<DapStackFrame> frames;
        std::vector<DapVariable> variables;
    };

    class DapClient
    {
    public:
        using StoppedHandler = std::function<void(const DapStoppedState &state)>;
        using OutputHandler = std::function<void(const std::string &category, const std::string &text)>;
        using TerminatedHandler = std::function<void()>;

        DapClient() = default;
        ~DapClient() { stop(); }

        DapClient(const DapClient &) = delete;
        DapClient &operator=(const DapClient &) = delete;

        bool start(const LanguageConfig &cfg,
                   const std::string &programPath,
                   const std::string &cwd,
                   const std::string &sourceFilePath,
                   const std::vector<int> &initialBreakpoints1Based);

        void stop();
        bool isRunning() const { return transport_.isRunning(); }

        void setBreakpoints(const std::string &filePath, const std::vector<int> &lines1Based);
        void sendContinue();
        void sendStepOver();
        void sendStepInto();
        void sendStepOut();

        size_t poll() { return transport_.poll(); }

        void setStoppedHandler(StoppedHandler h) { onStopped_ = std::move(h); }
        void setOutputHandler(OutputHandler h) { onOutput_ = std::move(h); }
        void setTerminatedHandler(TerminatedHandler h) { onTerminated_ = std::move(h); }

    private:
        using ResponseCb = std::function<void(bool success, const xell::json::Value &body)>;

        JsonRpcTransport transport_;
        std::atomic<int64_t> seq_{1};
        std::unordered_map<int64_t, ResponseCb> pending_;

        std::string adapterType_;
        std::string programPath_;
        std::string cwd_;
        std::string sourceFilePath_;
        std::vector<int> initialBreakpoints_;
        int64_t activeThreadId_ = 1;
        bool configDoneSent_ = false;

        StoppedHandler onStopped_;
        OutputHandler onOutput_;
        TerminatedHandler onTerminated_;

        int64_t sendDapRequest(const std::string &command,
                               const xell::json::Value &arguments,
                               ResponseCb cb = nullptr);

        void handleRawMessage(const xell::json::Value &msg);
        void handleEvent(const std::string &event, const xell::json::Value &body);
        void fetchStoppedDetails(const std::string &reason, int64_t threadId);
    };

} // namespace xterm
