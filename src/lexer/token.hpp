#pragma once

#include <string>
#include <unordered_map>
#include <vector>

namespace xell
{

// <windows.h> defines IN (and OUT/OPTIONAL) as empty annotation macros,
// which would erase TokenType::IN when it is included first.
#ifdef IN
#undef IN
#endif

    enum class TokenType
    {
        // Literals
        NUMBER,
        IMAGINARY, // number with 'i' suffix, e.g. 2i, 3.14i
        STRING,
        RAW_STRING,

        // Boolean & None keywords (also used as literals)
        TRUE_KW,
        FALSE_KW,
        NONE_KW,

        // Control flow keywords
        FN,
        GIVE,
        IF,
        ELIF,
        ELSE,
        FOR,
        WHILE,
        IN,
        BREAK,
        CONTINUE,
        TRY,
        CATCH,
        FINALLY,
        THROW,
        INCASE,
        LET,  // let ... be (RAII / context manager)
        BE,   // let ... be (RAII / context manager)
        LOOP, // loop : ... ; (infinite loop)
        DO,   // do : ... ; while condition

        // Import / module keywords
        BRING,
        FROM,
        AS,
        MODULE,
        EXPORT,
        REQUIRES,

        // Enum keyword
        ENUM,

        // OOP keywords
        STRUCT,
        CLASS,
        INHERITS,
        IMMUTABLE, // immutable binding: immutable x = expr
        PRIVATE,
        PROTECTED,
        PUBLIC,
        STATIC,
        INTERFACE,
        IMPLEMENTS,
        ABSTRACT,
        MIXIN,
        WITH,

        // Generator keyword
        YIELD,

        // Async keywords
        ASYNC,
        AWAIT,

        // Logical keywords
        AND,
        OR,
        NOT,

        // Comparison keywords
        IS,
        EQ,
        NE,
        GT,
        LT,
        GE,
        LE,

        // Pattern matching keywords
        BELONG, // 'belong' — type check in incase
        BIND,   // 'bind'   — capture in incase

        // Utility keyword
        OF,

        // Arithmetic operators
        PLUS,
        MINUS,
        STAR,
        SLASH,
        PERCENT, // %

        // Increment / decrement
        PLUS_PLUS,   // ++
        MINUS_MINUS, // --

        // Assignment & comparison operators
        EQUAL,       // =
        EQUAL_EQUAL, // ==
        BANG,        // !   (standalone NOT)
        BANG_EQUAL,  // !=

        // Augmented assignment
        PLUS_EQUAL,      // +=
        MINUS_EQUAL,     // -=
        STAR_EQUAL,      // *=
        SLASH_EQUAL,     // /=
        PERCENT_EQUAL,   // %=
        STAR_STAR,       // **
        STAR_STAR_EQUAL, // **=

        // Relational operators
        GREATER,       // >
        LESS,          // <
        GREATER_EQUAL, // >=
        LESS_EQUAL,    // <=

        // Access operators
        ARROW,     // ->
        FAT_ARROW, // =>
        DOT,       // .
        ELLIPSIS,  // ...
        AT,        // @ (decorator)

        // Delimiters
        LPAREN,    // (
        RPAREN,    // )
        LBRACKET,  // [
        RBRACKET,  // ]
        LBRACE,    // {
        RBRACE,    // }
        COMMA,     // ,
        COLON,     // :
        SEMICOLON, // ;

        // Shell operators
        PIPE,      // |> (pipe operator)
        AMP_AMP,   // &&
        PIPE_PIPE, // ||

        // Bitwise operators
        BAR,          // | (bitwise OR)
        AMP,          // &
        CARET,        // ^
        LSHIFT,       // <<
        RSHIFT,       // >>
        AMP_EQUAL,    // &=
        PIPE_EQUAL,   // |=
        CARET_EQUAL,  // ^=
        LSHIFT_EQUAL, // <<=
        RSHIFT_EQUAL, // >>=

        // Prefix operator
        TILDE, // ~ (bitwise NOT / smart-cast prefix)

        // Shell command: $cmd args...
        SHELL_CMD,
        SHELL,            // shell keyword
        RAW_SHELL_BLOCK,  // raw shell { ... } block

        // Special
        IDENTIFIER,
        NEWLINE,
        BYTE_STRING, // b"..." byte string literal

        F_STRING,   // f"..."  (interpolated string)
        EOF_TOKEN
    };

    inline const std::unordered_map<int, std::string> &tokenTypeNames()
    {
        static const std::unordered_map<int, std::string> map = {
            {(int)TokenType::NUMBER, "NUMBER"},
            {(int)TokenType::IMAGINARY, "IMAGINARY"},
            {(int)TokenType::STRING, "STRING"},
            {(int)TokenType::RAW_STRING, "RAW_STRING"},
            {(int)TokenType::TRUE_KW, "TRUE"},
            {(int)TokenType::FALSE_KW, "FALSE"},
            {(int)TokenType::NONE_KW, "NONE"},
            {(int)TokenType::FN, "FN"},
            {(int)TokenType::GIVE, "GIVE"},
            {(int)TokenType::IF, "IF"},
            {(int)TokenType::ELIF, "ELIF"},
            {(int)TokenType::ELSE, "ELSE"},
            {(int)TokenType::FOR, "FOR"},
            {(int)TokenType::WHILE, "WHILE"},
            {(int)TokenType::IN, "IN"},
            {(int)TokenType::BREAK, "BREAK"},
            {(int)TokenType::CONTINUE, "CONTINUE"},
            {(int)TokenType::TRY, "TRY"},
            {(int)TokenType::CATCH, "CATCH"},
            {(int)TokenType::FINALLY, "FINALLY"},
            {(int)TokenType::THROW, "THROW"},
            {(int)TokenType::INCASE, "INCASE"},
            {(int)TokenType::LET, "LET"},
            {(int)TokenType::BE, "BE"},
            {(int)TokenType::LOOP, "LOOP"},
            {(int)TokenType::DO, "DO"},
            {(int)TokenType::BRING, "BRING"},
            {(int)TokenType::FROM, "FROM"},
            {(int)TokenType::AS, "AS"},
            {(int)TokenType::MODULE, "MODULE"},
            {(int)TokenType::EXPORT, "EXPORT"},
            {(int)TokenType::REQUIRES, "REQUIRES"},
            {(int)TokenType::ENUM, "ENUM"},
            {(int)TokenType::STRUCT, "STRUCT"},
            {(int)TokenType::CLASS, "CLASS"},
            {(int)TokenType::INHERITS, "INHERITS"},
            {(int)TokenType::IMMUTABLE, "IMMUTABLE"},
            {(int)TokenType::PRIVATE, "PRIVATE"},
            {(int)TokenType::PROTECTED, "PROTECTED"},
            {(int)TokenType::PUBLIC, "PUBLIC"},
            {(int)TokenType::STATIC, "STATIC"},
            {(int)TokenType::INTERFACE, "INTERFACE"},
            {(int)TokenType::IMPLEMENTS, "IMPLEMENTS"},
            {(int)TokenType::ABSTRACT, "ABSTRACT"},
            {(int)TokenType::MIXIN, "MIXIN"},
            {(int)TokenType::WITH, "WITH"},
            {(int)TokenType::YIELD, "YIELD"},
            {(int)TokenType::ASYNC, "ASYNC"},
            {(int)TokenType::AWAIT, "AWAIT"},
            {(int)TokenType::AND, "AND"},
            {(int)TokenType::OR, "OR"},
            {(int)TokenType::NOT, "NOT"},
            {(int)TokenType::IS, "IS"},
            {(int)TokenType::EQ, "EQ"},
            {(int)TokenType::NE, "NE"},
            {(int)TokenType::GT, "GT"},
            {(int)TokenType::LT, "LT"},
            {(int)TokenType::GE, "GE"},
            {(int)TokenType::LE, "LE"},
            {(int)TokenType::BELONG, "BELONG"},
            {(int)TokenType::BIND, "BIND"},
            {(int)TokenType::OF, "OF"},
            {(int)TokenType::PLUS, "PLUS"},
            {(int)TokenType::MINUS, "MINUS"},
            {(int)TokenType::STAR, "STAR"},
            {(int)TokenType::SLASH, "SLASH"},
            {(int)TokenType::PERCENT, "PERCENT"},
            {(int)TokenType::PLUS_PLUS, "PLUS_PLUS"},
            {(int)TokenType::MINUS_MINUS, "MINUS_MINUS"},
            {(int)TokenType::EQUAL, "EQUAL"},
            {(int)TokenType::EQUAL_EQUAL, "EQUAL_EQUAL"},
            {(int)TokenType::BANG, "BANG"},
            {(int)TokenType::BANG_EQUAL, "BANG_EQUAL"},
            {(int)TokenType::PLUS_EQUAL, "PLUS_EQUAL"},
            {(int)TokenType::MINUS_EQUAL, "MINUS_EQUAL"},
            {(int)TokenType::STAR_EQUAL, "STAR_EQUAL"},
            {(int)TokenType::SLASH_EQUAL, "SLASH_EQUAL"},
            {(int)TokenType::PERCENT_EQUAL, "PERCENT_EQUAL"},
            {(int)TokenType::STAR_STAR, "STAR_STAR"},
            {(int)TokenType::STAR_STAR_EQUAL, "STAR_STAR_EQUAL"},
            {(int)TokenType::GREATER, "GREATER"},
            {(int)TokenType::LESS, "LESS"},
            {(int)TokenType::GREATER_EQUAL, "GREATER_EQUAL"},
            {(int)TokenType::LESS_EQUAL, "LESS_EQUAL"},
            {(int)TokenType::ARROW, "ARROW"},
            {(int)TokenType::FAT_ARROW, "FAT_ARROW"},
            {(int)TokenType::DOT, "DOT"},
            {(int)TokenType::ELLIPSIS, "ELLIPSIS"},
            {(int)TokenType::AT, "AT"},
            {(int)TokenType::LPAREN, "LPAREN"},
            {(int)TokenType::RPAREN, "RPAREN"},
            {(int)TokenType::LBRACKET, "LBRACKET"},
            {(int)TokenType::RBRACKET, "RBRACKET"},
            {(int)TokenType::LBRACE, "LBRACE"},
            {(int)TokenType::RBRACE, "RBRACE"},
            {(int)TokenType::COMMA, "COMMA"},
            {(int)TokenType::COLON, "COLON"},
            {(int)TokenType::SEMICOLON, "SEMICOLON"},
            {(int)TokenType::PIPE, "PIPE"},
            {(int)TokenType::AMP_AMP, "AMP_AMP"},
            {(int)TokenType::PIPE_PIPE, "PIPE_PIPE"},
            {(int)TokenType::BAR, "BAR"},
            {(int)TokenType::AMP, "AMP"},
            {(int)TokenType::CARET, "CARET"},
            {(int)TokenType::LSHIFT, "LSHIFT"},
            {(int)TokenType::RSHIFT, "RSHIFT"},
            {(int)TokenType::AMP_EQUAL, "AMP_EQUAL"},
            {(int)TokenType::PIPE_EQUAL, "PIPE_EQUAL"},
            {(int)TokenType::CARET_EQUAL, "CARET_EQUAL"},
            {(int)TokenType::LSHIFT_EQUAL, "LSHIFT_EQUAL"},
            {(int)TokenType::RSHIFT_EQUAL, "RSHIFT_EQUAL"},
            {(int)TokenType::TILDE, "TILDE"},
            {(int)TokenType::SHELL_CMD, "SHELL_CMD"},
            {(int)TokenType::SHELL, "SHELL"},
            {(int)TokenType::RAW_SHELL_BLOCK, "RAW_SHELL_BLOCK"},
            {(int)TokenType::IDENTIFIER, "IDENTIFIER"},
            {(int)TokenType::NEWLINE, "NEWLINE"},
            {(int)TokenType::BYTE_STRING, "BYTE_STRING"},
            {(int)TokenType::F_STRING, "F_STRING"},
            {(int)TokenType::EOF_TOKEN, "EOF"},
        };
        return map;
    }

    inline std::string tokenTypeToString(TokenType type)
    {
        auto &names = tokenTypeNames();
        auto it = names.find((int)type);
        if (it != names.end())
            return it->second;
        return "UNKNOWN";
    }

    enum class ShellQuoteContext
    {
        UNQUOTED,
        DOUBLE_QUOTES
    };

    struct ShellSegment
    {
        bool isExpr = false;
        std::string text;
        int line = 0;
        ShellQuoteContext quoteContext = ShellQuoteContext::UNQUOTED;

        ShellSegment() = default;
        ShellSegment(bool isExpr, std::string text, int line,
                     ShellQuoteContext quoteContext = ShellQuoteContext::UNQUOTED)
            : isExpr(isExpr), text(std::move(text)), line(line), quoteContext(quoteContext) {}
    };

    struct Token
    {
        TokenType type;
        std::string value;
        int line;
        int col = 0;
        int endLine = 0;
        int endCol = 0;
        std::vector<ShellSegment> segments;

        Token(TokenType type, std::string value, int line, int col = 0, int endLine = 0, int endCol = 0)
            : type(type), value(std::move(value)), line(line), col(col), endLine(endLine), endCol(endCol) {}

        Token(TokenType type, std::string value, int line, std::vector<ShellSegment> segments,
              int col = 0, int endLine = 0, int endCol = 0)
            : type(type), value(std::move(value)), line(line), col(col), endLine(endLine), endCol(endCol),
              segments(std::move(segments)) {}
    };

} // namespace xell
