#pragma once

// =============================================================================
// formatter.hpp — Async CLI code formatter runner
// =============================================================================
// Runs external formatters (clang-format, black, prettier, rustfmt, etc.)
// configured in LanguageRegistry without blocking the SDL render loop.
// =============================================================================

#include <filesystem>
#include <future>
#include <string>
#include <vector>

#include "jsonrpc_transport.hpp"
#include "language_registry.hpp"

namespace xterm
{

    struct FormatResult
    {
        bool success = false;
        std::string filePath;
        std::string formattedText;
        std::string errorMessage;
    };

    class CodeFormatter
    {
    public:
        bool isRunning() const { return inFlight_; }

        /// Launch an async format job for `filePath` with current buffer `content`.
        bool startFormat(const LanguageConfig &lang,
                         const std::string &filePath,
                         const std::string &content)
        {
            if (inFlight_ || lang.formatter.command.empty())
                return false;

            std::vector<std::string> argv;
            argv.reserve(lang.formatter.command.size());
            for (const auto &arg : lang.formatter.command)
            {
                std::string expanded = arg;
                const std::string token = "${file}";
                size_t pos = expanded.find(token);
                if (pos != std::string::npos)
                    expanded.replace(pos, token.size(), filePath);
                argv.push_back(std::move(expanded));
            }

            std::string cwd;
            if (!filePath.empty())
            {
                auto parent = std::filesystem::path(filePath).parent_path();
                if (!parent.empty())
                    cwd = parent.string();
            }

            inFlight_ = true;
            future_ = std::async(std::launch::async,
                                 [argv = std::move(argv), content, filePath, cwd]() -> FormatResult
                                 {
                                     FormatResult res;
                                     res.filePath = filePath;
                                     std::string stdoutOut, stderrOut;
                                     int exitCode = -1;
                                     if (!SubprocessPipe::runAndCapture(argv, content, stdoutOut, stderrOut, exitCode, cwd))
                                     {
                                         res.errorMessage = "Failed to spawn formatter: " + argv[0];
                                         return res;
                                     }
                                     if (exitCode != 0)
                                     {
                                         res.errorMessage = stderrOut.empty()
                                                                ? ("Formatter exited with code " + std::to_string(exitCode))
                                                                : stderrOut;
                                         return res;
                                     }
                                     res.success = true;
                                     res.formattedText = std::move(stdoutOut);
                                     return res;
                                 });
            return true;
        }

        /// Non-blocking poll on the main thread. Returns true when a job finished.
        bool poll(FormatResult &outResult)
        {
            if (!inFlight_ || !future_.valid())
                return false;
            if (future_.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
                return false;
            outResult = future_.get();
            inFlight_ = false;
            return true;
        }

    private:
        bool inFlight_ = false;
        std::future<FormatResult> future_;
    };

} // namespace xterm
