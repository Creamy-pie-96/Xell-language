#pragma once

// =============================================================================
// provider.hpp — Completion provider interface + small platform helpers
// =============================================================================

#include "completion_types.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>
#include <vector>

namespace xell
{
namespace completion
{

    /// One source of candidates (paths, commands, a spec, Xell symbols...).
    class ICompletionProvider
    {
    public:
        virtual ~ICompletionProvider() = default;
        /// Append candidates for `ctx` whose value starts with ctx.current.
        virtual void complete(const CompletionContext &ctx, std::vector<Candidate> &out) = 0;
    };

    namespace platform
    {
#ifdef _WIN32
        constexpr bool kCaseInsensitivePaths = true;
        constexpr char kPathListSep = ';';
#else
        constexpr bool kCaseInsensitivePaths = false;
        constexpr char kPathListSep = ':';
#endif

        inline std::string homeDir()
        {
            if (const char *h = std::getenv("HOME"); h && *h)
                return h;
#ifdef _WIN32
            if (const char *h = std::getenv("USERPROFILE"); h && *h)
                return h;
#endif
            return {};
        }

        inline std::vector<std::string> pathDirs()
        {
            std::vector<std::string> dirs;
            const char *p = std::getenv("PATH");
            if (!p)
                return dirs;
            std::string s(p);
            size_t start = 0;
            while (start <= s.size())
            {
                size_t end = s.find(kPathListSep, start);
                if (end == std::string::npos)
                    end = s.size();
                if (end > start)
                    dirs.push_back(s.substr(start, end - start));
                start = end + 1;
            }
            return dirs;
        }

        inline char lower(char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }

        /// `s` starts with `prefix` (case-insensitively where file names are).
        inline bool startsWith(const std::string &s, const std::string &prefix, bool caseInsensitive)
        {
            if (prefix.size() > s.size())
                return false;
            for (size_t i = 0; i < prefix.size(); ++i)
            {
                char a = s[i], b = prefix[i];
                if (caseInsensitive ? lower(a) != lower(b) : a != b)
                    return false;
            }
            return true;
        }
    } // namespace platform

    /// Longest common prefix of all candidate values.
    inline std::string commonPrefix(const std::vector<Candidate> &cands, bool caseInsensitive)
    {
        if (cands.empty())
            return {};
        std::string prefix = cands[0].value;
        for (size_t i = 1; i < cands.size(); ++i)
        {
            const std::string &v = cands[i].value;
            size_t j = 0;
            while (j < prefix.size() && j < v.size() &&
                   (caseInsensitive ? platform::lower(prefix[j]) == platform::lower(v[j]) : prefix[j] == v[j]))
                ++j;
            prefix.resize(j);
        }
        return prefix;
    }

} // namespace completion
} // namespace xell
