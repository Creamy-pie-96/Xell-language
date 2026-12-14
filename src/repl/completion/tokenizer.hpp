#pragma once

// =============================================================================
// tokenizer.hpp — Find the word under the cursor and its command context
// =============================================================================
// Command lines are split the way a POSIX shell (or cmd/PowerShell, with
// `posixEscapes = false`) would split them: whitespace, quotes, backslash
// escapes, and the operators | || & && ; that start a new command. Only the
// text before the cursor matters.
// =============================================================================

#include "completion_types.hpp"
#include <algorithm>
#include <cctype>
#include <string>

namespace xell
{
namespace completion
{

    /// Command-line context of `line[0, cursor)`.
    inline CompletionContext analyzeCommandLine(const std::string &line, size_t cursor, bool posixEscapes)
    {
        CompletionContext ctx;
        ctx.mode = LineMode::Command;
        cursor = std::min(cursor, line.size());

        std::string token;        // unquoted value of the token being read
        bool tokenStarted = false; // a token is open (also true for "")
        size_t tokenStart = 0;
        char quote = 0;
        bool pendingRedirect = false;

        auto endToken = [&]()
        {
            if (!tokenStarted)
                return;
            if (pendingRedirect)
                pendingRedirect = false; // it was the redirect target
            else
                ctx.words.push_back(token);
            token.clear();
            tokenStarted = false;
        };
        auto startToken = [&](size_t at)
        {
            if (!tokenStarted)
            {
                tokenStarted = true;
                tokenStart = at;
            }
        };

        for (size_t i = 0; i < cursor; ++i)
        {
            char c = line[i];
            if (quote)
            {
                if (c == quote)
                    quote = 0;
                else if (c == '\\' && quote == '"' && posixEscapes && i + 1 < cursor &&
                         (line[i + 1] == '"' || line[i + 1] == '\\' || line[i + 1] == '$' || line[i + 1] == '`'))
                    token += line[++i];
                else
                    token += c;
                continue;
            }
            if (c == '"' || c == '\'')
            {
                startToken(i);
                quote = c;
                continue;
            }
            if (c == '\\' && posixEscapes)
            {
                startToken(i);
                if (i + 1 < cursor)
                    token += line[++i];
                continue;
            }
            if (c == ' ' || c == '\t')
            {
                endToken();
                continue;
            }
            if (c == '|' || c == '&' || c == ';')
            {
                // "2>&1": the & belongs to a redirection, not a new command.
                if (c == '&' && i > 0 && line[i - 1] == '>')
                    continue;
                endToken();
                ctx.words.clear();
                pendingRedirect = false;
                continue;
            }
            if (c == '<' || c == '>')
            {
                // "2>" / "&>": the fd number is not a word.
                if (tokenStarted && (token == "1" || token == "2" || token == "&"))
                {
                    token.clear();
                    tokenStarted = false;
                }
                endToken();
                if (i + 1 < cursor && line[i + 1] == '&')
                {
                    ++i; // >&2 / >&- : a file descriptor follows, not a file
                    while (i + 1 < cursor && (std::isdigit(static_cast<unsigned char>(line[i + 1])) || line[i + 1] == '-'))
                        ++i;
                }
                else
                    pendingRedirect = true;
                continue;
            }
            startToken(i);
            token += c;
        }

        if (tokenStarted)
        {
            ctx.current = token;
            ctx.replaceStart = tokenStart;
        }
        else
        {
            ctx.replaceStart = cursor;
        }
        ctx.replaceEnd = cursor;
        ctx.quote = quote;
        ctx.afterRedirect = pendingRedirect;
        return ctx;
    }

    inline bool isXellIdentChar(char c)
    {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
    }

    /// Xell-code context of `line[0, cursor)`: an identifier, or the inside
    /// of an open "string" (then `inString` is set and paths are offered).
    inline CompletionContext analyzeXellLine(const std::string &line, size_t cursor)
    {
        CompletionContext ctx;
        ctx.mode = LineMode::Xell;
        cursor = std::min(cursor, line.size());

        // Is the cursor inside an open "..." string?
        bool inStr = false;
        size_t strStart = 0;
        for (size_t i = 0; i < cursor; ++i)
        {
            char c = line[i];
            if (inStr)
            {
                if (c == '\\')
                    ++i;
                else if (c == '"')
                    inStr = false;
                continue;
            }
            if (c == '#')
                break; // comment: nothing to complete
            if (c == '"')
            {
                inStr = true;
                strStart = i + 1;
            }
        }
        if (inStr)
        {
            ctx.inString = true;
            ctx.replaceStart = strStart;
            ctx.replaceEnd = cursor;
            ctx.current = line.substr(strStart, cursor - strStart);
            ctx.words.push_back("\""); // never the command position
            return ctx;
        }

        size_t start = cursor;
        while (start > 0 && isXellIdentChar(line[start - 1]))
            --start;
        ctx.replaceStart = start;
        ctx.replaceEnd = cursor;
        ctx.current = line.substr(start, cursor - start);
        // First word of the line (only whitespace before it)? Then shell
        // commands are possible too.
        bool first = line.find_first_not_of(" \t") >= start;
        if (!first)
            ctx.words.push_back(line.substr(0, start));
        return ctx;
    }

} // namespace completion
} // namespace xell
