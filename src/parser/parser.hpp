#pragma once

#include "ast.hpp"
#include "../lexer/token.hpp"
#include "../lib/errors/error.hpp"
#include <vector>
#include <string>

namespace xell
{

    /// A parse error collected during error-recovery parsing.
    struct CollectedParseError
    {
        int line;
        std::string message;
    };

    class Parser
    {
    public:
        explicit Parser(const std::vector<Token> &tokens, uint32_t fileId = 0);
        Program parse();

        /// Error-recovering parse: returns a partial AST + all parse errors.
        /// Used by the linter so it can feed whatever parsed into static analysis
        /// even when some statements are malformed.
        Program parseLint(std::vector<CollectedParseError> &errors);

    private:
        std::vector<Token> tokens_;
        size_t pos_;
        uint32_t fileId_ = 0;
        bool stopAtInCaseIs_ = false;

        // Token navigation
        const Token &current() const;
        const Token &peekToken(int offset = 1) const;
        bool check(TokenType type) const;
        bool isAtEnd() const;
        Token advance();
        Token consume(TokenType type, const std::string &errorMsg = "");
        void skipNewlines();
        void consumeStatementEnd();

        // Error recovery: skip tokens until a plausible statement boundary
        void synchronize();

        // Check if a token type can start a primary expression
        bool canStartPrimary(TokenType type) const;

        // Statements
        StmtPtr parseStatement();
        StmtPtr parseStatementImpl();
        StmtPtr parseAssignment(const std::string &name, int line);
        StmtPtr parseIfStmt();
        StmtPtr parseForStmt();
        StmtPtr parseWhileStmt();
        StmtPtr parseFnDef(bool isAsync = false);
        StmtPtr parseGiveStmt();
        StmtPtr parseBringStmt();
        StmtPtr parseModuleDef();
        StmtPtr parseExportDecl();
        StmtPtr parseTryCatchStmt();
        StmtPtr parseThrowStmt();
        StmtPtr parseInCaseStmt();
        StmtPtr parseEnumDef();
        StmtPtr parseStructDef();
        StmtPtr parseClassDef(bool isAbstract = false, bool isMixin = false);
        StmtPtr parseInterfaceDef();
        StmtPtr parseDecoratedFnDef();
        StmtPtr parseLetStmt();
        StmtPtr parseLoopStmt();
        StmtPtr parseDoWhileStmt();
        std::vector<StmtPtr> parseBlock(bool stopAtElifElse = false, bool stopAtGive = false, bool stopAtCatchFinally = false);

        // Expressions (precedence climbing)
        ExprPtr parseExpression();
        ExprPtr parseExpressionImpl();
        ExprPtr parseShellOr();  // ||
        ExprPtr parseShellAnd(); // &&
        ExprPtr parsePipe();     // |>
        ExprPtr parseLogicalOr();
        ExprPtr parseLogicalAnd();
        ExprPtr parseBitwiseOr();  // |
        ExprPtr parseBitwiseXor(); // ^
        ExprPtr parseBitwiseAnd(); // &
        ExprPtr parseEquality();
        ExprPtr parseComparison();
        ExprPtr parseShift(); // << >>
        ExprPtr parseAddition();
        ExprPtr parseMultiplication();
        ExprPtr parseExponentiation(); // ** (right-associative)
        ExprPtr parseUnary();
        ExprPtr parsePrimary();
        ExprPtr parsePostfix(ExprPtr expr);

        // Literal helpers
        ExprPtr parseListLiteral();
        ExprPtr parseBraceExpr(); // disambiguates {} as map or set
        ExprPtr parseMapEntries(int ln);
        ExprPtr parseSetEntries(int ln);
        ExprPtr parseFrozenSetLiteral(); // ~{expr, expr, ...}
        ExprPtr parseShellCmdExpr();     // $cmd args
        ExprPtr parseShellBlock();       // shell { ... } or shell->capture(...) { ... }
        std::vector<ExprPtr> parseArgList();

        // Destructuring helpers
        std::unique_ptr<DestructuringPattern> parseDestructuringPattern(
            bool allowRest,
            std::vector<std::string> *flatNames);
        std::unique_ptr<DestructuringPattern> parseTopLevelDestructuringPattern(
            std::vector<std::string> *flatNames);

        // Comprehension helpers
        std::vector<CompClause> parseCompClauses();

        // F-string parsing helper
        std::unique_ptr<FStringExpr> parseFString(const std::string &raw, int line);
    };

} // namespace xell
