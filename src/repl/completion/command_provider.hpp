#pragma once

// =============================================================================
// command_provider.hpp — Command names: executables on PATH + REPL builtins
// =============================================================================
// The PATH scan is cached and redone when PATH changes or after a while (so
// newly installed programs show up). On Windows the PATHEXT extensions are
// recognised and dropped ("python.exe" completes as "python").
// =============================================================================

#include "provider.hpp"
#include <chrono>
#include <filesystem>
#include <set>
#include <system_error>

namespace xell
{
namespace completion
{

    class CommandProvider : public ICompletionProvider
    {
    public:
        /// Extra command names that are not files (cd, pwd, run, ...).
        void setBuiltins(std::vector<std::string> names) { builtins_ = std::move(names); }

        void complete(const CompletionContext &ctx, std::vector<Candidate> &out) override
        {
            refreshIfStale();
            for (const auto &b : builtins_)
                if (platform::startsWith(b, ctx.current, false))
                    out.push_back({b, b, CandidateKind::Executable});
            // std::set is sorted: jump to the first possible match.
            auto it = platform::kCaseInsensitivePaths ? commands_.begin() : commands_.lower_bound(ctx.current);
            for (; it != commands_.end(); ++it)
            {
                if (!platform::startsWith(*it, ctx.current, platform::kCaseInsensitivePaths))
                {
                    if (!platform::kCaseInsensitivePaths)
                        break; // sorted: no more matches
                    continue;
                }
                out.push_back({*it, *it, CandidateKind::Executable});
            }
        }

        /// Is `name` a command on PATH? (Uses the same cache.)
        bool has(const std::string &name)
        {
            refreshIfStale();
            return commands_.count(name) > 0;
        }

    private:
        std::vector<std::string> builtins_;
        std::set<std::string> commands_;
        std::string scannedPath_;
        std::chrono::steady_clock::time_point scannedAt_{};
        bool scanned_ = false;

        void refreshIfStale()
        {
            const char *p = std::getenv("PATH");
            std::string path = p ? p : "";
            auto now = std::chrono::steady_clock::now();
            if (scanned_ && path == scannedPath_ && now - scannedAt_ < std::chrono::seconds(30))
                return;
            scanned_ = true;
            scannedPath_ = path;
            scannedAt_ = now;
            commands_.clear();

            namespace fs = std::filesystem;
#ifdef _WIN32
            std::vector<std::string> exts;
            {
                const char *pe = std::getenv("PATHEXT");
                std::string s = pe ? pe : ".COM;.EXE;.BAT;.CMD";
                size_t start = 0;
                while (start < s.size())
                {
                    size_t end = s.find(';', start);
                    if (end == std::string::npos)
                        end = s.size();
                    std::string e = s.substr(start, end - start);
                    for (char &ch : e)
                        ch = platform::lower(ch);
                    if (!e.empty())
                        exts.push_back(e);
                    start = end + 1;
                }
            }
#endif
            for (const auto &dir : platform::pathDirs())
            {
                std::error_code ec;
                fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
                if (ec)
                    continue;
                for (; it != fs::directory_iterator(); it.increment(ec))
                {
                    if (ec)
                        break;
                    std::error_code ec2;
                    if (it->is_directory(ec2))
                        continue;
#ifdef _WIN32
                    std::string ext = it->path().extension().string();
                    for (char &ch : ext)
                        ch = platform::lower(ch);
                    if (std::find(exts.begin(), exts.end(), ext) == exts.end())
                        continue;
                    commands_.insert(it->path().stem().string());
#else
                    auto perms = it->status(ec2).permissions();
                    if (ec2 || (perms & (fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec)) == fs::perms::none)
                        continue;
                    commands_.insert(it->path().filename().string());
#endif
                }
            }
        }
    };

} // namespace completion
} // namespace xell
