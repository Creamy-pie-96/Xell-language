#pragma once

// =============================================================================
// literal_decoder.hpp — scannerless literal decoding for the PEG frontend
// =============================================================================
// The PEG grammar only recognises the *shape* of a literal (its token text);
// everything the legacy lexer used to do while scanning — numeric bases and
// `_` separators, range checks, escape sequences, triple-quote dedenting,
// f-string brace escapes and shell-block segmentation — is done here, on the
// matched text, with the legacy wording for every diagnostic.
// =============================================================================

#include "../lexer/token.hpp"
#include "../lib/errors/error.hpp"
#include <cstdint>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace xell
{
    namespace peg_frontend
    {
        namespace literals
        {
            inline int hexVal(char c)
            {
                if (c >= '0' && c <= '9')
                    return c - '0';
                if (c >= 'a' && c <= 'f')
                    return 10 + c - 'a';
                if (c >= 'A' && c <= 'F')
                    return 10 + c - 'A';
                return -1;
            }

            inline void encodeUtf8(uint32_t cp, std::string &out)
            {
                if (cp <= 0x7F)
                    out += static_cast<char>(cp);
                else if (cp <= 0x7FF)
                {
                    out += static_cast<char>(0xC0 | (cp >> 6));
                    out += static_cast<char>(0x80 | (cp & 0x3F));
                }
                else if (cp <= 0xFFFF)
                {
                    out += static_cast<char>(0xE0 | (cp >> 12));
                    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                    out += static_cast<char>(0x80 | (cp & 0x3F));
                }
                else if (cp <= 0x10FFFF)
                {
                    out += static_cast<char>(0xF0 | (cp >> 18));
                    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
                    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                    out += static_cast<char>(0x80 | (cp & 0x3F));
                }
            }

            // -----------------------------------------------------------------
            // Numbers
            // -----------------------------------------------------------------

            struct NumberValue
            {
                enum class Kind
                {
                    INT,
                    FLOAT,
                    IMAG
                } kind = Kind::INT;
                int64_t i = 0;
                double d = 0.0;
            };

            inline int64_t parseIntBase(const std::string &digits, int base, const SourceSpan &sp)
            {
                try
                {
                    size_t pos = 0;
                    long long v = std::stoll(digits, &pos, base);
                    if (pos != digits.size())
                        throw ParseError("Invalid integer literal '" + digits + "'", sp);
                    return static_cast<int64_t>(v);
                }
                catch (const std::out_of_range &)
                {
                    throw ParseError("Integer literal out of 64-bit range: '" + digits + "'", sp);
                }
                catch (const std::invalid_argument &)
                {
                    throw ParseError("Invalid integer literal '" + digits + "'", sp);
                }
            }

            inline double parseFloat(const std::string &s, const SourceSpan &sp)
            {
                try
                {
                    size_t pos = 0;
                    double v = std::stod(s, &pos);
                    if (pos != s.size())
                        throw ParseError("Invalid float literal '" + s + "'", sp);
                    return v;
                }
                catch (const std::out_of_range &)
                {
                    throw ParseError("Float literal out of range: '" + s + "'", sp);
                }
                catch (const std::invalid_argument &)
                {
                    throw ParseError("Invalid float literal '" + s + "'", sp);
                }
            }

            // `text` is the matched literal: 0x1F, 0o17, 0b101, 1_000, 2.5e-3, 3i, 0x1Fi ...
            inline NumberValue decodeNumber(const std::string &text, const SourceSpan &sp)
            {
                NumberValue out;
                std::string num;
                num.reserve(text.size());
                for (char c : text)
                    if (c != '_')
                        num += c;
                const bool imag = !num.empty() && num.back() == 'i';
                if (imag)
                    num.pop_back();

                const bool prefixed = num.size() > 2 && num[0] == '0' &&
                                      (num[1] == 'x' || num[1] == 'X' || num[1] == 'o' || num[1] == 'O' ||
                                       num[1] == 'b' || num[1] == 'B');
                if (prefixed)
                {
                    const char p = static_cast<char>(num[1] | 0x20);
                    const int base = p == 'x' ? 16 : (p == 'o' ? 8 : 2);
                    const int64_t v = parseIntBase(num.substr(2), base, sp);
                    if (imag)
                    {
                        out.kind = NumberValue::Kind::IMAG;
                        out.d = static_cast<double>(v);
                    }
                    else
                    {
                        out.kind = NumberValue::Kind::INT;
                        out.i = v;
                    }
                    return out;
                }
                if (imag)
                {
                    out.kind = NumberValue::Kind::IMAG;
                    out.d = parseFloat(num, sp);
                    return out;
                }
                if (num.find_first_of(".eE") != std::string::npos)
                {
                    out.kind = NumberValue::Kind::FLOAT;
                    out.d = parseFloat(num, sp);
                    return out;
                }
                if (num.size() > 1 && num[0] == '0')
                    throw ParseError("Leading zeros are not allowed in decimal integer literals (use 0o for octal): '" + num + "'", sp);
                out.kind = NumberValue::Kind::INT;
                out.i = parseIntBase(num, 10, sp);
                return out;
            }

            // -----------------------------------------------------------------
            // Strings
            // -----------------------------------------------------------------

            // Remove common leading whitespace and leading/trailing blank lines
            // (legacy dedentString, applied to """...""" only).
            inline std::string dedent(const std::string &str)
            {
                std::vector<std::string> lines;
                std::istringstream iss(str);
                std::string line;
                while (std::getline(iss, line))
                    lines.push_back(line);
                if (lines.empty())
                    return "";
                size_t start = 0, end = lines.size();
                while (start < end && lines[start].empty())
                    start++;
                while (end > start && lines[end - 1].empty())
                    end--;
                if (start >= end)
                    return "";
                size_t minIndent = std::string::npos;
                for (size_t i = start; i < end; i++)
                {
                    if (lines[i].empty())
                        continue;
                    size_t indent = 0;
                    while (indent < lines[i].size() && (lines[i][indent] == ' ' || lines[i][indent] == '\t'))
                        indent++;
                    if (indent < minIndent)
                        minIndent = indent;
                }
                if (minIndent == std::string::npos)
                    minIndent = 0;
                std::string result;
                for (size_t i = start; i < end; i++)
                {
                    if (lines[i].empty())
                        result += "\n";
                    else
                        result += lines[i].substr(std::min(minIndent, lines[i].size())) + "\n";
                }
                if (!result.empty() && result.back() == '\n')
                    result.pop_back();
                return result;
            }

            // Escape decoding of a regular "..." / '...' string body (legacy readString).
            inline std::string decodeEscapes(const std::string &s, int line)
            {
                std::string str;
                str.reserve(s.size());
                for (size_t i = 0; i < s.size();)
                {
                    if (s[i] != '\\')
                    {
                        str += s[i++];
                        continue;
                    }
                    if (++i >= s.size())
                        throw LexerError("Unterminated escape in string literal", line);
                    const char esc = s[i++];
                    switch (esc)
                    {
                    case '"': str += '"'; break;
                    case '\'': str += '\''; break;
                    case '\\': str += '\\'; break;
                    case 'n': str += '\n'; break;
                    case 't': str += '\t'; break;
                    case 'r': str += '\r'; break;
                    case '0': str += '\0'; break;
                    case 'a': str += '\a'; break;
                    case 'b': str += '\b'; break;
                    case 'f': str += '\f'; break;
                    case 'v': str += '\v'; break;
                    case 'x':
                    {
                        int h[2];
                        for (int k = 0; k < 2; ++k)
                        {
                            if (i >= s.size())
                                throw LexerError("Incomplete \\x escape in string", line);
                            h[k] = hexVal(s[i]);
                            if (h[k] < 0)
                                throw LexerError("Invalid hex digit in \\x escape", line);
                            ++i;
                        }
                        str += static_cast<char>((h[0] << 4) | h[1]);
                        break;
                    }
                    case 'u':
                    case 'U':
                    {
                        const int n = esc == 'u' ? 4 : 8;
                        const std::string e(1, esc);
                        uint32_t cp = 0;
                        for (int k = 0; k < n; ++k)
                        {
                            if (i >= s.size())
                                throw LexerError("Incomplete \\" + e + " escape in string", line);
                            const int d = hexVal(s[i]);
                            if (d < 0)
                                throw LexerError("Invalid hex digit in \\" + e + " escape", line);
                            cp = (cp << 4) | static_cast<uint32_t>(d);
                            ++i;
                        }
                        if (esc == 'U' && cp > 0x10FFFF)
                            throw LexerError("\\U escape out of Unicode range", line);
                        encodeUtf8(cp, str);
                        break;
                    }
                    default:
                        str += '\\';
                        str += esc;
                        break;
                    }
                }
                return str;
            }

            // Escape decoding of a b"..." body (legacy readByteString).
            inline std::string decodeBytes(const std::string &s, int line)
            {
                std::string bytes;
                for (size_t i = 0; i < s.size();)
                {
                    if (s[i] != '\\')
                    {
                        bytes += s[i++];
                        continue;
                    }
                    if (++i >= s.size())
                        throw LexerError("Unterminated byte string literal", line);
                    const char esc = s[i];
                    if (esc == 'x' || esc == 'X')
                    {
                        ++i;
                        if (i + 1 >= s.size())
                            throw LexerError("Incomplete \\x escape in byte string", line);
                        const int v1 = hexVal(s[i]), v2 = hexVal(s[i + 1]);
                        if (v1 < 0 || v2 < 0)
                            throw LexerError("Invalid hex digit in \\x escape", line);
                        bytes += static_cast<char>((v1 << 4) | v2);
                        i += 2;
                        continue;
                    }
                    ++i;
                    switch (esc)
                    {
                    case '0': bytes += '\0'; break;
                    case 'n': bytes += '\n'; break;
                    case 't': bytes += '\t'; break;
                    case '\\': bytes += '\\'; break;
                    case '"': bytes += '"'; break;
                    case '\'': bytes += '\''; break;
                    case 'r': bytes += '\r'; break;
                    case 'a': bytes += '\a'; break;
                    case 'b': bytes += '\b'; break;
                    case 'f': bytes += '\f'; break;
                    case 'v': bytes += '\v'; break;
                    default:
                        bytes += '\\';
                        bytes += esc;
                        break;
                    }
                }
                return bytes;
            }

            // Strip the quotes of a string token: "x", 'x', """x""", '''x'''.
            // `triple` reports which form was used, `quote` the quote char.
            inline std::string stripQuotes(const std::string &tok, bool &triple, char &quote)
            {
                triple = false;
                quote = tok.empty() ? '"' : tok.front();
                if (tok.size() >= 6 && (quote == '"' || quote == '\'') &&
                    tok.compare(0, 3, std::string(3, quote)) == 0 &&
                    tok.compare(tok.size() - 3, 3, std::string(3, quote)) == 0)
                {
                    triple = true;
                    return tok.substr(3, tok.size() - 6);
                }
                if (tok.size() >= 2 && (quote == '"' || quote == '\'') && tok.back() == quote)
                    return tok.substr(1, tok.size() - 2);
                return tok;
            }

            // Value of a plain string token (legacy readString): triple-quoted
            // strings take no escapes, and """ is dedented while ''' is not.
            inline std::string decodeString(const std::string &tok, int line)
            {
                bool triple = false;
                char quote = '"';
                std::string body = stripQuotes(tok, triple, quote);
                if (triple)
                    return quote == '"' ? dedent(body) : body;
                return decodeEscapes(body, line);
            }

            // -----------------------------------------------------------------
            // f-strings (legacy Parser::parseFString on the raw body)
            // -----------------------------------------------------------------

            struct FStringPiece
            {
                bool isExpr = false;
                std::string text;       // literal text, or the expression source
                std::string formatSpec; // for expressions: text after a top-level ':'
            };

            inline std::pair<std::string, std::string> splitFormatSpec(const std::string &text)
            {
                std::pair<std::string, std::string> res{text, ""};
                int paren = 0, bracket = 0, brace = 0;
                bool inString = false, escaped = false;
                char q = '\0';
                for (size_t idx = 0; idx < text.size(); idx++)
                {
                    const char c = text[idx];
                    if (inString)
                    {
                        if (escaped)
                            escaped = false;
                        else if (c == '\\')
                            escaped = true;
                        else if (c == q)
                            inString = false;
                        continue;
                    }
                    if (c == '\'' || c == '"')
                    {
                        inString = true;
                        q = c;
                        continue;
                    }
                    if (c == '(') paren++;
                    else if (c == ')') paren--;
                    else if (c == '[') bracket++;
                    else if (c == ']') bracket--;
                    else if (c == '{') brace++;
                    else if (c == '}') brace--;
                    else if (c == ':' && paren == 0 && bracket == 0 && brace == 0)
                    {
                        res.first = text.substr(0, idx);
                        res.second = text.substr(idx + 1);
                        break;
                    }
                }
                return res;
            }

            // `raw` is the f-string body without the `f` and the quotes.
            inline std::vector<FStringPiece> splitFString(const std::string &raw, int line)
            {
                std::vector<FStringPiece> parts;
                std::string lit;
                auto flush = [&]()
                {
                    if (!lit.empty())
                    {
                        parts.push_back({false, std::move(lit), ""});
                        lit.clear();
                    }
                };
                size_t i = 0;
                while (i < raw.size())
                {
                    if (raw[i] == '\\' && i + 1 < raw.size())
                    {
                        const char esc = raw[i + 1];
                        char out = 0;
                        bool simple = true;
                        switch (esc)
                        {
                        case 'n': out = '\n'; break;
                        case 't': out = '\t'; break;
                        case 'r': out = '\r'; break;
                        case '\\': out = '\\'; break;
                        case '"': out = '"'; break;
                        case '\'': out = '\''; break;
                        case '0': out = '\0'; break;
                        case 'a': out = '\a'; break;
                        case 'b': out = '\b'; break;
                        case 'f': out = '\f'; break;
                        case 'v': out = '\v'; break;
                        case '{': out = '{'; break;
                        case '}': out = '}'; break;
                        default: simple = false; break;
                        }
                        if (simple)
                        {
                            lit += out;
                            i += 2;
                            continue;
                        }
                        if (esc == 'x' && i + 3 < raw.size())
                        {
                            const int v1 = hexVal(raw[i + 2]), v2 = hexVal(raw[i + 3]);
                            if (v1 >= 0 && v2 >= 0)
                            {
                                lit += static_cast<char>((v1 << 4) | v2);
                                i += 4;
                                continue;
                            }
                        }
                        lit += '\\';
                        lit += esc;
                        i += 2;
                        continue;
                    }
                    if (i + 1 < raw.size() && raw[i] == '{' && raw[i + 1] == '{')
                    {
                        lit += '{';
                        i += 2;
                        continue;
                    }
                    if (i + 1 < raw.size() && raw[i] == '}' && raw[i + 1] == '}')
                    {
                        lit += '}';
                        i += 2;
                        continue;
                    }
                    if (raw[i] == '{')
                    {
                        flush();
                        size_t depth = 1, j = i + 1;
                        bool inStr = false, esc = false;
                        char q = '\0';
                        while (j < raw.size() && depth > 0)
                        {
                            const char c = raw[j];
                            if (inStr)
                            {
                                if (esc)
                                    esc = false;
                                else if (c == '\\')
                                    esc = true;
                                else if (c == q)
                                    inStr = false;
                                j++;
                                continue;
                            }
                            if (c == '\'' || c == '"')
                            {
                                inStr = true;
                                q = c;
                                j++;
                                continue;
                            }
                            if (c == '{')
                                depth++;
                            else if (c == '}')
                                depth--;
                            j++;
                        }
                        if (depth != 0)
                            throw ParseError("Unclosed '{' in f-string expression", line);
                        auto [expr, spec] = splitFormatSpec(raw.substr(i + 1, j - i - 2));
                        if (expr.find_first_not_of(" \t\r\n") == std::string::npos)
                            throw ParseError("Empty expression in f-string", line);
                        parts.push_back({true, std::move(expr), std::move(spec)});
                        i = j;
                        continue;
                    }
                    lit += raw[i++];
                }
                flush();
                return parts;
            }

            // -----------------------------------------------------------------
            // Shell blocks (legacy Lexer::readShellBlock / readInterpolatedExpr)
            // -----------------------------------------------------------------

            // Reads an @{...} expression starting just after "@{"; `i` ends after
            // the closing '}'. Returns the expression source.
            inline std::string readInterpolatedExpr(const std::string &s, size_t &i, int &line, int exprLine)
            {
                std::string expr;
                int depth = 1;
                auto adv = [&]()
                {
                    if (s[i] == '\n')
                        line++;
                    expr += s[i++];
                };
                auto readQuoted = [&](char q)
                {
                    const bool triple = i + 2 < s.size() && s[i + 1] == q && s[i + 2] == q;
                    if (triple)
                    {
                        adv(); adv(); adv();
                        while (i < s.size() && !(s[i] == q && i + 2 < s.size() && s[i + 1] == q && s[i + 2] == q))
                        {
                            if (s[i] == '\\')
                            {
                                adv();
                                if (i < s.size())
                                    adv();
                                continue;
                            }
                            adv();
                        }
                        if (i >= s.size())
                            throw LexerError("Unclosed triple quote in '@{' expression", exprLine);
                        adv(); adv(); adv();
                        return;
                    }
                    adv();
                    while (i < s.size() && s[i] != q)
                    {
                        if (s[i] == '\\')
                        {
                            adv();
                            if (i < s.size())
                                adv();
                            continue;
                        }
                        adv();
                    }
                    if (i >= s.size())
                        throw LexerError("Unclosed quote in '@{' expression", exprLine);
                    adv();
                };
                while (i < s.size() && depth > 0)
                {
                    const char c = s[i];
                    const char n1 = i + 1 < s.size() ? s[i + 1] : '\0';
                    const char n2 = i + 2 < s.size() ? s[i + 2] : '\0';
                    if ((c == 'r' || c == 'b' || c == 'f') && (n1 == '"' || n1 == '\''))
                    {
                        adv();
                        readQuoted(s[i]);
                        continue;
                    }
                    if (c == '"' || c == '\'')
                    {
                        readQuoted(c);
                        continue;
                    }
                    if (c == '-' && n1 == '-' && n2 == '>')
                    {
                        adv(); adv(); adv();
                        while (i < s.size() && !(s[i] == '<' && i + 2 < s.size() && s[i + 1] == '-' && s[i + 2] == '-'))
                            adv();
                        if (i >= s.size())
                            throw LexerError("Unterminated multi-line comment in '@{' expression", exprLine);
                        adv(); adv(); adv();
                        continue;
                    }
                    if (c == '#')
                    {
                        while (i < s.size() && s[i] != '\n')
                            adv();
                        if (i < s.size())
                            adv();
                        continue;
                    }
                    if (c == '{')
                    {
                        depth++;
                        adv();
                        continue;
                    }
                    if (c == '}')
                    {
                        if (--depth == 0)
                        {
                            i++;
                            break;
                        }
                        adv();
                        continue;
                    }
                    adv();
                }
                if (depth > 0)
                    throw LexerError("Unclosed '@{' in shell block", exprLine);
                if (expr.find_first_not_of(" \t\r\n") == std::string::npos)
                    throw LexerError("Empty '@{}' interpolation in shell block", exprLine);
                return expr;
            }

            // `body` is the shell block text between the outer braces; `startLine`
            // is the line of the opening '{'.
            inline std::vector<ShellSegment> splitShellBody(const std::string &body, int startLine)
            {
                std::vector<ShellSegment> segments;
                std::string cur;
                int line = startLine;
                int cmdSubst = 0;
                bool backticks = false;
                size_t i = 0;
                auto flush = [&]()
                {
                    if (!cur.empty())
                    {
                        segments.emplace_back(false, std::move(cur), startLine, ShellQuoteContext::UNQUOTED);
                        cur.clear();
                    }
                };
                auto take = [&]()
                {
                    if (body[i] == '\n')
                        line++;
                    cur += body[i++];
                };
                auto at = [&](size_t k) { return k < body.size() ? body[k] : '\0'; };
                auto interp = [&](ShellQuoteContext ctx)
                {
                    flush();
                    const int exprLine = line;
                    i += 2;
                    std::string src = readInterpolatedExpr(body, i, line, exprLine);
                    segments.emplace_back(true, std::move(src), exprLine, ctx);
                };
                while (i < body.size())
                {
                    const char c = body[i];
                    if (c == '\'')
                    {
                        take();
                        while (i < body.size() && body[i] != '\'')
                            take();
                        if (i >= body.size())
                            throw LexerError("Unclosed shell block", startLine);
                        take();
                        continue;
                    }
                    if (c == '"')
                    {
                        take();
                        int dqSubst = 0;
                        bool dqTicks = false;
                        while (i < body.size() && body[i] != '"')
                        {
                            const char d = body[i];
                            if (d == '\\')
                            {
                                if (at(i + 1) == '@' && at(i + 2) == '{')
                                {
                                    cur += "@{";
                                    i += 3;
                                    continue;
                                }
                                take();
                                if (i < body.size())
                                    take();
                                continue;
                            }
                            if (d == '$' && at(i + 1) == '(')
                            {
                                dqSubst++;
                                take(); take();
                                continue;
                            }
                            if (d == ')' && dqSubst > 0)
                            {
                                dqSubst--;
                                take();
                                continue;
                            }
                            if (d == '`')
                            {
                                dqTicks = !dqTicks;
                                take();
                                continue;
                            }
                            if (d == '@' && at(i + 1) == '{')
                            {
                                if (dqSubst > 0 || dqTicks)
                                    throw LexerError("Interpolation inside command substitution is not supported", line);
                                interp(ShellQuoteContext::DOUBLE_QUOTES);
                                continue;
                            }
                            take();
                        }
                        if (i >= body.size())
                            throw LexerError("Unclosed shell block", startLine);
                        take();
                        continue;
                    }
                    if (c == '#')
                    {
                        while (i < body.size() && body[i] != '\n')
                            take();
                        if (i < body.size())
                            take();
                        continue;
                    }
                    if (c == '\\')
                    {
                        if (at(i + 1) == '@' && at(i + 2) == '{')
                        {
                            cur += "@{";
                            i += 3;
                            continue;
                        }
                        take();
                        if (i < body.size())
                            take();
                        continue;
                    }
                    if (c == '$' && at(i + 1) == '(')
                    {
                        cmdSubst++;
                        take(); take();
                        continue;
                    }
                    if (c == ')' && cmdSubst > 0)
                    {
                        cmdSubst--;
                        take();
                        continue;
                    }
                    if (c == '`')
                    {
                        backticks = !backticks;
                        take();
                        continue;
                    }
                    if (c == '@' && at(i + 1) == '{')
                    {
                        if (cmdSubst > 0 || backticks)
                            throw LexerError("Interpolation inside command substitution is not supported", line);
                        interp(ShellQuoteContext::UNQUOTED);
                        continue;
                    }
                    take();
                }
                flush();
                return segments;
            }
        } // namespace literals
    } // namespace peg_frontend
} // namespace xell
