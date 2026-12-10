#pragma once

// =============================================================================
// jsonrpc_transport.hpp — Subprocess pipe & Content-Length JSON-RPC 2.0
// =============================================================================
// Shared transport layer for both LSP (Layer 2) and DAP (Layer 3):
//   - Cross-platform child process spawning with stdin/stdout pipes (no shell)
//   - Background reader thread parsing `Content-Length: <N>\r\n\r\n<JSON>`
//   - Thread-safe incoming queue drained on the main UI thread via poll()
//   - One-shot runAndCapture() helper for CLI formatters
// =============================================================================

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "common/json.hpp"

namespace xterm
{

    // ─── Cross-platform child process with stdin/stdout pipes ────────────────

    class SubprocessPipe
    {
    public:
        SubprocessPipe() = default;
        ~SubprocessPipe() { stop(); }

        SubprocessPipe(const SubprocessPipe &) = delete;
        SubprocessPipe &operator=(const SubprocessPipe &) = delete;

        bool start(const std::vector<std::string> &argv,
                   const std::string &cwd = "",
                   bool captureStderr = false);

        void stop();

        bool isRunning() const { return running_.load(); }

        /// Thread-safe write of all bytes to child stdin.
        bool writeAll(const char *data, size_t len);
        bool writeAll(const std::string &s) { return writeAll(s.data(), s.size()); }

        /// Close child stdin (signals EOF to child, e.g. for formatters).
        void closeStdin();

        /// Blocking read from child stdout. Returns bytes read, 0 on EOF, -1 on error.
        ptrdiff_t readStdout(char *buf, size_t maxLen);

        /// Blocking read from child stderr (only valid if captureStderr=true).
        ptrdiff_t readStderr(char *buf, size_t maxLen);

        /// Wait for child process to exit and return exit code.
        int waitForExit();

        /// Run a command synchronously, feed stdinData, capture stdout/stderr.
        static bool runAndCapture(const std::vector<std::string> &argv,
                                  const std::string &stdinData,
                                  std::string &stdoutOut,
                                  std::string &stderrOut,
                                  int &exitCode,
                                  const std::string &cwd = "");

    private:
        std::atomic<bool> running_{false};
        std::mutex writeMutex_;

#ifdef _WIN32
        void *processHandle_ = nullptr;
        void *stdinWrite_ = nullptr;
        void *stdoutRead_ = nullptr;
        void *stderrRead_ = nullptr;
#else
        int pid_ = -1;
        int stdinFd_ = -1;
        int stdoutFd_ = -1;
        int stderrFd_ = -1;
#endif
    };

    // ─── Content-Length JSON-RPC 2.0 Transport ───────────────────────────────

    class JsonRpcTransport
    {
    public:
        using ResponseCallback = std::function<void(const xell::json::Value &result,
                                                    const xell::json::Value &error)>;
        using NotificationHandler = std::function<void(const std::string &method,
                                                       const xell::json::Value &params)>;
        using ServerRequestHandler = std::function<void(const xell::json::Value &id,
                                                        const std::string &method,
                                                        const xell::json::Value &params)>;
        using RawMessageHandler = std::function<void(const xell::json::Value &msg)>;

        JsonRpcTransport() = default;
        ~JsonRpcTransport() { stop(); }

        JsonRpcTransport(const JsonRpcTransport &) = delete;
        JsonRpcTransport &operator=(const JsonRpcTransport &) = delete;

        bool start(const std::vector<std::string> &argv, const std::string &cwd = "");
        void stop();

        bool isRunning() const { return pipe_.isRunning(); }

        /// Send a JSON-RPC 2.0 request. Returns request id (>0), or -1 on write error.
        int64_t sendRequest(const std::string &method,
                            const xell::json::Value &params,
                            ResponseCallback cb = nullptr);

        /// Send a JSON-RPC 2.0 notification (no id).
        bool sendNotification(const std::string &method,
                              const xell::json::Value &params);

        /// Send a JSON-RPC 2.0 response to a server-initiated request.
        bool sendResponse(const xell::json::Value &id,
                          const xell::json::Value &result);

        /// Send a JSON-RPC 2.0 error response to a server-initiated request.
        bool sendErrorResponse(const xell::json::Value &id,
                               int code,
                               const std::string &message);

        /// Send an arbitrary JSON object with Content-Length framing (used by DAP).
        bool sendRaw(const xell::json::Value &msg);

        /// Drain incoming messages on the main UI thread. Returns number of messages processed.
        size_t poll();

        void setNotificationHandler(NotificationHandler h) { onNotification_ = std::move(h); }
        void setServerRequestHandler(ServerRequestHandler h) { onServerRequest_ = std::move(h); }
        void setRawMessageHandler(RawMessageHandler h) { onRawMessage_ = std::move(h); }
        void setDisconnectHandler(std::function<void()> h) { onDisconnect_ = std::move(h); }

    private:
        SubprocessPipe pipe_;
        std::thread readerThread_;
        std::atomic<bool> stopRequested_{false};
        std::atomic<bool> disconnectedEventPending_{false};

        std::atomic<int64_t> nextId_{1};
        std::mutex pendingMutex_;
        std::unordered_map<int64_t, ResponseCallback> pendingRequests_;

        std::mutex queueMutex_;
        std::deque<xell::json::Value> incomingQueue_;

        NotificationHandler onNotification_;
        ServerRequestHandler onServerRequest_;
        RawMessageHandler onRawMessage_;
        std::function<void()> onDisconnect_;

        void readerLoop();
    };

} // namespace xterm
