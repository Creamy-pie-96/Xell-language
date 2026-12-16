#pragma once

// =============================================================================
// PegErrorMapper — turns a cpp-peglib syntax failure into a Xell diagnostic
// =============================================================================
// The grammar carries no error-recovery rules. When a parse fails, the engine
// hands the failure (furthest position, expected literals/rules) to this
// mapper, which crafts the messages the legacy hand-written parser used to
// produce (src/parser/parser.cpp, src/lexer/lexer.cpp):
//
//   1. lexical diagnostics read off the source at the failure position
//      (unterminated strings, `1.`, `0x` without digits, bad number suffix);
//   2. structural diagnostics from a second, traced parse that finds the
//      innermost block construct that reached the failure position
//      ("Expected ';' to close if statement", missing catch/finally, ...);
//   3. otherwise peglib's generic "unexpected X, expecting Y" text.
//
// The traced parse runs only after a failure, so successful parses pay
// nothing for diagnostics.
// =============================================================================

#include "../PEG/peglib.h"
#include "../common/dialect_convert.hpp"
#include <algorithm>
#include <cctype>
#include <map>
#include <string>
#include <vector>

namespace xell
{
    namespace peg_frontend
    {

        struct PegFailure
        {
            size_t line = 1;
            size_t col = 1;
            size_t position = 0; // byte offset in the parsed text
            std::string unexpected;
            std::vector<std::string> expectedLiterals;
            std::vector<std::string> expectedRules;
            std::string message; // custom message from the grammar, if any
        };

        struct MappedError
        {
            std::string message;
            int line = 1;
            int col = 1;
            bool lexical = false; // legacy reported these as LexerError
        };

        class PegErrorMapper
        {
        public:
            /// `text` is the text that was parsed (after layout preprocessing);
            /// `parser` is the loaded parser, used for the traced re-parse.
            static MappedError map(const PegFailure &f, const std::string &text,
                                   const dialect::XesyConfig &cfg, peg::parser *parser)
            {
                MappedError out;
                out.line = static_cast<int>(f.line);
                out.col = static_cast<int>(f.col);

                if (lexical(f, text, out))
                {
                    out.lexical = true;
                    return out;
                }
                if (parser && structural(f, text, cfg, *parser, out))
                    return out;
                out.message = generic(f);
                return out;
            }

            /// Construct names used in "Expected ';' to close <name>" messages
            /// (legacy parser wording).
            static const std::map<std::string, std::string> &blockConstructs()
            {
                static const std::map<std::string, std::string> m = {
                    {"IfStmt", "if statement"},
                    {"ElifBranch", "if statement"},
                    {"ForStmt", "for block"},
                    {"WhileStmt", "while block"},
                    {"LoopStmt", "loop block"},
                    {"DoWhileStmt", "do block"},
                    {"FnDef", "function body"},
                    {"LambdaExpr", "lambda body"},
                    {"LambdaExpr_B", "lambda body"},
                    {"ClassDef", "class definition"},
                    {"StructDef", "struct definition"},
                    {"InterfaceDef", "interface definition"},
                    {"EnumDef", "enum definition"},
                    {"ModuleDef", "module block"},
                    {"TryCatchStmt", "try statement"},
                    {"InCaseStmt", "incase statement"},
                    {"InCaseExpr", "incase expression"},
                    {"LetStmt", "let ... be block"},
                    {"ForExpr", "for expression"},
                    {"WhileExpr", "while expression"},
                    {"LoopExpr", "loop expression"},
                    {"PropertyGet", "property body"},
                    {"PropertySet", "property body"},
                    {"InCaseBranch", "incase clause"},
                    {"IfExpr", "if expression"},
                    {"IfExpr_B", "if expression"},
                    {"InCaseExpr_B", "incase expression"},
                };
                return m;
            }

        private:
            static bool isDigit(char c) { return c >= '0' && c <= '9'; }
            static bool isIdent(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

            static void lineColAt(const std::string &text, size_t pos, int &line, int &col)
            {
                line = 1;
                col = 1;
                for (size_t i = 0; i < pos && i < text.size(); ++i)
                {
                    if (text[i] == '\n')
                    {
                        line++;
                        col = 1;
                    }
                    else
                        col++;
                }
            }

            /// Start of the number literal that ends at or contains `pos`.
            static size_t numberStart(const std::string &text, size_t pos)
            {
                size_t b = pos;
                while (b > 0 && (isIdent(text[b - 1]) || text[b - 1] == '.'))
                    b--;
                while (b < pos && !isDigit(text[b]))
                    b++;
                return b;
            }

            static bool lexical(const PegFailure &f, const std::string &text, MappedError &out)
            {
                size_t p = std::min(f.position, text.size());

                // Unterminated string literal: an opening quote at the failure
                // position whose line has no closing quote.
                {
                    size_t q = p;
                    while (q < text.size() && (text[q] == ' ' || text[q] == '\t'))
                        q++;
                    size_t start = q;
                    if (q < text.size() && (text[q] == 'f' || text[q] == 'b' || text[q] == 'r') &&
                        q + 1 < text.size() && (text[q + 1] == '"' || text[q + 1] == '\''))
                        q++;
                    if (q < text.size() && (text[q] == '"' || text[q] == '\''))
                    {
                        char quote = text[q];
                        bool triple = q + 2 < text.size() && text[q + 1] == quote && text[q + 2] == quote;
                        bool closed = false;
                        if (triple)
                            closed = text.find(std::string(3, quote), q + 3) != std::string::npos;
                        else
                        {
                            for (size_t i = q + 1; i < text.size() && text[i] != '\n'; ++i)
                            {
                                if (text[i] == '\\' && !(q > start && text[start] == 'r'))
                                {
                                    i++;
                                    continue;
                                }
                                if (text[i] == quote)
                                {
                                    closed = true;
                                    break;
                                }
                            }
                        }
                        if (!closed)
                        {
                            lineColAt(text, start, out.line, out.col);
                            if (triple)
                                out.message = "Unterminated multi-line string literal (expected " +
                                              std::string(3, quote) + ")";
                            else if (text[start] == 'f')
                                out.message = "Unterminated f-string literal";
                            else if (text[start] == 'b')
                                out.message = "Unterminated byte string literal";
                            else if (text[start] == 'r')
                                out.message = "Unterminated raw string literal";
                            else
                                out.message = "Unterminated string literal";
                            return true;
                        }
                    }
                }

                // Number literal diagnostics: look at the literal touching p.
                size_t ns = numberStart(text, p);
                if (ns < text.size() && isDigit(text[ns]) && (ns == 0 || !isIdent(text[ns - 1])))
                {
                    size_t e = ns;
                    while (e < text.size() && (isIdent(text[e]) || (text[e] == '.' && e + 1 < text.size() && isDigit(text[e + 1]))))
                        e++;
                    if (e + 1 >= p || e >= p)
                    {
                        lineColAt(text, ns, out.line, out.col);
                        std::string lit = text.substr(ns, e - ns);
                        if (lit.size() >= 2 && lit[0] == '0' && (lit[1] == 'x' || lit[1] == 'X') &&
                            (lit.size() == 2 || !std::isxdigit(static_cast<unsigned char>(lit[2]))))
                        {
                            out.message = "Expected hex digit after '0x'";
                            return true;
                        }
                        if (lit.size() >= 2 && lit[0] == '0' && (lit[1] == 'o' || lit[1] == 'O') &&
                            (lit.size() == 2 || lit[2] < '0' || lit[2] > '7'))
                        {
                            out.message = "Expected octal digit after '0o'";
                            return true;
                        }
                        if (lit.size() >= 2 && lit[0] == '0' && (lit[1] == 'b' || lit[1] == 'B') &&
                            (lit.size() == 2 || (lit[2] != '0' && lit[2] != '1')))
                        {
                            out.message = "Expected binary digit after '0b'";
                            return true;
                        }
                        if (e < text.size() && text[e] == '.' && (e + 1 >= text.size() || !isDigit(text[e + 1])) &&
                            lit.find_first_not_of("0123456789_") == std::string::npos)
                        {
                            out.message = "Trailing decimal point without digits";
                            return true;
                        }
                        size_t k = 0;
                        while (k < lit.size() && (isDigit(lit[k]) || lit[k] == '_' || lit[k] == '.'))
                            k++;
                        if (k < lit.size() && (lit[k] == 'e' || lit[k] == 'E'))
                        {
                            size_t d = k + 1;
                            if (d < lit.size() && (lit[d] == '+' || lit[d] == '-'))
                                d++;
                            if (d >= lit.size() || !isDigit(lit[d]))
                            {
                                out.message = "Expected digit after exponent";
                                return true;
                            }
                        }
                        else if (k < lit.size() && lit[k] != 'i' && lit.compare(0, 2, "0x") != 0 &&
                                 lit.compare(0, 2, "0X") != 0 && lit.compare(0, 2, "0o") != 0 &&
                                 lit.compare(0, 2, "0O") != 0 && lit.compare(0, 2, "0b") != 0 &&
                                 lit.compare(0, 2, "0B") != 0)
                        {
                            out.message = "Invalid suffix in number literal";
                            return true;
                        }
                    }
                }

                // Unterminated block comment
                {
                    size_t open = text.rfind("-->", p);
                    if (open != std::string::npos && text.find("<--", open + 3) == std::string::npos &&
                        p >= text.size() - 1)
                    {
                        lineColAt(text, open, out.line, out.col);
                        out.message = "Unterminated multi-line comment";
                        return true;
                    }
                }
                return false;
            }

            struct Frame
            {
                std::string rule;
                size_t start = 0;
                size_t reach = 0; // furthest position entered while on the stack
            };

            static bool structural(const PegFailure &f, const std::string &text,
                                   const dialect::XesyConfig &cfg, peg::parser &parser, MappedError &out)
            {
                const auto &constructs = blockConstructs();
                std::vector<Frame> stack;
                Frame best;
                bool found = false;
                const size_t errPos = std::min(f.position, text.size());

                parser.enable_trace(
                    [&](const peg::Ope &ope, const char *s, size_t, const peg::SemanticValues &,
                        const peg::Context &c, const std::any &, std::any &)
                    {
                        auto *h = dynamic_cast<const peg::Holder *>(&ope);
                        size_t pos = static_cast<size_t>(s - c.s);
                        if (!stack.empty())
                            stack.back().reach = std::max(stack.back().reach, pos);
                        if (h && constructs.count(h->name()))
                            stack.push_back({h->name(), pos, pos});
                    },
                    [&](const peg::Ope &ope, const char *, size_t, const peg::SemanticValues &,
                        const peg::Context &, const std::any &, size_t len, std::any &)
                    {
                        auto *h = dynamic_cast<const peg::Holder *>(&ope);
                        if (!h || stack.empty() || stack.back().rule != h->name())
                            return;
                        Frame fr = stack.back();
                        stack.pop_back();
                        if (!stack.empty())
                            stack.back().reach = std::max(stack.back().reach, fr.reach);
                        if (peg::fail(len) && fr.reach >= errPos && fr.start < errPos &&
                            (!found || fr.start >= best.start))
                        {
                            best = fr;
                            found = true;
                        }
                    });
                std::shared_ptr<peg::Ast> ignored;
                parser.set_error_reporter([](const peg::ErrorReport &) {});
                parser.parse_n(text.data(), text.size(), ignored);
                parser.enable_trace(nullptr, nullptr);
                if (!found)
                    return false;
                auto expectsKw = [&](const char *rule, const char *canonical)
                {
                    if (std::find(f.expectedRules.begin(), f.expectedRules.end(), rule) != f.expectedRules.end())
                        return true;
                    auto kw = cfg.keywords.find(canonical);
                    const std::string word = kw != cfg.keywords.end() ? kw->second : canonical;
                    return std::find(f.expectedLiterals.begin(), f.expectedLiterals.end(), word) != f.expectedLiterals.end();
                };
                const bool wantsElse = expectsKw("KW_ELSE", "else") || expectsKw("KW_ELIF", "elif");
                if ((best.rule == "IfExpr" || best.rule == "IfExpr_B") && wantsElse)
                {
                    out.message = "Expression-mode if requires an 'else' branch";
                    return true;
                }
                if ((best.rule == "InCaseExpr" || best.rule == "InCaseExpr_B") && wantsElse)
                {
                    out.message = "Expression-mode incase requires an 'else' branch";
                    return true;
                }
                if (best.rule == "IfExpr" || best.rule == "IfExpr_B")
                    return false;
                // Only an *opened* block can be unclosed: its opener (':' / '{' /
                // INDENT) must lie between the construct's start and the failure.
                {
                    const std::string opener = cfg.meta.layout == "indent" ? std::string("\x1E") : cfg.meta.blockOpen();
                    if (text.find(opener, best.start) >= errPos)
                        return false;
                }

                std::string closer = cfg.meta.layout == "indent" ? std::string("dedent") : cfg.meta.blockClose();
                auto expects = [&](const std::string &lit)
                {
                    return std::find(f.expectedLiterals.begin(), f.expectedLiterals.end(), lit) !=
                           f.expectedLiterals.end();
                };
                auto expectsRule = [&](const std::string &r)
                {
                    return std::find(f.expectedRules.begin(), f.expectedRules.end(), r) != f.expectedRules.end();
                };
                bool atEnd = text.find_first_not_of(" \t\r\n\x1E\x1F", errPos) == std::string::npos;
                int openLine = 1, openCol = 1;
                lineColAt(text, best.start, openLine, openCol);
                const std::string &what = constructs.at(best.rule);

                (void)openCol;
                if (best.rule == "TryCatchStmt" && (expectsRule("KW_CATCH") || expectsRule("KW_FINALLY")) &&
                    !expects(closer))
                {
                    out.message = "Expected 'catch' or 'finally' after try block (try at line " +
                                  std::to_string(openLine) + ")";
                    return true;
                }
                if (atEnd || expects(closer) || expectsRule("BlockEnd"))
                {
                    // Legacy wording: "Expected ';' to close if statement" (reported at the
                    // failure position, like the legacy parser's current token).
                    std::string c = closer == "dedent" ? "a dedent" : "'" + closer + "'";
                    const bool prop = best.rule == "PropertyGet" || best.rule == "PropertySet";
                    out.message = "Expected " + c + (prop ? " to end " : " to close ") + what;
                    return true;
                }
                return false;
            }

        public:
            static std::string generic(const PegFailure &f)
            {
                if (!f.message.empty())
                    return f.message;
                std::string m = "syntax error";
                if (!f.unexpected.empty())
                    m += ", unexpected '" + f.unexpected + "'";
                std::vector<std::string> exp;
                for (const auto &l : f.expectedLiterals)
                    if (std::find(exp.begin(), exp.end(), "'" + l + "'") == exp.end())
                        exp.push_back("'" + l + "'");
                if (!exp.empty())
                {
                    m += ", expecting ";
                    for (size_t i = 0; i < exp.size() && i < 5; ++i)
                        m += (i ? " or " : "") + exp[i];
                }
                return m;
            }

            /// Statement separation (runs on a SUCCESSFUL parse tree). Two
            /// statements of one body may share a line only when the first one
            /// ends with an inline `.` terminator or with its own block end
            /// (`;`, `}` or an indent DEDENT). `c = 2 b = 4` or `print "x"`
            /// (which would otherwise parse as two dead expression statements)
            /// is reported as a ParseError at the second statement.
            /// Returns true and fills `out` when a violation is found.
            static bool checkStatementSeparation(const std::shared_ptr<peg::Ast> &root,
                                                 const std::string &text, MappedError &out)
            {
                if (!root)
                    return false;
                if (sameLineViolation(root->nodes, text, out))
                    return true;
                for (const auto &c : root->nodes)
                    if (checkStatementSeparation(c, text, out))
                        return true;
                return false;
            }

        private:
            static bool hasChild(const peg::Ast &n, const char *originalName)
            {
                for (const auto &c : n.nodes)
                    if (c->original_name == originalName)
                        return true;
                return false;
            }

            /// Does statement node `n` carry its own terminator?
            static bool selfTerminated(const peg::Ast &n)
            {
                if (n.original_name == "Statement")
                {
                    if (hasChild(n, "StmtTerm"))
                        return true;
                    if (n.nodes.empty())
                        return false;
                    const auto &inner = *n.nodes.front();
                    if (inner.original_name != "BlockStatement")
                        return false;
                    // `export x = 1` is a BlockStatement alternative but a simple
                    // statement underneath: it needs its own `.`.
                    const peg::Ast *exp = inner.nodes.empty() ? nullptr : inner.nodes.front().get();
                    if (exp && exp->original_name == "ExportDecl")
                        for (const auto &c : exp->nodes)
                            if (c->original_name == "slot_decl")
                            {
                                bool simple = hasChild(*c, "ImmutableBinding") || hasChild(*c, "Assignment");
                                return !simple || hasChild(*c, "StmtTerm");
                            }
                    return true;
                }
                return true;
            }

            static bool sameLineViolation(const std::vector<std::shared_ptr<peg::Ast>> &kids,
                                          const std::string &text, MappedError &out)
            {
                const peg::Ast *prev = nullptr;
                for (const auto &k : kids)
                {
                    if (k->original_name == "_" || k->original_name == "HS")
                        continue;
                    // Only statement sequences: class/struct member lists keep the
                    // legacy one-line form `struct P : x = 0 y = 0 ;`.
                    if (k->original_name != "Statement")
                    {
                        prev = nullptr;
                        continue;
                    }
                    if (prev && prev->original_name == k->original_name)
                    {
                        bool ok = selfTerminated(*prev) || separatedByText(text, prev->position, k->position);
                        if (!ok)
                        {
                            out.line = static_cast<int>(k->line);
                            out.col = static_cast<int>(k->column);
                            out.lexical = false;
                            out.message = "Expected a newline or '.' between statements on the same line";
                            if (isBareIdentifierStmt(*prev, text))
                                out.message += " (a call needs parentheses: '" +
                                               trimmed(text.substr(prev->position, prev->length)) + "(...)')";
                            return true;
                        }
                    }
                    prev = k.get();
                }
                return false;
            }

            /// Walk back from `to` over whitespace and comments that end the
            /// previous statement's span: a newline, or a `.` / `;` right
            /// before them, separates the statements.
            static bool separatedByText(const std::string &text, size_t from, size_t to)
            {
                size_t i = std::min(to, text.size());
                while (i > from)
                {
                    char c = text[i - 1];
                    if (c == '\n')
                        return true;
                    // \x1E / \x1F: indent-layout INDENT / DEDENT markers (line starts)
                    if (c == ' ' || c == '\t' || c == '\r' || c == '\x1E' || c == '\x1F')
                    {
                        --i;
                        continue;
                    }
                    if (i >= from + 3 && text.compare(i - 3, 3, "<--") == 0)
                    {
                        size_t open = text.rfind("-->", i - 3);
                        if (open == std::string::npos || open < from)
                            return false;
                        if (text.find('\n', open) < i)
                            return true;
                        i = open;
                        continue;
                    }
                    return c == '.' || c == ';';
                }
                return false;
            }

            static std::string trimmed(std::string s)
            {
                while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
                    s.pop_back();
                size_t i = 0;
                while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
                    ++i;
                return s.substr(i);
            }

            static bool isBareIdentifierStmt(const peg::Ast &n, const std::string &text)
            {
                std::string s = trimmed(text.substr(n.position, n.length));
                if (s.empty() || !(std::isalpha(static_cast<unsigned char>(s[0])) || s[0] == '_'))
                    return false;
                for (char c : s)
                    if (!isIdent(c))
                        return false;
                return true;
            }
        };

    } // namespace peg_frontend
} // namespace xell
