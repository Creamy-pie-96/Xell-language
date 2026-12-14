#pragma once

// =============================================================================
// path_provider.hpp — File and directory names
// =============================================================================
// "Doc"        -> "Documents/"          (directories end with a separator)
// "~/pro"      -> "~/projects/"         (~ is kept as typed)
// ".con"       -> ".config/"            (hidden entries only for a "." prefix)
// "src/re"     -> "src/repl/", "src/readme.md"
// Case-insensitive on Windows. Uses std::filesystem only.
// =============================================================================

#include "provider.hpp"
#include <filesystem>
#include <system_error>

namespace xell
{
namespace completion
{

    class PathProvider : public ICompletionProvider
    {
    public:
        enum class Filter
        {
            Any,
            DirectoriesOnly,
            ExecutablesAndDirectories
        };

        explicit PathProvider(Filter filter = Filter::Any) : filter_(filter) {}

        void complete(const CompletionContext &ctx, std::vector<Candidate> &out) override
        {
            completeWord(ctx.current, filter_, out);
        }

        static void completeWord(const std::string &word, Filter filter, std::vector<Candidate> &out)
        {
            namespace fs = std::filesystem;

            // Split "dir/part" into the typed directory and the name prefix.
            size_t sep = word.find_last_of(kSeparators);
            std::string typedDir = (sep == std::string::npos) ? std::string() : word.substr(0, sep + 1);
            std::string namePrefix = (sep == std::string::npos) ? word : word.substr(sep + 1);

            // Bare "~" completes to the home directory itself.
            if (word == "~")
            {
                out.push_back({"~" + std::string(1, kDefaultSep), "~" + std::string(1, kDefaultSep), CandidateKind::Directory});
                return;
            }

            fs::path listDir = typedDir.empty() ? fs::path(".") : fs::path(expandTilde(typedDir));
            const char dirSep = preferredSep(typedDir);
            const bool showHidden = !namePrefix.empty() && namePrefix[0] == '.';

            if (showHidden && platform::startsWith("..", namePrefix, false))
            {
                std::string v = typedDir + ".." + dirSep;
                out.push_back({v, std::string("..") + dirSep, CandidateKind::Directory});
            }

            std::error_code ec;
            fs::directory_iterator it(listDir, fs::directory_options::skip_permission_denied, ec);
            if (ec)
                return;
            int seen = 0;
            for (; it != fs::directory_iterator(); it.increment(ec))
            {
                if (ec || ++seen > kMaxEntries)
                    break;
                std::string name = it->path().filename().string();
                if (name.empty() || (name[0] == '.' && !showHidden))
                    continue;
                if (!platform::startsWith(name, namePrefix, platform::kCaseInsensitivePaths))
                    continue;

                std::error_code ec2;
                bool isDir = it->is_directory(ec2); // follows symlinks
                if (filter == Filter::DirectoriesOnly && !isDir)
                    continue;
                if (filter == Filter::ExecutablesAndDirectories && !isDir && !isExecutable(*it))
                    continue;

                Candidate c;
                c.kind = isDir ? CandidateKind::Directory : CandidateKind::File;
                c.display = isDir ? name + dirSep : name;
                c.value = typedDir + c.display;
                out.push_back(std::move(c));
            }
        }

    private:
        Filter filter_;

#ifdef _WIN32
        static constexpr const char *kSeparators = "/\\";
        static constexpr char kDefaultSep = '/'; // works everywhere; same results on every OS
#else
        static constexpr const char *kSeparators = "/";
        static constexpr char kDefaultSep = '/';
#endif
        static constexpr int kMaxEntries = 20000;

        /// Keep the separator style the user typed ('/' also works on Windows).
        static char preferredSep(const std::string &typedDir)
        {
            if (!typedDir.empty())
                return typedDir.back();
            return kDefaultSep;
        }

        static std::string expandTilde(const std::string &dir)
        {
            if (dir.size() >= 2 && dir[0] == '~' && (dir[1] == '/' || dir[1] == '\\'))
            {
                std::string home = platform::homeDir();
                if (!home.empty())
                    return home + dir.substr(1);
            }
            return dir;
        }

        static bool isExecutable(const std::filesystem::directory_entry &e)
        {
#ifdef _WIN32
            std::string ext = e.path().extension().string();
            for (char &ch : ext)
                ch = platform::lower(ch);
            return ext == ".exe" || ext == ".bat" || ext == ".cmd" || ext == ".com" || ext == ".ps1";
#else
            std::error_code ec;
            auto perms = e.status(ec).permissions();
            return !ec && (perms & (std::filesystem::perms::owner_exec | std::filesystem::perms::group_exec |
                                    std::filesystem::perms::others_exec)) != std::filesystem::perms::none;
#endif
        }
    };

} // namespace completion
} // namespace xell
