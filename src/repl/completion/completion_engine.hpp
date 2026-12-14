#pragma once

// =============================================================================
// completion_engine.hpp — Decides what to complete and asks the providers
// =============================================================================
// A line is a *command line* when the REPL would run it as one (the
// `isCommandWord` callback answers that for its first word, so completion and
// execution always agree). Then:
//   word 0             -> command names (or paths, for ./x and ~/x)
//   after > < >>       -> files
//   cd / pushd / rmdir -> directories only
//   spec'd commands    -> the spec (git, docker, cargo, ...)
//   anything else      -> files and directories
// Otherwise the line is Xell code: keywords, builtins and variables (and
// command names for the first word); inside "..." strings, paths.
// =============================================================================

#include "command_provider.hpp"
#include "path_provider.hpp"
#include "spec_provider.hpp"
#include "tokenizer.hpp"
#include "xell_symbol_provider.hpp"
#include <functional>

namespace xell
{
namespace completion
{

    struct CompletionResult
    {
        CompletionContext ctx;
        std::vector<Candidate> candidates; // sorted, unique values
    };

    /// How words are quoted when inserted, matching the backend shell.
    enum class QuoteStyle
    {
        Posix,  // backslash escapes, '...' and "..."
        Windows // "..." around words with special characters
    };

    class CompletionEngine
    {
    public:
        explicit CompletionEngine(Completer &symbols)
            : symbols_(symbols), specs_(commands_)
        {
            commands_.setBuiltins({"cd", "pwd", "ls", "run"});
#ifdef _WIN32
            quoteStyle_ = QuoteStyle::Windows;
#endif
        }

        /// Answers "would the REPL run a line starting with this word as a
        /// shell command?"
        void setCommandWordPredicate(std::function<bool(const std::string &)> f) { isCommandWord_ = std::move(f); }
        void setQuoteStyle(QuoteStyle s) { quoteStyle_ = s; }
        QuoteStyle quoteStyle() const { return quoteStyle_; }
        SpecProvider &specs() { return specs_; }
        CommandProvider &commands() { return commands_; }

        CompletionResult complete(const std::string &line, size_t cursor)
        {
            CompletionResult res;
            cursor = std::min(cursor, line.size());
            const bool posix = quoteStyle_ == QuoteStyle::Posix;

            if (isCommandLine(line))
            {
                res.ctx = analyzeCommandLine(line, cursor, posix);
                // "run git che" completes like "git che".
                if (!res.ctx.words.empty() && res.ctx.words[0] == "run")
                    res.ctx.words.erase(res.ctx.words.begin());
                completeCommandWord(res.ctx, res.candidates);
            }
            else
            {
                res.ctx = analyzeXellLine(line, cursor);
                if (res.ctx.inString)
                    PathProvider::completeWord(res.ctx.current, PathProvider::Filter::Any, res.candidates);
                else if (!res.ctx.current.empty())
                {
                    XellSymbolProvider(symbols_).complete(res.ctx, res.candidates);
                    if (res.ctx.words.empty())
                        commands_.complete(res.ctx, res.candidates);
                }
            }

            normalize(res.candidates);
            return res;
        }

        /// Raw text replacing ctx.replaceStart..replaceEnd for `value`.
        /// `final` = this is the only candidate: close the quote and add a
        /// space unless it is a directory.
        std::string render(const CompletionContext &ctx, const Candidate &cand, bool final) const
        {
            return renderValue(ctx, cand.value, final && !cand.continues());
        }

        std::string renderValue(const CompletionContext &ctx, const std::string &value, bool finish) const
        {
            if (ctx.mode == LineMode::Xell)
                return value; // identifiers / string contents: verbatim

            std::string out;
            if (ctx.quote)
            {
                out += ctx.quote;
                for (char c : value)
                {
                    if (ctx.quote == '"' && quoteStyle_ == QuoteStyle::Posix && (c == '"' || c == '\\' || c == '$' || c == '`'))
                        out += '\\';
                    out += c;
                }
                if (finish)
                    out += ctx.quote;
            }
            else if (quoteStyle_ == QuoteStyle::Posix)
            {
                for (size_t i = 0; i < value.size(); ++i)
                {
                    char c = value[i];
                    bool special = std::string(" \t\"'\\$&|;<>()*?[]!`{}").find(c) != std::string::npos ||
                                   (i == 0 && c == '#');
                    if (special)
                        out += '\\';
                    out += c;
                }
            }
            else
            {
                bool needsQuotes = value.find_first_of(" \t&()^;,=%!'") != std::string::npos;
                if (needsQuotes)
                    out += '"';
                out += value;
                if (needsQuotes && finish)
                    out += '"';
            }
            if (finish)
                out += ' ';
            return out;
        }

        static bool caseInsensitive() { return platform::kCaseInsensitivePaths; }

        /// Would the REPL run this (complete) line as a shell command?
        bool isShellCommand(const std::string &line) const
        {
            std::string w = firstWord(line);
            if (w.empty())
                return false;
            if (w == "cd" || w == "ls" || w == "pwd" || w == "run" || looksLikePath(w))
                return true;
            return isCommandWord_ && isCommandWord_(w);
        }

    private:
        Completer &symbols_;
        CommandProvider commands_;
        SpecProvider specs_;
        std::function<bool(const std::string &)> isCommandWord_;
        QuoteStyle quoteStyle_ = QuoteStyle::Posix;

        static std::string firstWord(const std::string &line)
        {
            size_t s = line.find_first_not_of(" \t");
            if (s == std::string::npos)
                return {};
            size_t e = s;
            while (e < line.size() && std::string(" \t|&;(<>").find(line[e]) == std::string::npos)
                ++e;
            return line.substr(s, e - s);
        }

        bool isCommandLine(const std::string &line) const
        {
            std::string w = firstWord(line);
            if (w.empty())
                return false;
            // Still typing the first word: a path ("./run", "~/bin/x", "/usr/bin/py")
            // can only be a command; anything else may still be Xell code.
            size_t end = line.find(w) + w.size();
            if (end >= line.size())
                return looksLikePath(w);
            if (w == "cd" || w == "ls" || w == "pwd" || w == "run")
                return true;
            return isCommandWord_ && isCommandWord_(w);
        }

        static bool looksLikePath(const std::string &w)
        {
            if (w.find('/') != std::string::npos || (!w.empty() && w[0] == '~'))
                return true;
#ifdef _WIN32
            if (w.find('\\') != std::string::npos || (w.size() >= 2 && w[1] == ':'))
                return true;
#endif
            return w == "." || w == "..";
        }

        void completeCommandWord(const CompletionContext &ctx, std::vector<Candidate> &out)
        {
            if (ctx.afterRedirect)
            {
                PathProvider::completeWord(ctx.current, PathProvider::Filter::Any, out);
                return;
            }
            if (ctx.words.empty())
            {
                const std::string &c = ctx.current;
                if (looksLikePath(c) || (!c.empty() && c[0] == '.'))
                    PathProvider::completeWord(c, PathProvider::Filter::ExecutablesAndDirectories, out);
                else
                    commands_.complete(ctx, out);
                return;
            }
            const std::string cmd = std::filesystem::path(ctx.words[0]).filename().string();
            if (cmd == "cd" || cmd == "pushd" || cmd == "rmdir" || cmd == "chdir")
            {
                PathProvider::completeWord(ctx.current, PathProvider::Filter::DirectoriesOnly, out);
                return;
            }
            if (specs_.hasSpec(cmd))
            {
                specs_.complete(ctx, out);
                return;
            }
            PathProvider::completeWord(ctx.current, PathProvider::Filter::Any, out);
        }

        static void normalize(std::vector<Candidate> &c)
        {
            const bool ci = platform::kCaseInsensitivePaths;
            auto key = [ci](const std::string &s)
            {
                if (!ci)
                    return s;
                std::string k = s;
                for (char &ch : k)
                    ch = platform::lower(ch);
                return k;
            };
            std::stable_sort(c.begin(), c.end(), [&](const Candidate &a, const Candidate &b)
                             { return key(a.value) < key(b.value); });
            c.erase(std::unique(c.begin(), c.end(), [&](const Candidate &a, const Candidate &b)
                                { return key(a.value) == key(b.value); }),
                    c.end());
        }
    };

    /// Lay out `items` in columns (filled top-to-bottom like `ls`) for a
    /// terminal `width` columns wide. Lines end with "\r\n" (raw mode).
    inline std::string formatColumns(const std::vector<Candidate> &items, int width)
    {
        auto visible = [](const std::string &s)
        {
            int n = 0;
            for (unsigned char ch : s)
                if ((ch & 0xC0) != 0x80)
                    ++n;
            return n;
        };
        int maxLen = 1;
        for (const auto &c : items)
            maxLen = std::max(maxLen, visible(c.display));
        const int colW = maxLen + 2;
        const int cols = std::max(1, std::max(1, width) / colW);
        const int rows = static_cast<int>((items.size() + static_cast<size_t>(cols) - 1) / static_cast<size_t>(cols));

        std::string out;
        for (int r = 0; r < rows; ++r)
        {
            for (int col = 0; col < cols; ++col)
            {
                size_t idx = static_cast<size_t>(col) * static_cast<size_t>(rows) + static_cast<size_t>(r);
                if (idx >= items.size())
                    break;
                const Candidate &c = items[idx];
                const char *color = c.kind == CandidateKind::Directory   ? "\033[1;34m"
                                    : c.kind == CandidateKind::Executable ? "\033[32m"
                                    : c.kind == CandidateKind::Option     ? "\033[33m"
                                    : c.kind == CandidateKind::Keyword    ? "\033[35m"
                                                                          : "";
                out += color;
                out += c.display;
                if (*color)
                    out += "\033[0m";
                bool lastInRow = (col == cols - 1) || (idx + static_cast<size_t>(rows) >= items.size());
                if (!lastInRow)
                    out += std::string(static_cast<size_t>(colW - visible(c.display)), ' ');
            }
            out += "\r\n";
        }
        return out;
    }

} // namespace completion
} // namespace xell
