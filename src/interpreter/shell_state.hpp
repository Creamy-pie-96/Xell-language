#pragma once

// =============================================================================
// ShellState — shared state for shell-mode features (set_e, exit codes, etc.)
// =============================================================================

#include <atomic>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace xell
{

    struct ShellState
    {
        std::atomic<bool> exitOnError{false}; // set_e() mode
        std::atomic<int> lastExitCode{0};     // last run() exit code
        mutable std::mutex mu;
        std::unordered_map<std::string, std::string> aliases;
        std::vector<std::string> history;
        std::vector<std::pair<int64_t, std::string>> bgJobs;

        std::string expandAlias(const std::string &cmd) const
        {
            if (cmd.empty())
                return cmd;
            size_t start = cmd.find_first_not_of(" \t");
            if (start == std::string::npos)
                return cmd;
            size_t end = cmd.find_first_of(" \t", start);
            std::string first = (end == std::string::npos) ? cmd.substr(start) : cmd.substr(start, end - start);
            std::lock_guard<std::mutex> lock(mu);
            if (aliases.empty())
                return cmd;
            auto it = aliases.find(first);
            if (it == aliases.end())
                return cmd;
            std::string rest = (end == std::string::npos) ? "" : cmd.substr(end);
            return cmd.substr(0, start) + it->second + rest;
        }
    };

} // namespace xell
