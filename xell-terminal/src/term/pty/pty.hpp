#pragma once

// =============================================================================
// term/pty/pty.hpp — Pseudo-terminal: one long-lived child process
// =============================================================================
// POSIX: forkpty(). Windows: ConPTY (CreatePseudoConsole, Win10 1809+).
// The PTY is a blind pipe: bytes in, bytes out, size changes, process life.
// =============================================================================

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace xterm::term
{

    struct SpawnOptions
    {
        std::string program;           // path or name looked up in PATH
        std::vector<std::string> args; // argv[1..]
        std::string cwd;               // empty = inherit
        /// Extra/overridden environment variables for the child.
        std::vector<std::pair<std::string, std::string>> env;
        int rows = 24;
        int cols = 80;
    };

    class IPty
    {
    public:
        virtual ~IPty() = default;

        virtual bool spawn(const SpawnOptions &opts) = 0;
        virtual void write(const char *data, size_t len) = 0;
        void write(const std::string &s) { write(s.data(), s.size()); }
        /// Read whatever is available, waiting up to timeoutMs (-1 = forever).
        /// Returns "" on timeout or when the child has gone away.
        virtual std::string read(int timeoutMs) = 0;
        virtual void resize(int rows, int cols) = 0;
        virtual bool isAlive() const = 0;
        /// Exit code once the child has exited (-1 while running / unknown).
        virtual int exitCode() const = 0;
        virtual void kill() = 0;

        // --- Informational (tab titles, "process running" prompts) ---
        virtual int childPid() const = 0;
        virtual bool hasForegroundChild() const = 0;
        virtual std::string foregroundProcessName() const = 0;
    };

    /// The platform's PTY implementation.
    std::unique_ptr<IPty> createPty();

} // namespace xterm::term
