#include "lexer.hpp"
#include "../lib/errors/error.hpp"
#include <cstdint>
#include <sstream>
#include <iostream>
#include <unordered_map>

namespace xell
{

    // ---- Map-based keyword table (add new keywords here) ------------------------

    static const std::unordered_map<std::string, TokenType> &keywordMap()
    {
        static const std::unordered_map<std::string, TokenType> map = {
            // Control flow
            {"fn", TokenType::FN},
            {"give", TokenType::GIVE},
            {"if", TokenType::IF},
            {"elif", TokenType::ELIF},
            {"else", TokenType::ELSE},
            {"for", TokenType::FOR},
            {"while", TokenType::WHILE},
            {"in", TokenType::IN},
            {"break", TokenType::BREAK},
            {"continue", TokenType::CONTINUE},
            {"try", TokenType::TRY},
            {"catch", TokenType::CATCH},
            {"finally", TokenType::FINALLY},
            {"throw", TokenType::THROW},
            {"incase", TokenType::INCASE},
            {"let", TokenType::LET},
            {"be", TokenType::BE},
            {"loop", TokenType::LOOP},
            {"do", TokenType::DO},

            // Import / module
            {"bring", TokenType::BRING},
            {"from", TokenType::FROM},
            {"as", TokenType::AS},
            {"module", TokenType::MODULE},
            {"export", TokenType::EXPORT},
            {"requires", TokenType::REQUIRES},

            // Enum
            {"enum", TokenType::ENUM},

            // OOP
            {"struct", TokenType::STRUCT},
            {"class", TokenType::CLASS},
            {"inherits", TokenType::INHERITS},
            {"immutable", TokenType::IMMUTABLE},
            {"private", TokenType::PRIVATE},
            {"protected", TokenType::PROTECTED},
            {"public", TokenType::PUBLIC},
            {"static", TokenType::STATIC},
            {"interface", TokenType::INTERFACE},
            {"implements", TokenType::IMPLEMENTS},
            {"abstract", TokenType::ABSTRACT},
            {"mixin", TokenType::MIXIN},
            {"with", TokenType::WITH},
            // Generator
            {"yield", TokenType::YIELD},

            // Async
            {"async", TokenType::ASYNC},
            {"await", TokenType::AWAIT},

            // Literals
            {"true", TokenType::TRUE_KW},
            {"false", TokenType::FALSE_KW},
            {"none", TokenType::NONE_KW},

            // Logical
            {"and", TokenType::AND},
            {"or", TokenType::OR},
            {"not", TokenType::NOT},

            // Comparison keywords
            {"is", TokenType::IS},
            // Pattern matching
            {"belong", TokenType::BELONG},
            {"bind", TokenType::BIND},
            {"eq", TokenType::EQ},
            {"ne", TokenType::NE},
            {"gt", TokenType::GT},
            {"lt", TokenType::LT},
            {"ge", TokenType::GE},
            {"le", TokenType::LE},

            // Shell keyword
            {"shell", TokenType::SHELL},

            // Utility
            {"of", TokenType::OF},
        };
        return map;
    }

    // ---- Constructor ------------------------------------------------------------

    Lexer::Lexer(const std::string &source)
        : Lexer(source, 1) {}

    Lexer::Lexer(const std::string &source, int startLine)
        : source_(source), pos_(0), line_(startLine), col_(1), nestingDepth_(0),
          shellLexState_(ShellLexState::NONE), shellArgsParenDepth_(0) {}

    // ---- Character helpers ------------------------------------------------------

    char Lexer::current() const
    {
        if (isAtEnd())
            return '\0';
        return source_[pos_];
    }

    char Lexer::peek(int offset) const
    {
        size_t idx = pos_ + offset;
        if (idx >= source_.size())
            return '\0';
        return source_[idx];
    }

    void Lexer::advance()
    {
        if (!isAtEnd())
        {
            if (source_[pos_] == '\n')
            {
                line_++;
                col_ = 1;
            }
            else
            {
                col_++;
            }
            pos_++;
        }
    }

    bool Lexer::isAtEnd() const
    {
        return pos_ >= source_.size();
    }

    bool Lexer::isAlpha(char c)
    {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
    }

    bool Lexer::isDigit(char c)
    {
        return c >= '0' && c <= '9';
    }

    bool Lexer::isHexDigit(char c)
    {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    }

    bool Lexer::isAlphaNumeric(char c)
    {
        return isAlpha(c) || isDigit(c);
    }

    // Helper: Remove common leading whitespace from multi-line strings
    // Also strips leading/trailing blank lines
    static std::string dedentString(const std::string &str)
    {
        // Split into lines
        std::vector<std::string> lines;
        std::istringstream iss(str);
        std::string line;
        while (std::getline(iss, line))
            lines.push_back(line);

        if (lines.empty())
            return "";

        // Remove leading/trailing blank lines
        size_t start = 0, end = lines.size();
        while (start < end && lines[start].empty())
            start++;
        while (end > start && lines[end - 1].empty())
            end--;

        if (start >= end)
            return ""; // All blank

        // Find minimum indentation (ignoring blank lines)
        size_t minIndent = std::string::npos;
        for (size_t i = start; i < end; i++)
        {
            if (lines[i].empty())
                continue; // Skip blank lines
            size_t indent = 0;
            while (indent < lines[i].size() && (lines[i][indent] == ' ' || lines[i][indent] == '\t'))
                indent++;
            if (indent < minIndent)
                minIndent = indent;
        }

        if (minIndent == std::string::npos || minIndent == 0)
            minIndent = 0;

        // Remove common indentation from all non-blank lines and rebuild
        std::string result;
        for (size_t i = start; i < end; i++)
        {
            if (lines[i].empty())
                result += "\n";
            else
            {
                size_t offset = std::min(minIndent, lines[i].size());
                result += lines[i].substr(offset) + "\n";
            }
        }

        // Remove trailing newline that we added
        if (!result.empty() && result.back() == '\n')
            result.pop_back();

        return result;
    }

    // ---- Whitespace & comment skipping -----------------------------------------

    void Lexer::skipWhitespaceAndComments()
    {
        while (!isAtEnd())
        {
            char c = current();

            // Skip spaces and tabs (NOT newlines — those are significant)
            if (c == ' ' || c == '\t' || c == '\r')
            {
                advance();
                continue;
            }

            // Single-line comment: #
            if (c == '#')
            {
                skipSingleLineComment();
                continue;
            }

            // Multi-line comment: -->
            if (c == '-' && peek(1) == '-' && peek(2) == '>')
            {
                skipMultiLineComment();
                continue;
            }

            break;
        }
    }

    void Lexer::skipSingleLineComment()
    {
        while (!isAtEnd() && current() != '\n')
        {
            advance();
        }
        // Don't consume the \n — let the main loop handle it as a NEWLINE token
    }

    void Lexer::skipMultiLineComment()
    {
        int startLine = line_;
        advance(); // -
        advance(); // -
        advance(); // >

        while (!isAtEnd())
        {
            if (current() == '<' && peek(1) == '-' && peek(2) == '-')
            {
                advance(); // <
                advance(); // -
                advance(); // -
                return;
            }
            advance();
        }
        throw LexerError("Unterminated multi-line comment", startLine);
    }

    // ---- Token readers ----------------------------------------------------------

    Token Lexer::readNumber()
    {
        int startLine = line_;
        std::string num;

        // Check for 0x, 0o, 0b prefixes
        if (current() == '0' && !isAtEnd())
        {
            char next = peek(1);
            if (next == 'x' || next == 'X')
            {
                // Hexadecimal: 0x1F, 0xFF
                num += '0';
                advance(); // consume '0'
                num += current();
                advance(); // consume 'x'/'X'
                if (isAtEnd() || !isHexDigit(current()))
                    throw LexerError("Expected hex digit after '0x'", startLine);
                while (!isAtEnd() && (isHexDigit(current()) || current() == '_'))
                {
                    if (current() != '_')
                        num += current();
                    advance();
                }
                // Imaginary suffix
                if (!isAtEnd() && current() == 'i' && !isAlphaNumeric(peek(1)))
                {
                    advance();
                    return Token(TokenType::IMAGINARY, num, startLine);
                }
                return Token(TokenType::NUMBER, num, startLine);
            }
            if (next == 'o' || next == 'O')
            {
                // Octal: 0o77
                num += '0';
                advance(); // consume '0'
                num += current();
                advance(); // consume 'o'/'O'
                if (isAtEnd() || !(current() >= '0' && current() <= '7'))
                    throw LexerError("Expected octal digit after '0o'", startLine);
                while (!isAtEnd() && ((current() >= '0' && current() <= '7') || current() == '_'))
                {
                    if (current() != '_')
                        num += current();
                    advance();
                }
                // Imaginary suffix
                if (!isAtEnd() && current() == 'i' && !isAlphaNumeric(peek(1)))
                {
                    advance();
                    return Token(TokenType::IMAGINARY, num, startLine);
                }
                return Token(TokenType::NUMBER, num, startLine);
            }
            if (next == 'b' || next == 'B')
            {
                // Binary: 0b1010
                num += '0';
                advance(); // consume '0'
                num += current();
                advance(); // consume 'b'/'B'
                if (isAtEnd() || !(current() == '0' || current() == '1'))
                    throw LexerError("Expected binary digit after '0b'", startLine);
                while (!isAtEnd() && (current() == '0' || current() == '1' || current() == '_'))
                {
                    if (current() != '_')
                        num += current();
                    advance();
                }
                // Imaginary suffix
                if (!isAtEnd() && current() == 'i' && !isAlphaNumeric(peek(1)))
                {
                    advance();
                    return Token(TokenType::IMAGINARY, num, startLine);
                }
                return Token(TokenType::NUMBER, num, startLine);
            }
        }

        // Decimal number (with _ separator support)
        while (!isAtEnd() && (isDigit(current()) || current() == '_'))
        {
            if (current() != '_')
                num += current();
            advance();
        }

        // Decimal point followed by digits → floating point
        if (!isAtEnd() && current() == '.')
        {
            if (!isDigit(peek(1)))
                throw LexerError("Trailing decimal point without digits", startLine);
            num += '.';
            advance(); // consume '.'
            while (!isAtEnd() && (isDigit(current()) || current() == '_'))
            {
                if (current() != '_')
                    num += current();
                advance();
            }
        }

        // Scientific notation: e or E (e.g. 1e5, 1E10, 3.14e-2, 6.022E+23)
        if (!isAtEnd() && (current() == 'e' || current() == 'E'))
        {
            num += current();
            advance(); // consume 'e'/'E'
            if (!isAtEnd() && (current() == '+' || current() == '-'))
            {
                num += current();
                advance(); // consume sign
            }
            if (isAtEnd() || !isDigit(current()))
                throw LexerError("Expected digit after exponent", startLine);
            while (!isAtEnd() && (isDigit(current()) || current() == '_'))
            {
                if (current() != '_')
                    num += current();
                advance();
            }
        }

        // Imaginary suffix 'i' → IMAGINARY token (for complex numbers: 2i, 3.14i)
        if (!isAtEnd() && current() == 'i' && !isAlphaNumeric(peek(1)))
        {
            advance(); // consume 'i'
            return Token(TokenType::IMAGINARY, num, startLine);
        }

        if (!isAtEnd() && (isAlpha(current()) || current() == '_'))
            throw LexerError("Invalid suffix in number literal", startLine);

        return Token(TokenType::NUMBER, num, startLine);
    }

    Token Lexer::readString(char quoteChar)
    {
        int startLine = line_;

        // Check for triple-quoted multi-line string: """...""" or '''...'''
        bool isTripleQuote = (peek(1) == quoteChar && peek(2) == quoteChar);
        if (isTripleQuote)
        {
            advance(); // consume first quote
            advance(); // consume second quote
            advance(); // consume third quote

            std::string str;
            while (!isAtEnd())
            {
                if (current() == quoteChar && peek(1) == quoteChar && peek(2) == quoteChar)
                {
                    advance();
                    advance();
                    advance(); // consume closing triple-quote
                    // Apply dedent only to """ (double-quoted) strings, not ''' (single-quoted)
                    if (quoteChar == '"')
                        str = dedentString(str);
                    return Token(TokenType::STRING, str, startLine);
                }
                str += current();
                advance();
            }
            std::string qstr(3, quoteChar);
            throw LexerError("Unterminated multi-line string literal (expected " + qstr + ")", startLine);
        }

        // Regular string: "..." or '...'
        advance(); // consume opening quote

        // Helper: convert hex char to int value (-1 if invalid)
        auto hexVal = [](char c) -> int
        {
            if (c >= '0' && c <= '9')
                return c - '0';
            if (c >= 'a' && c <= 'f')
                return 10 + c - 'a';
            if (c >= 'A' && c <= 'F')
                return 10 + c - 'A';
            return -1;
        };

        // Helper: encode a Unicode code point as UTF-8
        auto encodeUtf8 = [](uint32_t cp, std::string &out)
        {
            if (cp <= 0x7F)
            {
                out += static_cast<char>(cp);
            }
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
        };

        std::string str;
        while (!isAtEnd() && current() != quoteChar)
        {
            if (current() == '\\')
            {
                advance(); // consume backslash
                if (isAtEnd())
                    throw LexerError("Unterminated escape in string literal", startLine);
                char esc = current();
                advance(); // consume escape character
                switch (esc)
                {
                case '"':
                    str += '"';
                    break;
                case '\'':
                    str += '\'';
                    break;
                case '\\':
                    str += '\\';
                    break;
                case 'n':
                    str += '\n';
                    break;
                case 't':
                    str += '\t';
                    break;
                case 'r':
                    str += '\r';
                    break;
                case '0':
                    str += '\0';
                    break;
                case 'a':
                    str += '\a';
                    break;
                case 'b':
                    str += '\b';
                    break;
                case 'f':
                    str += '\f';
                    break;
                case 'v':
                    str += '\v';
                    break;
                case 'x':
                {
                    // \xHH — hex byte escape (2 hex digits)
                    if (isAtEnd())
                        throw LexerError("Incomplete \\x escape in string", startLine);
                    int h1 = hexVal(current());
                    if (h1 < 0)
                        throw LexerError("Invalid hex digit in \\x escape", startLine);
                    advance();
                    if (isAtEnd())
                        throw LexerError("Incomplete \\x escape in string", startLine);
                    int h2 = hexVal(current());
                    if (h2 < 0)
                        throw LexerError("Invalid hex digit in \\x escape", startLine);
                    advance();
                    str += static_cast<char>((h1 << 4) | h2);
                    break;
                }
                case 'u':
                {
                    // \uXXXX — Unicode escape (4 hex digits)
                    uint32_t cp = 0;
                    for (int i = 0; i < 4; ++i)
                    {
                        if (isAtEnd())
                            throw LexerError("Incomplete \\u escape in string", startLine);
                        int d = hexVal(current());
                        if (d < 0)
                            throw LexerError("Invalid hex digit in \\u escape", startLine);
                        cp = (cp << 4) | d;
                        advance();
                    }
                    encodeUtf8(cp, str);
                    break;
                }
                case 'U':
                {
                    // \UXXXXXXXX — Unicode escape (8 hex digits)
                    uint32_t cp = 0;
                    for (int i = 0; i < 8; ++i)
                    {
                        if (isAtEnd())
                            throw LexerError("Incomplete \\U escape in string", startLine);
                        int d = hexVal(current());
                        if (d < 0)
                            throw LexerError("Invalid hex digit in \\U escape", startLine);
                        cp = (cp << 4) | d;
                        advance();
                    }
                    if (cp > 0x10FFFF)
                        throw LexerError("\\U escape out of Unicode range", startLine);
                    encodeUtf8(cp, str);
                    break;
                }
                default:
                    // Unknown escape — keep as-is (backslash + char)
                    str += '\\';
                    str += esc;
                    break;
                }
            }
            else
            {
                str += current();
                advance();
            }
        }

        if (isAtEnd())
        {
            throw LexerError("Unterminated string literal", startLine);
        }

        advance(); // consume closing quote
        return Token(TokenType::STRING, str, startLine);
    }
    // Helper: convert hex char to int value (-1 if invalid)
    static int hexVal(char c)
    {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return 10 + c - 'a';
        if (c >= 'A' && c <= 'F')
            return 10 + c - 'A';
        return -1;
    }

    // Helper: encode a Unicode code point as UTF-8
    static void encodeUtf8(uint32_t cp, std::string &out)
    {
        if (cp <= 0x7F)
        {
            out += static_cast<char>(cp);
        }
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
    Token Lexer::readFString(char quoteChar)
    {
        int startLine = line_;
        advance(); // consume 'f'
        bool isTripleQuote = (peek(1) == quoteChar && peek(2) == quoteChar);
        if (isTripleQuote)
        {
            advance(); // quote 1
            advance(); // quote 2
            advance(); // quote 3
        }
        else
        {
            advance(); // consume opening quote
        }

        auto atCloseQuote = [&]() -> bool
        {
            if (isTripleQuote)
                return current() == quoteChar && peek(1) == quoteChar && peek(2) == quoteChar;
            return current() == quoteChar;
        };

        std::string result;
        while (!isAtEnd() && !atCloseQuote())
        {
            if (current() == '\\')
            {
                // Escape sequence inside the f-string (outside expressions)
                advance();
                if (isAtEnd())
                    throw LexerError("Unterminated escape in f-string", startLine);
                result += '\\';
                result += current();
                advance();
                continue;
            }

            if (current() == '{')
            {
                if (peek() == '{')
                {
                    result += "{{";
                    advance();
                    advance();
                    continue;
                }
                // Start of interpolation expression
                result += '{';
                advance();

                // Read the expression until matching '}', handling nested braces and strings
                int braceDepth = 1;
                while (!isAtEnd() && braceDepth > 0)
                {
                    char c = current();

                    if (c == '\\')
                    {
                        // Escape sequence inside the expression
                        result += '\\';
                        advance();
                        if (!isAtEnd())
                        {
                            result += current();
                            advance();
                        }
                        continue;
                    }

                    if (c == '"' || c == '\'')
                    {
                        // String literal inside the expression
                        char quote = c;
                        result += quote;
                        advance();
                        while (!isAtEnd() && current() != quote)
                        {
                            if (current() == '\\')
                            {
                                result += '\\';
                                advance();
                                if (!isAtEnd())
                                {
                                    result += current();
                                    advance();
                                }
                            }
                            else
                            {
                                result += current();
                                advance();
                            }
                        }
                        if (!isAtEnd())
                        {
                            result += current(); // closing quote
                            advance();
                        }
                        continue;
                    }

                    if (c == '{')
                    {
                        braceDepth++;
                        result += c;
                        advance();
                    }
                    else if (c == '}')
                    {
                        braceDepth--;
                        if (braceDepth == 0)
                        {
                            result += c;
                            advance();
                            break;
                        }
                        else
                        {
                            result += c;
                            advance();
                        }
                    }
                    else
                    {
                        result += c;
                        advance();
                    }
                }
                if (braceDepth != 0)
                {
                    throw LexerError("Unclosed '{' in f-string interpolation", startLine);
                }
                continue;
            }

            if (current() == '}')
            {
                if (peek() == '}')
                {
                    result += "}}";
                    advance();
                    advance();
                    continue;
                }
                result += '}';
                advance();
                continue;
            }

            // Regular character
            result += current();
            advance();
        }

        if (isAtEnd())
        {
            throw LexerError("Unterminated f-string literal", startLine);
        }

        if (isTripleQuote)
        {
            advance();
            advance();
            advance();
        }
        else
        {
            advance(); // consume closing quote
        }
        return Token(TokenType::F_STRING, result, startLine);
    }

    std::string Lexer::readInterpolatedExpr(int exprStartLine)
    {
        std::string expr;
        int braceDepth = 1;

        while (!isAtEnd() && braceDepth > 0)
        {
            char c = current();

            auto readQuotedIntoExpr = [&](char q)
            {
                bool isTriple = (peek(1) == q && peek(2) == q);
                if (isTriple)
                {
                    expr += q; expr += q; expr += q;
                    advance(); advance(); advance();
                    while (!isAtEnd() && !(current() == q && peek(1) == q && peek(2) == q))
                    {
                        if (current() == '\\')
                        {
                            expr += current();
                            advance();
                            if (!isAtEnd())
                            {
                                expr += current();
                                advance();
                            }
                            continue;
                        }
                        expr += current();
                        advance();
                    }
                    if (isAtEnd())
                        throw LexerError("Unclosed triple quote in '@{' expression", exprStartLine);
                    expr += q; expr += q; expr += q;
                    advance(); advance(); advance();
                }
                else
                {
                    expr += q;
                    advance();
                    while (!isAtEnd() && current() != q)
                    {
                        if (current() == '\\')
                        {
                            expr += current();
                            advance();
                            if (!isAtEnd())
                            {
                                expr += current();
                                advance();
                            }
                            continue;
                        }
                        expr += current();
                        advance();
                    }
                    if (isAtEnd())
                        throw LexerError("Unclosed quote in '@{' expression", exprStartLine);
                    expr += current();
                    advance();
                }
            };

            // Strings: "...", '...', """...""", '''...''', r/b/f-prefixed
            if ((c == 'r' || c == 'b' || c == 'f') && (peek(1) == '"' || peek(1) == '\''))
            {
                expr += c;
                advance();
                readQuotedIntoExpr(current());
                continue;
            }

            if (c == '"' || c == '\'')
            {
                readQuotedIntoExpr(c);
                continue;
            }

            // Multi-line comments: --> ... <--
            if (c == '-' && peek(1) == '-' && peek(2) == '>')
            {
                expr += "-->";
                advance(); advance(); advance();
                while (!isAtEnd() && !(current() == '<' && peek(1) == '-' && peek(2) == '-'))
                {
                    expr += current();
                    advance();
                }
                if (isAtEnd())
                    throw LexerError("Unterminated multi-line comment in '@{' expression", exprStartLine);
                expr += "<--";
                advance(); advance(); advance();
                continue;
            }

            // Comments
            if (c == '#')
            {
                while (!isAtEnd() && current() != '\n')
                {
                    expr += current();
                    advance();
                }
                if (!isAtEnd() && current() == '\n')
                {
                    expr += current();
                    advance();
                }
                continue;
            }

            if (c == '{')
            {
                braceDepth++;
                expr += c;
                advance();
                continue;
            }

            if (c == '}')
            {
                braceDepth--;
                if (braceDepth == 0)
                {
                    advance(); // consume closing '}' of @{
                    break;
                }
                expr += c;
                advance();
                continue;
            }

            expr += c;
            advance();
        }

        if (braceDepth > 0)
        {
            throw LexerError("Unclosed '@{' in shell block", exprStartLine);
        }

        if (expr.find_first_not_of(" \t\r\n") == std::string::npos)
        {
            throw LexerError("Empty '@{}' interpolation in shell block", exprStartLine);
        }

        return expr;
    }

    Token Lexer::readShellBlock()
    {
        int startLine = line_;
        advance(); // consume opening '{'

        int depth = 1;
        std::vector<ShellSegment> segments;
        std::string currentText;
        int cmdSubstDepth = 0;
        bool inBackticks = false;

        auto flushText = [&]() {
            if (!currentText.empty())
            {
                segments.emplace_back(false, std::move(currentText), startLine, ShellQuoteContext::UNQUOTED);
                currentText.clear();
            }
        };

        while (!isAtEnd() && depth > 0)
        {
            char c = current();

            // 1. Single quotes '...'
            if (c == '\'')
            {
                currentText += c;
                advance();
                while (!isAtEnd() && current() != '\'')
                {
                    currentText += current();
                    advance();
                }
                if (isAtEnd())
                {
                    throw LexerError("Unclosed shell block", startLine);
                }
                currentText += current(); // closing '
                advance();
                continue;
            }

            // 2. Double quotes "..."
            if (c == '"')
            {
                currentText += c;
                advance();
                int dqCmdSubstDepth = 0;
                bool dqBackticks = false;

                while (!isAtEnd() && current() != '"')
                {
                    char dc = current();
                    if (dc == '\\')
                    {
                        char next = peek(1);
                        if (next == '@' && peek(2) == '{')
                        {
                            // \@{ inside double quotes -> literal @{
                            currentText += "@{";
                            advance(); // backslash
                            advance(); // at
                            advance(); // lbrace
                            continue;
                        }
                        currentText += dc;
                        advance();
                        if (!isAtEnd())
                        {
                            currentText += current();
                            advance();
                        }
                        continue;
                    }

                    if (dc == '$' && peek(1) == '(')
                    {
                        dqCmdSubstDepth++;
                        currentText += "$(";
                        advance();
                        advance();
                        continue;
                    }
                    if (dc == ')' && dqCmdSubstDepth > 0)
                    {
                        dqCmdSubstDepth--;
                        currentText += dc;
                        advance();
                        continue;
                    }
                    if (dc == '`')
                    {
                        dqBackticks = !dqBackticks;
                        currentText += dc;
                        advance();
                        continue;
                    }

                    if (dc == '@' && peek(1) == '{')
                    {
                        if (dqCmdSubstDepth > 0 || dqBackticks)
                        {
                            throw LexerError("Interpolation inside command substitution is not supported", line_);
                        }
                        flushText();
                        int exprLine = line_;
                        advance(); // @
                        advance(); // {
                        std::string exprSrc = readInterpolatedExpr(exprLine);
                        segments.emplace_back(true, std::move(exprSrc), exprLine, ShellQuoteContext::DOUBLE_QUOTES);
                        continue;
                    }

                    currentText += dc;
                    advance();
                }

                if (isAtEnd())
                {
                    throw LexerError("Unclosed shell block", startLine);
                }
                currentText += current(); // closing "
                advance();
                continue;
            }

            // 3. Comments #...\n (outside quotes)
            if (c == '#')
            {
                while (!isAtEnd() && current() != '\n')
                {
                    currentText += current();
                    advance();
                }
                if (!isAtEnd() && current() == '\n')
                {
                    currentText += current();
                    advance();
                }
                continue;
            }

            // 4. Backslash outside quotes
            if (c == '\\')
            {
                if (peek(1) == '@' && peek(2) == '{')
                {
                    // Escaped @{ outside quotes -> literal @{ with balanced depth
                    currentText += "@{";
                    depth++;
                    advance(); // backslash
                    advance(); // at
                    advance(); // lbrace
                    continue;
                }
                currentText += c;
                advance();
                if (!isAtEnd())
                {
                    currentText += current();
                    advance();
                }
                continue;
            }

            // 5. Command substitution outside quotes
            if (c == '$' && peek(1) == '(')
            {
                cmdSubstDepth++;
                currentText += "$(";
                advance();
                advance();
                continue;
            }
            if (c == ')' && cmdSubstDepth > 0)
            {
                cmdSubstDepth--;
                currentText += c;
                advance();
                continue;
            }
            if (c == '`')
            {
                inBackticks = !inBackticks;
                currentText += c;
                advance();
                continue;
            }

            // 6. Interpolation @{expr} outside quotes
            if (c == '@' && peek(1) == '{')
            {
                if (cmdSubstDepth > 0 || inBackticks)
                {
                    throw LexerError("Interpolation inside command substitution is not supported", line_);
                }
                flushText();
                int exprLine = line_;
                advance(); // @
                advance(); // {
                std::string exprSrc = readInterpolatedExpr(exprLine);
                segments.emplace_back(true, std::move(exprSrc), exprLine, ShellQuoteContext::UNQUOTED);
                continue;
            }

            // 7. Braces outside quotes
            if (c == '{')
            {
                depth++;
                currentText += c;
                advance();
                continue;
            }

            if (c == '}')
            {
                depth--;
                if (depth == 0)
                {
                    advance(); // consume closing brace
                    break;
                }
                currentText += c;
                advance();
                continue;
            }

            // 8. Normal characters
            currentText += c;
            advance();
        }

        if (depth > 0)
        {
            throw LexerError("Unclosed shell block", startLine);
        }

        flushText();
        return Token(TokenType::RAW_SHELL_BLOCK, "", startLine, std::move(segments));
    }

    // Raw string: r"..." or r'...' — backslashes are treated as literal characters
    Token Lexer::readRawString(char quoteChar)
    {
        int startLine = line_;
        advance(); // consume the 'r'
        advance(); // consume the opening quote

        std::string str;
        while (!isAtEnd() && current() != quoteChar)
        {
            str += current();
            advance();
        }

        if (isAtEnd())
        {
            throw LexerError("Unterminated raw string literal", startLine);
        }

        advance(); // consume closing quote
        return Token(TokenType::RAW_STRING, str, startLine);
    }

    // Byte string: b"..." or b'...' — supports \xHH escape sequences
    Token Lexer::readByteString(char quoteChar)
    {
        int startLine = line_;
        advance(); // consume the 'b'
        advance(); // consume the opening quote

        std::string bytes;
        while (!isAtEnd() && current() != quoteChar)
        {
            if (current() == '\\')
            {
                advance(); // consume backslash
                if (isAtEnd())
                    throw LexerError("Unterminated byte string literal", startLine);
                char esc = current();
                if (esc == 'x' || esc == 'X')
                {
                    // \xHH — two hex digits
                    advance();
                    if (isAtEnd())
                        throw LexerError("Incomplete \\x escape in byte string", startLine);
                    char h1 = current();
                    advance();
                    if (isAtEnd())
                        throw LexerError("Incomplete \\x escape in byte string", startLine);
                    char h2 = current();
                    advance();
                    auto hexVal = [](char c) -> int
                    {
                        if (c >= '0' && c <= '9')
                            return c - '0';
                        if (c >= 'a' && c <= 'f')
                            return 10 + c - 'a';
                        if (c >= 'A' && c <= 'F')
                            return 10 + c - 'A';
                        return -1;
                    };
                    int v1 = hexVal(h1), v2 = hexVal(h2);
                    if (v1 < 0 || v2 < 0)
                        throw LexerError("Invalid hex digit in \\x escape", startLine);
                    bytes += static_cast<char>((v1 << 4) | v2);
                }
                else if (esc == '0')
                {
                    bytes += '\0';
                    advance();
                }
                else if (esc == 'n')
                {
                    bytes += '\n';
                    advance();
                }
                else if (esc == 't')
                {
                    bytes += '\t';
                    advance();
                }
                else if (esc == '\\')
                {
                    bytes += '\\';
                    advance();
                }
                else if (esc == '"')
                {
                    bytes += '"';
                    advance();
                }
                else if (esc == '\'')
                {
                    bytes += '\'';
                    advance();
                }
                else if (esc == 'r')
                {
                    bytes += '\r';
                    advance();
                }
                else if (esc == 'a')
                {
                    bytes += '\a';
                    advance();
                }
                else if (esc == 'b')
                {
                    bytes += '\b';
                    advance();
                }
                else if (esc == 'f')
                {
                    bytes += '\f';
                    advance();
                }
                else if (esc == 'v')
                {
                    bytes += '\v';
                    advance();
                }
                else
                {
                    // Unknown escape — keep as-is
                    bytes += '\\';
                    bytes += esc;
                    advance();
                }
            }
            else
            {
                bytes += current();
                advance();
            }
        }

        if (isAtEnd())
            throw LexerError("Unterminated byte string literal", startLine);

        advance(); // consume closing quote
        return Token(TokenType::BYTE_STRING, bytes, startLine);
    }

    Token Lexer::readIdentifierOrKeyword()
    {
        int startLine = line_;
        std::string word;

        while (!isAtEnd() && isAlphaNumeric(current()))
        {
            word += current();
            advance();
        }

        TokenType type = lookupKeyword(word);
        return Token(type, word, startLine);
    }

    TokenType Lexer::lookupKeyword(const std::string &word)
    {
        auto &kw = keywordMap();
        auto it = kw.find(word);
        if (it != kw.end())
            return it->second;
        return TokenType::IDENTIFIER;
    }

    // ---- Main tokenize loop -----------------------------------------------------

    std::vector<Token> Lexer::tokenize()
    {
        std::vector<Token> tokens;

        while (!isAtEnd())
        {
            skipWhitespaceAndComments();
            if (isAtEnd())
                break;

            char c = current();
            int tokenLine = line_;
            int tokenCol = col_;
            size_t prevTokenCount = tokens.size();

            do
            {

            // Reset shellLexState_ if next character is not part of the expected shell block sequence
            if (c != '\n')
            {
                if (shellLexState_ == ShellLexState::AFTER_SHELL && c != '-' && c != '(' && c != '{')
                    shellLexState_ = ShellLexState::NONE;
                else if (shellLexState_ == ShellLexState::AFTER_SHELL_ARROW && !isAlpha(c))
                    shellLexState_ = ShellLexState::NONE;
                else if (shellLexState_ == ShellLexState::AFTER_SHELL_CAPTURE && c != '(' && c != '{')
                    shellLexState_ = ShellLexState::NONE;
                else if (shellLexState_ == ShellLexState::AFTER_SHELL_ARGS && c != '{')
                    shellLexState_ = ShellLexState::NONE;
            }

            // --- Newline ---
            if (c == '\n')
            {
                advance();
                // Only emit NEWLINE outside brackets/parens/braces, and collapse consecutive
                if (nestingDepth_ == 0)
                {
                    if (tokens.empty() || tokens.back().type != TokenType::NEWLINE)
                    {
                        tokens.emplace_back(TokenType::NEWLINE, "\\n", tokenLine);
                    }
                }
                continue;
            }

            // --- Number literal ---
            if (isDigit(c))
            {
                tokens.push_back(readNumber());
                continue;
            }

            // --- String literal (double quote) ---
            if (c == '"')
            {
                tokens.push_back(readString('"'));
                continue;
            }

            // --- String literal (single quote) ---
            if (c == '\'')
            {
                tokens.push_back(readString('\''));
                continue;
            }

            // --- Identifier or keyword (also handles raw string r"..."/ r'...' and byte string b"..."/ b'...') ---
            if (isAlpha(c))
            {
                // Check for raw string: r"..." or r'...'
                if (c == 'r' && (peek(1) == '"' || peek(1) == '\''))
                {
                    tokens.push_back(readRawString(peek(1)));
                    continue;
                }
                // Check for byte string: b"..." or b'...'
                if (c == 'b' && (peek(1) == '"' || peek(1) == '\''))
                {
                    tokens.push_back(readByteString(peek(1)));
                    continue;
                }
                if (c == 'f' && (peek(1) == '"' || peek(1) == '\''))
                {
                    tokens.push_back(readFString(peek(1)));
                    continue;
                }
                Token tok = readIdentifierOrKeyword();
                if (tok.type == TokenType::SHELL && shellLexState_ != ShellLexState::IN_SHELL_ARGS)
                {
                    // (inside shell(...)'s own option list, `shell` is the
                    // option name in `shell: "bash"`, not a new block)
                    shellLexState_ = ShellLexState::AFTER_SHELL;
                }
                else if (shellLexState_ == ShellLexState::AFTER_SHELL_ARROW && tok.value == "capture")
                {
                    shellLexState_ = ShellLexState::AFTER_SHELL_CAPTURE;
                }
                else if (shellLexState_ != ShellLexState::IN_SHELL_ARGS)
                {
                    shellLexState_ = ShellLexState::NONE;
                }
                tokens.push_back(std::move(tok));
                continue;
            }

            // --- Operators and delimiters ---
            // (using a dispatch approach — each character handled explicitly)

            // + and ++ and +=
            if (c == '+')
            {
                if (peek(1) == '+')
                {
                    tokens.emplace_back(TokenType::PLUS_PLUS, "++", tokenLine);
                    advance();
                    advance();
                }
                else if (peek(1) == '=')
                {
                    tokens.emplace_back(TokenType::PLUS_EQUAL, "+=", tokenLine);
                    advance();
                    advance();
                }
                else
                {
                    tokens.emplace_back(TokenType::PLUS, "+", tokenLine);
                    advance();
                }
                continue;
            }

            // - (minus), -- (decrement), -> (arrow), --> (comment already handled above)
            if (c == '-')
            {
                if (peek(1) == '-' && peek(2) == '>')
                {
                    // Multi-line comment start (shouldn't reach here if skipWhitespaceAndComments ran,
                    // but guard just in case)
                    skipMultiLineComment();
                }
                else if (peek(1) == '-')
                {
                    tokens.emplace_back(TokenType::MINUS_MINUS, "--", tokenLine);
                    advance();
                    advance();
                }
                else if (peek(1) == '>')
                {
                    tokens.emplace_back(TokenType::ARROW, "->", tokenLine);
                    advance();
                    advance();
                    if (shellLexState_ == ShellLexState::AFTER_SHELL)
                        shellLexState_ = ShellLexState::AFTER_SHELL_ARROW;
                    else if (shellLexState_ != ShellLexState::IN_SHELL_ARGS)
                        shellLexState_ = ShellLexState::NONE;
                }
                else if (peek(1) == '=')
                {
                    tokens.emplace_back(TokenType::MINUS_EQUAL, "-=", tokenLine);
                    advance();
                    advance();
                }
                else
                {
                    tokens.emplace_back(TokenType::MINUS, "-", tokenLine);
                    advance();
                }
                continue;
            }

            if (c == '*')
            {
                if (peek(1) == '*' && peek(2) == '=')
                {
                    tokens.emplace_back(TokenType::STAR_STAR_EQUAL, "**=", tokenLine);
                    advance();
                    advance();
                    advance();
                }
                else if (peek(1) == '*')
                {
                    tokens.emplace_back(TokenType::STAR_STAR, "**", tokenLine);
                    advance();
                    advance();
                }
                else if (peek(1) == '=')
                {
                    tokens.emplace_back(TokenType::STAR_EQUAL, "*=", tokenLine);
                    advance();
                    advance();
                }
                else
                {
                    tokens.emplace_back(TokenType::STAR, "*", tokenLine);
                    advance();
                }
                continue;
            }

            if (c == '/')
            {
                if (peek(1) == '=')
                {
                    tokens.emplace_back(TokenType::SLASH_EQUAL, "/=", tokenLine);
                    advance();
                    advance();
                }
                else
                {
                    tokens.emplace_back(TokenType::SLASH, "/", tokenLine);
                    advance();
                }
                continue;
            }

            if (c == '%')
            {
                if (peek(1) == '=')
                {
                    tokens.emplace_back(TokenType::PERCENT_EQUAL, "%=", tokenLine);
                    advance();
                    advance();
                }
                else
                {
                    tokens.emplace_back(TokenType::PERCENT, "%", tokenLine);
                    advance();
                }
                continue;
            }

            // = and == and =>
            if (c == '=')
            {
                if (peek(1) == '=')
                {
                    tokens.emplace_back(TokenType::EQUAL_EQUAL, "==", tokenLine);
                    advance();
                    advance();
                }
                else if (peek(1) == '>')
                {
                    tokens.emplace_back(TokenType::FAT_ARROW, "=>", tokenLine);
                    advance();
                    advance();
                }
                else
                {
                    tokens.emplace_back(TokenType::EQUAL, "=", tokenLine);
                    advance();
                }
                continue;
            }

            // ! and !=
            if (c == '!')
            {
                if (peek(1) == '=')
                {
                    tokens.emplace_back(TokenType::BANG_EQUAL, "!=", tokenLine);
                    advance();
                    advance();
                }
                else
                {
                    tokens.emplace_back(TokenType::BANG, "!", tokenLine);
                    advance();
                }
                continue;
            }

            // > / >= / >> / >>=
            if (c == '>')
            {
                if (peek(1) == '>' && peek(2) == '=')
                {
                    tokens.emplace_back(TokenType::RSHIFT_EQUAL, ">>=", tokenLine);
                    advance();
                    advance();
                    advance();
                }
                else if (peek(1) == '>')
                {
                    tokens.emplace_back(TokenType::RSHIFT, ">>", tokenLine);
                    advance();
                    advance();
                }
                else if (peek(1) == '=')
                {
                    tokens.emplace_back(TokenType::GREATER_EQUAL, ">=", tokenLine);
                    advance();
                    advance();
                }
                else
                {
                    tokens.emplace_back(TokenType::GREATER, ">", tokenLine);
                    advance();
                }
                continue;
            }

            // < / <= / << / <<=
            if (c == '<')
            {
                if (peek(1) == '<' && peek(2) == '=')
                {
                    tokens.emplace_back(TokenType::LSHIFT_EQUAL, "<<=", tokenLine);
                    advance();
                    advance();
                    advance();
                }
                else if (peek(1) == '<')
                {
                    tokens.emplace_back(TokenType::LSHIFT, "<<", tokenLine);
                    advance();
                    advance();
                }
                else if (peek(1) == '=')
                {
                    tokens.emplace_back(TokenType::LESS_EQUAL, "<=", tokenLine);
                    advance();
                    advance();
                }
                else
                {
                    tokens.emplace_back(TokenType::LESS, "<", tokenLine);
                    advance();
                }
                continue;
            }

            if (c == '.')
            {
                if (peek(1) == '.' && peek(2) == '.')
                {
                    tokens.emplace_back(TokenType::ELLIPSIS, "...", tokenLine);
                    advance();
                    advance();
                    advance();
                }
                else
                {
                    tokens.emplace_back(TokenType::DOT, ".", tokenLine);
                    advance();
                }
                continue;
            }

            // Delimiters with nesting tracking
            if (c == '(')
            {
                tokens.emplace_back(TokenType::LPAREN, "(", tokenLine);
                nestingDepth_++;
                advance();
                if (shellLexState_ == ShellLexState::AFTER_SHELL ||
                    shellLexState_ == ShellLexState::AFTER_SHELL_CAPTURE)
                {
                    shellLexState_ = ShellLexState::IN_SHELL_ARGS;
                    shellArgsParenDepth_ = nestingDepth_;
                }
                continue;
            }
            if (c == ')')
            {
                tokens.emplace_back(TokenType::RPAREN, ")", tokenLine);
                if (shellLexState_ == ShellLexState::IN_SHELL_ARGS && nestingDepth_ == shellArgsParenDepth_)
                {
                    shellLexState_ = ShellLexState::AFTER_SHELL_ARGS;
                }
                if (nestingDepth_ > 0)
                    nestingDepth_--;
                advance();
                continue;
            }
            if (c == '[')
            {
                tokens.emplace_back(TokenType::LBRACKET, "[", tokenLine);
                nestingDepth_++;
                advance();
                continue;
            }
            if (c == ']')
            {
                tokens.emplace_back(TokenType::RBRACKET, "]", tokenLine);
                if (nestingDepth_ > 0)
                    nestingDepth_--;
                advance();
                continue;
            }
            if (c == '{')
            {
                if (shellLexState_ == ShellLexState::AFTER_SHELL ||
                    shellLexState_ == ShellLexState::AFTER_SHELL_CAPTURE ||
                    shellLexState_ == ShellLexState::AFTER_SHELL_ARGS)
                {
                    shellLexState_ = ShellLexState::NONE;
                    tokens.push_back(readShellBlock());
                    continue;
                }
                tokens.emplace_back(TokenType::LBRACE, "{", tokenLine);
                nestingDepth_++;
                advance();
                continue;
            }
            if (c == '}')
            {
                tokens.emplace_back(TokenType::RBRACE, "}", tokenLine);
                if (nestingDepth_ > 0)
                    nestingDepth_--;
                advance();
                continue;
            }

            if (c == ',')
            {
                tokens.emplace_back(TokenType::COMMA, ",", tokenLine);
                advance();
                continue;
            }
            if (c == ':')
            {
                tokens.emplace_back(TokenType::COLON, ":", tokenLine);
                advance();
                continue;
            }
            if (c == ';')
            {
                tokens.emplace_back(TokenType::SEMICOLON, ";", tokenLine);
                advance();
                continue;
            }

            // |> / || / |= / |
            if (c == '|')
            {
                if (peek(1) == '>')
                {
                    tokens.emplace_back(TokenType::PIPE, "|>", tokenLine);
                    advance();
                    advance();
                }
                else if (peek(1) == '|')
                {
                    tokens.emplace_back(TokenType::PIPE_PIPE, "||", tokenLine);
                    advance();
                    advance();
                }
                else if (peek(1) == '=')
                {
                    tokens.emplace_back(TokenType::PIPE_EQUAL, "|=", tokenLine);
                    advance();
                    advance();
                }
                else
                {
                    tokens.emplace_back(TokenType::BAR, "|", tokenLine);
                    advance();
                }
                continue;
            }

            // & / && / &=
            if (c == '&')
            {
                if (peek(1) == '&')
                {
                    tokens.emplace_back(TokenType::AMP_AMP, "&&", tokenLine);
                    advance();
                    advance();
                }
                else if (peek(1) == '=')
                {
                    tokens.emplace_back(TokenType::AMP_EQUAL, "&=", tokenLine);
                    advance();
                    advance();
                }
                else
                {
                    tokens.emplace_back(TokenType::AMP, "&", tokenLine);
                    advance();
                }
                continue;
            }

            // ^ / ^=
            if (c == '^')
            {
                if (peek(1) == '=')
                {
                    tokens.emplace_back(TokenType::CARET_EQUAL, "^=", tokenLine);
                    advance();
                    advance();
                }
                else
                {
                    tokens.emplace_back(TokenType::CARET, "^", tokenLine);
                    advance();
                }
                continue;
            }

            // @ (decorator)
            if (c == '@')
            {
                tokens.emplace_back(TokenType::AT, "@", tokenLine);
                advance();
                continue;
            }

            // ~ (smart-cast prefix)
            if (c == '~')
            {
                tokens.emplace_back(TokenType::TILDE, "~", tokenLine);
                advance();
                continue;
            }

            // $ (shell command: collect rest of line as command string)
            if (c == '$')
            {
                int cmdLine = tokenLine;
                advance(); // consume $
                std::string cmd;
                while (pos_ < source_.size() && source_[pos_] != '\n')
                {
                    cmd += source_[pos_];
                    advance();
                }
                // Trim trailing whitespace
                while (!cmd.empty() && (cmd.back() == ' ' || cmd.back() == '\r' || cmd.back() == '\t'))
                    cmd.pop_back();
                tokens.emplace_back(TokenType::SHELL_CMD, cmd, cmdLine);
                continue;
            }

            // Unknown character
            throw LexerError("Unexpected character '" + std::string(1, c) + "'", tokenLine);
            } while (false);

            for (size_t k = prevTokenCount; k < tokens.size(); ++k)
            {
                tokens[k].col = tokenCol;
                tokens[k].endLine = line_;
                tokens[k].endCol = col_;
            }
        }

        // Remove trailing NEWLINE before EOF
        if (!tokens.empty() && tokens.back().type == TokenType::NEWLINE)
        {
            tokens.pop_back();
        }

        tokens.emplace_back(TokenType::EOF_TOKEN, "", line_, col_, line_, col_);
        return tokens;
    }

} // namespace xell
