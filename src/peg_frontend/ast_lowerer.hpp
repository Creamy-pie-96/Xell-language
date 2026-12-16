#pragma once

// =============================================================================
// AstLowerer — Order-independent named-slot lowering (peg::Ast -> xell::Program)
// =============================================================================
// Zero legacy Lexer/Parser fallbacks. All constructs lower directly from
// peg::Ast nodes and named semantic slots (slot_cond, slot_body, ...).
// Sub-expressions (f-strings, shell block interpolations) use the active PEG
// grammar via SubExprParser.
// =============================================================================

#include "../PEG/peglib.h"
#include "../parser/ast.hpp"
#include "../lib/errors/error.hpp"
#include "ast_schema.hpp"
#include "default_grammar.hpp"
#include "literal_decoder.hpp"
#include <algorithm>
#include <cctype>
#include <functional>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace xell
{
    namespace peg_frontend
    {

        class AstLowerer
        {
        public:
            using SubExprParser = std::function<ExprPtr(const std::string &exprSrc, int line)>;

            explicit AstLowerer(uint32_t fileId = 0,
                                SubExprParser subExprParser = nullptr,
                                int lineOffset = 0,
                                const std::vector<int> *colAdjustments = nullptr)
                : fileId_(fileId),
                  subExprParser_(std::move(subExprParser)),
                  lineOffset_(lineOffset),
                  colAdjustments_(colAdjustments) {}

            std::shared_ptr<Program> lower(const std::shared_ptr<peg::Ast> &root)
            {
                auto prog = std::make_shared<Program>();
                prog->fileId = fileId_;
                if (!root)
                    return prog;

                std::vector<std::shared_ptr<peg::Ast>> stmtNodes;
                collectStatements(root, stmtNodes);
                for (const auto &sn : stmtNodes)
                {
                    if (auto s = lowerStmt(sn))
                        prog->statements.push_back(std::move(s));
                }
                return prog;
            }

        private:
            uint32_t fileId_ = 0;
            SubExprParser subExprParser_;
            int lineOffset_ = 0;
            const std::vector<int> *colAdjustments_ = nullptr;
            const std::string *sourceText_ = nullptr;
            std::vector<size_t> lineStarts_;

            using SlotMap = std::unordered_map<std::string, std::vector<std::shared_ptr<peg::Ast>>>;

        public:
            /// Text the tree was parsed from (after layout preprocessing). When
            /// set, spans get exact end positions even for multi-line nodes.
            void setSourceText(const std::string *text)
            {
                sourceText_ = text;
                lineStarts_.assign({0, 0});
                if (text)
                    for (size_t i = 0; i < text->size(); ++i)
                        if ((*text)[i] == '\n')
                            lineStarts_.push_back(i + 1);
            }

        private:
            SourceSpan makeSpan(const std::shared_ptr<peg::Ast> &node) const
            {
                if (!node)
                    return SourceSpan{fileId_, 0, 0, 0, 0};
                int ln = static_cast<int>(node->line) + lineOffset_;
                int col = static_cast<int>(node->column);
                if (colAdjustments_ && node->line > 0 && node->line < colAdjustments_->size())
                {
                    col = std::max(1, col - (*colAdjustments_)[node->line]);
                }
                if (!sourceText_ || node->position + node->length > sourceText_->size())
                    return SourceSpan{fileId_, ln, col, ln, col + static_cast<int>(node->length)};

                // End = last non-trivia byte of the match (matches include the
                // trailing whitespace skipped after their last token).
                size_t end = node->position + node->length;
                while (end > node->position)
                {
                    const char c = (*sourceText_)[end - 1];
                    if (c != ' ' && c != '\t' && c != '\r' && c != '\n' && c != '\x1E' && c != '\x1F')
                        break;
                    --end;
                }
                auto lineIt = std::upper_bound(lineStarts_.begin() + 1, lineStarts_.end(), end == 0 ? 0 : end - 1);
                const size_t endLine = static_cast<size_t>(lineIt - lineStarts_.begin()) - 1;
                int endCol = static_cast<int>(end - lineStarts_[endLine]) + 1; // exclusive, 1-based
                if (colAdjustments_ && endLine > 0 && endLine < colAdjustments_->size())
                    endCol = std::max(1, endCol - (*colAdjustments_)[endLine]);
                return SourceSpan{fileId_, ln, col, static_cast<int>(endLine) + lineOffset_, endCol};
            }

            static int64_t parseIntChecked(const std::string &digits, const SourceSpan &sp, int base = 10)
            {
                try
                {
                    size_t used = 0;
                    long long v = std::stoll(digits, &used, base);
                    if (used != digits.size())
                        throw std::invalid_argument("trailing");
                    return v;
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

            static std::string trimStr(const std::string &s)
            {
                size_t b = s.find_first_not_of(" \t\r\n");
                if (b == std::string::npos)
                    return "";
                size_t e = s.find_last_not_of(" \t\r\n");
                return s.substr(b, e - b + 1);
            }

            static std::string tokenText(const std::shared_ptr<peg::Ast> &node)
            {
                if (!node)
                    return "";
                if (!node->token.empty())
                    return std::string(node->token);
                if (!node->nodes.empty())
                {
                    std::string acc;
                    for (const auto &c : node->nodes)
                        acc += tokenText(c);
                    return acc;
                }
                return "";
            }

            /// Recursively collect `slot_*` children under `node`, stopping at
            /// nested canonical AST nodes so inner slots don't leak upward.
            void collectSlots(const std::shared_ptr<peg::Ast> &node, SlotMap &out) const
            {
                if (!node)
                    return;
                for (const auto &child : node->nodes)
                {
                    if (!child)
                        continue;
                    if (isSemanticSlotTag(child->name))
                    {
                        out[child->name].push_back(child);
                    }
                    else if (!isCanonicalAstNode(child->name))
                    {
                        collectSlots(child, out);
                    }
                }
            }

            std::shared_ptr<peg::Ast> firstSlot(const SlotMap &slots, const std::string &key) const
            {
                auto it = slots.find(key);
                if (it != slots.end() && !it->second.empty())
                    return it->second.front();
                return nullptr;
            }

            std::shared_ptr<peg::Ast> unwrapToAstNode(const std::shared_ptr<peg::Ast> &node) const
            {
                if (!node)
                    return nullptr;
                if (!isSemanticSlotTag(node->name) && isCanonicalAstNode(node->name))
                    return node;
                for (const auto &c : node->nodes)
                {
                    if (auto found = unwrapToAstNode(c))
                        return found;
                }
                return nullptr;
            }

            void collectStatements(const std::shared_ptr<peg::Ast> &node,
                                   std::vector<std::shared_ptr<peg::Ast>> &out) const
            {
                if (!node)
                    return;
                for (const auto &child : node->nodes)
                {
                    if (!child)
                        continue;
                    if (isCanonicalAstNode(child->name) && child->name != "Program")
                    {
                        out.push_back(child);
                    }
                    else
                    {
                        collectStatements(child, out);
                    }
                }
            }

            std::vector<StmtPtr> lowerBlock(const std::shared_ptr<peg::Ast> &slotNode)
            {
                std::vector<StmtPtr> stmts;
                if (!slotNode)
                    return stmts;
                std::vector<std::shared_ptr<peg::Ast>> raw;
                collectStatements(slotNode, raw);
                for (const auto &s : raw)
                {
                    if (auto lowered = lowerStmt(s))
                        stmts.push_back(std::move(lowered));
                }
                return stmts;
            }

            // Value of a string token (quotes included). Raw strings keep their
            // body verbatim; others get legacy escape decoding / dedenting.
            static std::string unquoteString(const std::string &raw, bool isRaw, int line = 0)
            {
                if (isRaw)
                {
                    bool triple = false;
                    char quote = '"';
                    return literals::stripQuotes(raw, triple, quote);
                }
                return literals::decodeString(raw, line);
            }

            ExprPtr parseSubExpr(const std::string &exprSrc, int line) const
            {
                if (!subExprParser_)
                    throw ParseError("Nested expression parsing is unavailable in this context", line);
                return subExprParser_(exprSrc, line);
            }

            std::unique_ptr<FStringExpr> lowerFString(const std::string &raw, const SourceSpan &sp) const
            {
                bool triple = false;
                char quote = '"';
                std::vector<FStringPart> fparts;
                for (auto &piece : literals::splitFString(literals::stripQuotes(raw, triple, quote), sp.line))
                {
                    if (piece.isExpr)
                        fparts.push_back(FStringPart::makeExpr(parseSubExpr(piece.text, sp.line), std::move(piece.formatSpec)));
                    else
                        fparts.push_back(FStringPart::makeLiteral(std::move(piece.text)));
                }
                auto fs = std::make_unique<FStringExpr>(std::move(fparts), sp.line);
                fs->span = sp;
                return fs;
            }

            std::unique_ptr<FStringExpr> lowerFStringLegacyUnused(const std::string &raw, const SourceSpan &sp) const
            {
                std::string content = unquoteString(raw, false);
                std::vector<FStringPart> parts;
                std::string literal;
                size_t i = 0;
                while (i < content.size())
                {
                    if (content[i] == '{')
                    {
                        if (i + 1 < content.size() && content[i + 1] == '{')
                        {
                            literal += '{';
                            i += 2;
                            continue;
                        }
                        if (!literal.empty())
                        {
                            parts.push_back(FStringPart::makeLiteral(std::move(literal)));
                            literal.clear();
                        }
                        size_t start = ++i;
                        int depth = 1;
                        while (i < content.size() && depth > 0)
                        {
                            if (content[i] == '{') depth++;
                            else if (content[i] == '}') depth--;
                            if (depth > 0) i++;
                        }
                        if (depth != 0)
                            throw ParseError("Unterminated '{' in f-string", sp.line);
                        std::string inner = content.substr(start, i - start);
                        i++;

                        // Split on top-level ':' for formatSpec (e.g. {val:.2f}), ignoring ':' inside (), [], {}, or quotes
                        std::string exprOnly = inner;
                        std::string fmtSpec;
                        int pDepth = 0, bDepth = 0, cDepth = 0;
                        bool inSq = false, inDq = false;
                        auto isUnescaped = [&](size_t idx) -> bool {
                            size_t bs = 0;
                            while (bs < idx && inner[idx - 1 - bs] == '\\')
                                bs++;
                            return (bs % 2) == 0;
                        };
                        for (size_t k = 0; k < inner.size(); ++k)
                        {
                            char ch = inner[k];
                            if (ch == '\'' && !inDq && isUnescaped(k))
                                inSq = !inSq;
                            else if (ch == '"' && !inSq && isUnescaped(k))
                                inDq = !inDq;
                            else if (!inSq && !inDq)
                            {
                                if (ch == '(') pDepth++;
                                else if (ch == ')' && pDepth > 0) pDepth--;
                                else if (ch == '[') bDepth++;
                                else if (ch == ']' && bDepth > 0) bDepth--;
                                else if (ch == '{') cDepth++;
                                else if (ch == '}' && cDepth > 0) cDepth--;
                                else if (ch == ':' && pDepth == 0 && bDepth == 0 && cDepth == 0)
                                {
                                    exprOnly = inner.substr(0, k);
                                    fmtSpec = inner.substr(k + 1);
                                    break;
                                }
                            }
                        }

                        parts.push_back(FStringPart::makeExpr(parseSubExpr(exprOnly, sp.line), std::move(fmtSpec)));
                    }
                    else if (content[i] == '}' && i + 1 < content.size() && content[i + 1] == '}')
                    {
                        literal += '}';
                        i += 2;
                    }
                    else
                    {
                        literal += content[i++];
                    }
                }
                if (!literal.empty())
                    parts.push_back(FStringPart::makeLiteral(std::move(literal)));
                auto node = std::make_unique<FStringExpr>(std::move(parts), sp.line);
                node->span = sp;
                return node;
            }

            // =================================================================
            // Keyword-tag & Operator Normalization (Tag-based, NOT English-string-based)
            // =================================================================

            static bool hasSlotTag(const std::shared_ptr<peg::Ast> &node, const std::string &tag)
            {
                if (!node)
                    return false;
                if (node->name == tag)
                    return true;
                for (const auto &c : node->nodes)
                {
                    if (hasSlotTag(c, tag))
                        return true;
                }
                return false;
            }

            static std::shared_ptr<peg::Ast> findNodeByPrefix(const std::shared_ptr<peg::Ast> &node,
                                                              const std::string &prefix)
            {
                if (!node)
                    return nullptr;
                if (node->name.compare(0, prefix.size(), prefix) == 0)
                    return node;
                for (const auto &c : node->nodes)
                    if (auto f = findNodeByPrefix(c, prefix))
                        return f;
                return nullptr;
            }

            static std::string normalizeOpNode(const std::shared_ptr<peg::Ast> &opSlot)
            {
                if (!opSlot)
                    return "";
                // Keyword operators are identified by their kw_* tag, never by
                // their text, so dialect-renamed words lower to canonical ops.
                if (hasSlotTag(opSlot, "kw_is_not")) return "is not";
                if (hasSlotTag(opSlot, "kw_not_belong")) return "not belong";
                if (hasSlotTag(opSlot, "kw_not_in")) return "not in";
                if (hasSlotTag(opSlot, "kw_in")) return "in";
                if (hasSlotTag(opSlot, "kw_or")) return "or";
                if (hasSlotTag(opSlot, "kw_and")) return "and";
                if (hasSlotTag(opSlot, "kw_not")) return "not";
                if (hasSlotTag(opSlot, "kw_is")) return "is";
                if (hasSlotTag(opSlot, "kw_belong")) return "belong";
                // Symbolic operators: the generated OP_* leaf names the operator,
                // whatever its dialect spelling ([Operators] in .xesy).
                if (auto leaf = findNodeByPrefix(opSlot, "OP_"))
                {
                    const auto &byRule = operatorCanonicalByRule();
                    if (auto it = byRule.find(leaf->name); it != byRule.end())
                        return it->second;
                    return trimStr(tokenText(leaf));
                }
                if (auto leaf = findNodeByPrefix(opSlot, "OpSym"))
                    return trimStr(tokenText(leaf));
                return trimStr(tokenText(opSlot));
            }

            // =================================================================
            // Assignment Chain Lowering (for MemberAssignment / IndexAssignment)
            // =================================================================

            ExprPtr lowerAssignChain(const std::shared_ptr<peg::Ast> &slotObj, int ln)
            {
                if (!slotObj)
                    return nullptr;
                // Find the base Primary expression and apply any trailing AssignChainStep nodes
                std::vector<std::shared_ptr<peg::Ast>> steps;
                std::shared_ptr<peg::Ast> baseAst;
                collectAssignChainParts(slotObj, baseAst, steps);
                ExprPtr cur = lowerExpr(baseAst);
                for (const auto &st : steps)
                {
                    SlotMap ss;
                    collectSlots(st, ss);
                    if (st->name == "slot_step_member")
                    {
                        std::string mem = trimStr(tokenText(firstSlot(ss, "slot_member")));
                        cur = std::make_unique<MemberAccess>(std::move(cur), std::move(mem), ln);
                    }
                    else if (st->name == "slot_step_index")
                    {
                        ExprPtr idx = lowerExpr(unwrapToAstNode(firstSlot(ss, "slot_index")));
                        cur = std::make_unique<IndexAccess>(std::move(cur), std::move(idx), ln);
                    }
                    else if (st->name == "slot_step_call")
                    {
                        // Same shapes as CallExpr lowering: f(...) by name,
                        // obj->m(...) as a method call, anything else by value.
                        std::vector<ExprPtr> args = lowerExprList(firstSlot(ss, "slot_args"));
                        if (auto *id = dynamic_cast<Identifier *>(cur.get()))
                            cur = std::make_unique<CallExpr>(id->name, std::move(args), ln);
                        else if (auto *ma = dynamic_cast<MemberAccess *>(cur.get()))
                        {
                            std::vector<ExprPtr> margs;
                            margs.push_back(std::move(ma->object));
                            for (auto &a : args)
                                margs.push_back(std::move(a));
                            auto call = std::make_unique<CallExpr>(ma->member, std::move(margs), ln);
                            call->isMethodCall = true;
                            cur = std::move(call);
                        }
                        else
                            cur = std::make_unique<CallExpr>(std::move(cur), std::move(args), ln);
                    }
                }
                return cur;
            }

            void collectAssignChainParts(const std::shared_ptr<peg::Ast> &node,
                                         std::shared_ptr<peg::Ast> &baseAst,
                                         std::vector<std::shared_ptr<peg::Ast>> &steps) const
            {
                if (!node)
                    return;
                if (node->name == "AssignChainBase")
                {
                    baseAst = unwrapToAstNode(node);
                    return;
                }
                if (node->name == "slot_step_call" || node->name == "slot_step_index" ||
                    node->name == "slot_step_member")
                {
                    steps.push_back(node);
                    return;
                }
                if (!isSemanticSlotTag(node->name) && isCanonicalAstNode(node->name))
                {
                    if (!baseAst)
                        baseAst = node;
                    return;
                }
                for (const auto &c : node->nodes)
                    collectAssignChainParts(c, baseAst, steps);
            }

            // =================================================================
            // Statement Lowering
            // =================================================================

            StmtPtr lowerStmt(const std::shared_ptr<peg::Ast> &node)
            {
                if (!node)
                    return nullptr;
                SourceSpan sp = makeSpan(node);
                int ln = sp.line;
                const std::string &tag = node->name;

                SlotMap slots;
                collectSlots(node, slots);

                if (tag == "ExprStmt")
                {
                    auto eNode = unwrapToAstNode(firstSlot(slots, "slot_expr"));
                    if (!eNode)
                        eNode = unwrapToAstNode(node);
                    auto expr = lowerExpr(eNode);
                    auto s = std::make_unique<ExprStmt>(std::move(expr), ln);
                    s->span = sp;
                    return s;
                }

                if (tag == "Assignment")
                {
                    std::string name = trimStr(tokenText(firstSlot(slots, "slot_name")));
                    std::string op = trimStr(tokenText(firstSlot(slots, "slot_op")));
                    ExprPtr val = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_value")));
                    if (!op.empty() && op != "=")
                    {
                        std::string binOp = op.substr(0, op.size() - 1);
                        val = std::make_unique<BinaryExpr>(
                            std::make_unique<Identifier>(name, ln), binOp, std::move(val), ln);
                    }
                    auto s = std::make_unique<Assignment>(std::move(name), std::move(val), ln);
                    s->span = sp;
                    return s;
                }

                if (tag == "ImmutableBinding")
                {
                    std::string name = trimStr(tokenText(firstSlot(slots, "slot_name")));
                    ExprPtr val = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_value")));
                    auto s = std::make_unique<ImmutableBinding>(std::move(name), std::move(val), ln);
                    s->span = sp;
                    return s;
                }

                if (tag == "IfStmt")
                {
                    ExprPtr cond = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_cond")));
                    auto body = lowerBlock(firstSlot(slots, "slot_body"));
                    std::vector<ElifClause> elifs;
                    if (auto it = slots.find("slot_elif"); it != slots.end())
                    {
                        for (const auto &en : it->second)
                        {
                            SlotMap eslots;
                            collectSlots(en, eslots);
                            ElifClause ec;
                            ec.line = static_cast<int>(en->line) + lineOffset_;
                            ec.condition = lowerExpr(unwrapToAstNode(firstSlot(eslots, "slot_cond")));
                            ec.body = lowerBlock(firstSlot(eslots, "slot_body"));
                            elifs.push_back(std::move(ec));
                        }
                    }
                    auto elseBody = lowerBlock(firstSlot(slots, "slot_else_body"));
                    auto s = std::make_unique<IfStmt>(
                        std::move(cond), std::move(body), std::move(elifs), std::move(elseBody), ln);
                    s->span = sp;
                    return s;
                }

                if (tag == "WhileStmt")
                {
                    ExprPtr cond = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_cond")));
                    auto body = lowerBlock(firstSlot(slots, "slot_body"));
                    auto s = std::make_unique<WhileStmt>(std::move(cond), std::move(body), ln);
                    s->span = sp;
                    return s;
                }

                if (tag == "DoWhileStmt")
                {
                    auto body = lowerBlock(firstSlot(slots, "slot_body"));
                    ExprPtr cond = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_cond")));
                    auto s = std::make_unique<DoWhileStmt>(std::move(body), std::move(cond), ln);
                    s->span = sp;
                    return s;
                }

                if (tag == "LoopStmt")
                {
                    auto body = lowerBlock(firstSlot(slots, "slot_body"));
                    auto s = std::make_unique<LoopStmt>(std::move(body), false, ln);
                    s->span = sp;
                    return s;
                }

                if (tag == "ForStmt")
                {
                    std::vector<std::string> vars;
                    bool hasRest = false;
                    std::string restName;
                    parseVarList(tokenText(firstSlot(slots, "slot_vars")), vars, hasRest, restName);
                    std::vector<ExprPtr> iters = lowerExprList(firstSlot(slots, "slot_iterables"));
                    auto body = lowerBlock(firstSlot(slots, "slot_body"));
                    auto s = std::make_unique<ForStmt>(
                        std::move(vars), std::move(iters), std::move(body), hasRest, std::move(restName), ln);
                    s->span = sp;
                    return s;
                }

                if (tag == "FnDef")
                {
                    return lowerFnDef(node, slots, ln, sp);
                }

                if (tag == "DecoratedFnDef")
                {
                    auto decs = extractDecorators(firstSlot(slots, "slot_decorators"));
                    auto fnAst = unwrapToAstNode(firstSlot(slots, "slot_fn"));
                    auto fnStmt = lowerStmt(fnAst);
                    if (!dynamic_cast<FnDef *>(fnStmt.get()))
                        throw ParseError("DecoratedFnDef expected FnDef in slot_fn", sp);
                    auto *fnRaw = static_cast<FnDef *>(fnStmt.release());
                    auto s = std::make_unique<DecoratedFnDef>(
                        std::move(decs), std::unique_ptr<FnDef>(fnRaw), ln);
                    s->span = sp;
                    return s;
                }

                if (tag == "DecoratedClassDef")
                {
                    auto decs = extractDecorators(firstSlot(slots, "slot_decorators"));
                    auto clsAst = unwrapToAstNode(firstSlot(slots, "slot_class"));
                    auto clsStmt = lowerStmt(clsAst);
                    if (!dynamic_cast<ClassDef *>(clsStmt.get()))
                        throw ParseError("DecoratedClassDef expected ClassDef in slot_class", sp);
                    auto *clsRaw = static_cast<ClassDef *>(clsStmt.release());
                    auto s = std::make_unique<DecoratedClassDef>(
                        std::move(decs), std::unique_ptr<ClassDef>(clsRaw), ln);
                    s->span = sp;
                    return s;
                }

                if (tag == "DecoratedLoopStmt")
                {
                    auto loopStmt = lowerStmt(unwrapToAstNode(firstSlot(slots, "slot_loop")));
                    auto *loop = dynamic_cast<LoopStmt *>(loopStmt.get());
                    if (!loop)
                        throw ParseError("@safe_loop must decorate a 'loop' statement", sp);
                    loop->safeLoop = true;
                    loop->line = ln;
                    loop->span = sp;
                    SlotMap dmap;
                    collectSlots(firstSlot(slots, "slot_decorators"), dmap);
                    for (const auto *m : {&slots, &dmap})
                        if (auto it = m->find("slot_max_iter"); it != m->end())
                            for (const auto &n : it->second)
                                loop->maxIterations = parseIntChecked(trimStr(tokenText(n)), makeSpan(n));
                    return loopStmt;
                }

                if (tag == "DecoratedBringStmt")
                {
                    auto st = lowerStmt(unwrapToAstNode(firstSlot(slots, "slot_bring")));
                    if (auto *bs = dynamic_cast<BringStmt *>(st.get()))
                        bs->isEager = true;
                    return st;
                }

                if (tag == "GiveStmt")
                {
                    ExprPtr val = firstSlot(slots, "slot_value") ? lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_value"))) : nullptr;
                    auto s = std::make_unique<GiveStmt>(std::move(val), ln);
                    s->span = sp;
                    return s;
                }

                if (tag == "BreakStmt")
                {
                    ExprPtr val = firstSlot(slots, "slot_value") ? lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_value"))) : nullptr;
                    auto s = std::make_unique<BreakStmt>(std::move(val), ln);
                    s->span = sp;
                    return s;
                }

                if (tag == "ContinueStmt")
                {
                    auto s = std::make_unique<ContinueStmt>(ln);
                    s->span = sp;
                    return s;
                }

                if (tag == "ThrowStmt")
                {
                    ExprPtr val = firstSlot(slots, "slot_value") ? lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_value"))) : nullptr;
                    auto s = std::make_unique<ThrowStmt>(std::move(val), ln);
                    s->span = sp;
                    return s;
                }

                if (tag == "TryCatchStmt")
                {
                    auto tryBody = lowerBlock(firstSlot(slots, "slot_body"));
                    std::vector<CatchClause> catches;
                    if (auto cSlot = firstSlot(slots, "slot_catches"))
                    {
                        SlotMap cslots;
                        collectSlots(cSlot, cslots);
                        if (auto it = cslots.find("slot_catch_clause"); it != cslots.end())
                        {
                            for (const auto &ccAst : it->second)
                            {
                                SlotMap kslots;
                                collectSlots(ccAst, kslots);
                                CatchClause cc;
                                cc.varName = trimStr(tokenText(firstSlot(kslots, "slot_name")));
                                if (auto tSlot = firstSlot(kslots, "slot_types"))
                                {
                                    SlotMap tmap;
                                    collectSlots(tSlot, tmap);
                                    if (auto ctIt = tmap.find("slot_catch_type"); ctIt != tmap.end())
                                    {
                                        for (const auto &ct : ctIt->second)
                                        {
                                            std::string tn = trimStr(tokenText(ct));
                                            if (!tn.empty())
                                                cc.errorTypes.push_back(std::move(tn));
                                        }
                                    }
                                }
                                cc.body = lowerBlock(firstSlot(kslots, "slot_body"));
                                catches.push_back(std::move(cc));
                            }
                        }
                    }
                    auto finallyBody = lowerBlock(firstSlot(slots, "slot_finally"));
                    auto s = std::make_unique<TryCatchStmt>(
                        std::move(tryBody), std::move(catches), std::move(finallyBody), ln);
                    s->span = sp;
                    return s;
                }

                if (tag == "InCaseStmt")
                {
                    ExprPtr subj = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_subject")));
                    std::vector<InCaseClause> clauses;
                    if (auto cSlot = firstSlot(slots, "slot_clauses"))
                    {
                        SlotMap cslots;
                        collectSlots(cSlot, cslots);
                        if (auto it = cslots.find("slot_incase_clause"); it != cslots.end())
                        {
                            for (const auto &brAst : it->second)
                            {
                                SlotMap bslots;
                                collectSlots(brAst, bslots);
                                InCaseClause ic;
                                ic.line = static_cast<int>(brAst->line) + lineOffset_;
                                if (auto isSlot = firstSlot(bslots, "slot_kind_is"))
                                {
                                    ic.kind = ClauseKind::IS_VALUE;
                                    ic.values = lowerExprList(isSlot);
                                }
                                else if (auto belSlot = firstSlot(bslots, "slot_kind_belong"))
                                {
                                    ic.kind = ClauseKind::BELONG_TYPE;
                                    {
                                        // the type name only, not the (dialect-renamable) `belong` keyword
                                        SlotMap tmap;
                                        collectSlots(belSlot, tmap);
                                        auto ty = firstSlot(tmap, "slot_type");
                                        ic.typeName = hasSlotTag(belSlot, "slot_type_none") ? std::string("none")
                                                                                           : trimStr(tokenText(ty ? ty : belSlot));
                                    }
                                }
                                else if (auto bindSlot = firstSlot(bslots, "slot_kind_bind"))
                                {
                                    ic.kind = ClauseKind::BIND_CAPTURE;
                                    {
                                        // the bound name only, not the (dialect-renamable) `bind` keyword
                                        SlotMap nmap;
                                        collectSlots(bindSlot, nmap);
                                        auto nm = firstSlot(nmap, "slot_name");
                                        ic.bindName = trimStr(tokenText(nm ? nm : bindSlot));
                                    }
                                }
                                if (auto gSlot = firstSlot(bslots, "slot_guard"))
                                    ic.guard = lowerExpr(unwrapToAstNode(gSlot));
                                ic.body = lowerBlock(firstSlot(bslots, "slot_body"));
                                clauses.push_back(std::move(ic));
                            }
                        }
                    }
                    auto elseBody = lowerBlock(firstSlot(slots, "slot_else_body"));
                    auto s = std::make_unique<InCaseStmt>(
                        std::move(subj), std::move(clauses), std::move(elseBody), ln);
                    s->span = sp;
                    return s;
                }

                if (tag == "LetStmt")
                {
                    std::vector<LetBinding> bindings;
                    if (auto bSlot = firstSlot(slots, "slot_bindings"))
                    {
                        SlotMap bslots;
                        collectSlots(bSlot, bslots);
                        if (auto it = bslots.find("slot_let_pair"); it != bslots.end())
                        {
                            for (const auto &lp : it->second)
                            {
                                SlotMap lslots;
                                collectSlots(lp, lslots);
                                LetBinding lb;
                                lb.line = static_cast<int>(lp->line) + lineOffset_;
                                lb.expr = lowerExpr(unwrapToAstNode(firstSlot(lslots, "slot_expr")));
                                lb.name = trimStr(tokenText(firstSlot(lslots, "slot_name")));
                                bindings.push_back(std::move(lb));
                            }
                        }
                    }
                    auto body = lowerBlock(firstSlot(slots, "slot_body"));
                    auto s = std::make_unique<LetStmt>(std::move(bindings), std::move(body), ln);
                    s->span = sp;
                    return s;
                }

                if (tag == "DestructuringAssignment")
                {
                    std::vector<std::string> flatNames;
                    auto pat = lowerDestructPattern(firstSlot(slots, "slot_pattern"), flatNames);
                    ExprPtr val = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_value")));
                    auto s = std::make_unique<DestructuringAssignment>(
                        std::move(pat), std::move(flatNames), std::move(val), ln);
                    s->span = sp;
                    return s;
                }

                if (tag == "EnumDef")
                {
                    std::string name = trimStr(tokenText(firstSlot(slots, "slot_name")));
                    std::vector<std::string> members;
                    std::vector<ExprPtr> values;
                    if (auto mSlot = firstSlot(slots, "slot_members"))
                    {
                        SlotMap mslots;
                        collectSlots(mSlot, mslots);
                        if (auto it = mslots.find("slot_enum_member"); it != mslots.end())
                        {
                            for (const auto &em : it->second)
                            {
                                SlotMap eslots;
                                collectSlots(em, eslots);
                                members.push_back(trimStr(tokenText(firstSlot(eslots, "slot_name"))));
                                auto vSlot = firstSlot(eslots, "slot_value");
                                values.push_back(vSlot ? lowerExpr(unwrapToAstNode(vSlot)) : nullptr);
                            }
                        }
                    }
                    auto s = std::make_unique<EnumDef>(std::move(name), std::move(members), std::move(values), ln);
                    s->span = sp;
                    return s;
                }

                if (tag == "InterfaceDef")
                {
                    std::string name = trimStr(tokenText(firstSlot(slots, "slot_name")));
                    std::vector<InterfaceMethodSig> sigs;
                    if (auto mSlot = firstSlot(slots, "slot_members"))
                    {
                        SlotMap mslots;
                        collectSlots(mSlot, mslots);
                        if (auto it = mslots.find("slot_iface_sig"); it != mslots.end())
                        {
                            for (const auto &sigAst : it->second)
                            {
                                SlotMap sslots;
                                collectSlots(sigAst, sslots);
                                InterfaceMethodSig sig;
                                sig.name = trimStr(tokenText(firstSlot(sslots, "slot_name")));
                                sig.line = static_cast<int>(sigAst->line) + lineOffset_;
                                std::vector<std::string> params;
                                std::vector<ExprPtr> defs;
                                std::vector<std::string> ptypes;
                                bool isVar = false;
                                std::string vname;
                                if (auto pSlot = firstSlot(sslots, "slot_params"))
                                    lowerParamList(pSlot, params, defs, ptypes, isVar, vname);
                                sig.paramCount = static_cast<int>(params.size());
                                sigs.push_back(std::move(sig));
                            }
                        }
                    }
                    auto s = std::make_unique<InterfaceDef>(std::move(name), std::move(sigs), ln);
                    s->span = sp;
                    return s;
                }

                if (tag == "StructDef")
                {
                    std::string name = trimStr(tokenText(firstSlot(slots, "slot_name")));
                    std::vector<StructFieldDef> fields;
                    std::vector<std::unique_ptr<FnDef>> methods;
                    std::vector<PropertyDef> props;
                    lowerClassBody(firstSlot(slots, "slot_body"), fields, methods, props);
                    auto s = std::make_unique<StructDef>(std::move(name), std::move(fields), std::move(methods), ln);
                    s->span = sp;
                    return s;
                }

                if (tag == "ClassDef")
                {
                    std::string name = trimStr(tokenText(firstSlot(slots, "slot_name")));
                    bool isAbstract = hasSlotTag(node, "slot_kind_abstract");
                    bool isMixin = hasSlotTag(node, "slot_kind_mixin");
                    std::vector<std::string> parents = firstSlot(slots, "slot_parents") ? splitCommaIds(tokenText(firstSlot(slots, "slot_parents"))) : std::vector<std::string>{};
                    std::vector<std::string> mixins = firstSlot(slots, "slot_mixins") ? splitCommaIds(tokenText(firstSlot(slots, "slot_mixins"))) : std::vector<std::string>{};
                    std::vector<std::string> ifaces = firstSlot(slots, "slot_interfaces") ? splitCommaIds(tokenText(firstSlot(slots, "slot_interfaces"))) : std::vector<std::string>{};
                    std::vector<StructFieldDef> fields;
                    std::vector<std::unique_ptr<FnDef>> methods;
                    std::vector<PropertyDef> props;
                    lowerClassBody(firstSlot(slots, "slot_body"), fields, methods, props);
                    auto s = std::make_unique<ClassDef>(
                        std::move(name), std::move(parents), std::move(mixins), std::move(ifaces),
                        std::move(fields), std::move(methods), std::move(props), ln, isAbstract, isMixin);
                    s->span = sp;
                    return s;
                }

                if (tag == "ModuleDef")
                {
                    std::string name = trimStr(tokenText(firstSlot(slots, "slot_name")));
                    auto body = lowerBlock(firstSlot(slots, "slot_body"));
                    auto s = std::make_unique<ModuleDef>(std::move(name), std::move(body), ln);
                    if (auto it = slots.find("slot_requires"); it != slots.end())
                    {
                        for (const auto &reqAst : it->second)
                        {
                            SlotMap rslots;
                            collectSlots(reqAst, rslots);
                            if (auto mSlot = firstSlot(rslots, "slot_req_mods"))
                            {
                                for (auto &m : splitCommaIds(tokenText(mSlot)))
                                    s->requires_.push_back(std::move(m));
                            }
                            if (auto iSlot = firstSlot(rslots, "slot_req_items"))
                            {
                                SlotMap islots;
                                collectSlots(iSlot, islots);
                                std::vector<std::string> items;
                                std::vector<std::string> path;
                                if (auto ilSlot = firstSlot(islots, "slot_req_item_list"))
                                    items = splitCommaIds(tokenText(ilSlot));
                                if (auto mpSlot = firstSlot(islots, "slot_req_mod_path"))
                                {
                                    std::string pathStr = trimStr(tokenText(mpSlot));
                                    size_t pos = 0;
                                    while (pos < pathStr.size())
                                    {
                                        auto a = pathStr.find("->", pos);
                                        if (a == std::string::npos)
                                        {
                                            path.push_back(trimStr(pathStr.substr(pos)));
                                            break;
                                        }
                                        path.push_back(trimStr(pathStr.substr(pos, a - pos)));
                                        pos = a + 2;
                                    }
                                }
                                if (!items.empty() && !path.empty())
                                    s->requiresItems.emplace_back(std::move(items), std::move(path));
                            }
                        }
                    }
                    s->span = sp;
                    return s;
                }

                if (tag == "ExportDecl")
                {
                    auto declNode = unwrapToAstNode(firstSlot(slots, "slot_decl"));
                    auto decl = lowerStmt(declNode);
                    if (auto *md = dynamic_cast<ModuleDef *>(decl.get()))
                        md->isExported = true;
                    auto s = std::make_unique<ExportDecl>(std::move(decl), ln);
                    s->span = sp;
                    return s;
                }

                if (tag == "BringStmt")
                {
                    return lowerBringStmt(slots, ln, sp);
                }

                if (tag == "MemberAssignment")
                {
                    ExprPtr obj = lowerAssignChain(firstSlot(slots, "slot_object"), ln);
                    std::string mem = trimStr(tokenText(firstSlot(slots, "slot_member")));
                    std::string op = trimStr(tokenText(firstSlot(slots, "slot_op")));
                    std::string augOp = (op.size() > 1) ? op.substr(0, op.size() - 1) : "";
                    ExprPtr val = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_value")));
                    auto s = std::make_unique<MemberAssignment>(std::move(obj), std::move(mem), std::move(val), ln, augOp);
                    s->span = sp;
                    return s;
                }

                if (tag == "IndexAssignment")
                {
                    ExprPtr obj = lowerAssignChain(firstSlot(slots, "slot_object"), ln);
                    ExprPtr idx = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_index")));
                    std::string op = trimStr(tokenText(firstSlot(slots, "slot_op")));
                    std::string augOp = (op.size() > 1) ? op.substr(0, op.size() - 1) : "";
                    ExprPtr val = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_value")));
                    auto s = std::make_unique<IndexAssignment>(std::move(obj), std::move(idx), std::move(val), ln, augOp);
                    s->span = sp;
                    return s;
                }

                // Debug statements
                if (tag == "DebugToggleStmt")
                {
                    bool enable = (trimStr(tokenText(node)) == "on");
                    auto s = std::make_unique<DebugToggleStmt>(enable, ln);
                    s->span = sp;
                    return s;
                }
                if (tag == "DebugSampleStmt")
                {
                    int n = static_cast<int>(std::stoll(trimStr(tokenText(firstSlot(slots, "slot_value")))));
                    auto s = std::make_unique<DebugSampleStmt>(n, ln);
                    s->span = sp;
                    return s;
                }
                if (tag == "WatchStmt")
                {
                    std::string exprText = unquoteString(trimStr(tokenText(node)), false);
                    auto s = std::make_unique<WatchStmt>(exprText, parseSubExpr(exprText, ln), ln);
                    s->span = sp;
                    return s;
                }
                if (tag == "CheckpointStmt")
                {
                    std::string n = unquoteString(trimStr(tokenText(node)), false);
                    auto s = std::make_unique<CheckpointStmt>(std::move(n), ln);
                    s->span = sp;
                    return s;
                }
                if (tag == "ProfileStmt")
                {
                    std::string fn = firstSlot(slots, "slot_name") ? trimStr(tokenText(firstSlot(slots, "slot_name"))) : "";
                    auto s = std::make_unique<ProfileStmt>(std::move(fn), ln);
                    s->span = sp;
                    return s;
                }
                if (tag == "LogStmt")
                {
                    std::string msg = unquoteString(trimStr(tokenText(firstSlot(slots, "slot_value"))), false);
                    ExprPtr cond = firstSlot(slots, "slot_cond") ? lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_cond"))) : nullptr;
                    auto s = std::make_unique<LogStmt>(std::move(msg), std::move(cond), ln);
                    s->span = sp;
                    return s;
                }
                if (tag == "BreakpointStmt")
                {
                    auto s = std::make_unique<BreakpointStmt>(ln);
                    if (auto nSlot = firstSlot(slots, "slot_name"))
                        s->name = unquoteString(trimStr(tokenText(nSlot)), false);
                    s->isPause = hasSlotTag(node, "slot_bp_pause");
                    for (const auto &c : node->nodes)
                    {
                        if (c && c->name == "IntLiteral")
                            s->pauseSeconds = static_cast<int>(std::stoll(trimStr(tokenText(c))));
                    }
                    if (auto cSlot = firstSlot(slots, "slot_cond"))
                        s->condition = lowerExpr(unwrapToAstNode(cSlot));
                    s->span = sp;
                    return s;
                }
                if (tag == "TrackStmt")
                {
                    auto s = std::make_unique<TrackStmt>(ln);
                    s->isNotrack = hasSlotTag(node, "slot_notrack");
                    if (auto it = slots.find("slot_track_vars"); it != slots.end())
                        for (const auto &v : it->second)
                            for (auto &id : splitCommaIds(tokenText(v)))
                                s->vars.push_back(std::move(id));
                    if (auto it = slots.find("slot_track_fns"); it != slots.end())
                        for (const auto &v : it->second)
                            for (auto &id : splitCommaIds(tokenText(v)))
                                s->fns.push_back(std::move(id));
                    if (auto it = slots.find("slot_track_classes"); it != slots.end())
                        for (const auto &v : it->second)
                            for (auto &id : splitCommaIds(tokenText(v)))
                                s->classes.push_back(std::move(id));
                    if (auto it = slots.find("slot_track_objs"); it != slots.end())
                        for (const auto &v : it->second)
                            for (auto &id : splitCommaIds(tokenText(v)))
                                s->objs.push_back(std::move(id));
                    if (auto it = slots.find("slot_track_cat"); it != slots.end())
                        for (const auto &v : it->second)
                            s->categories.push_back(trimStr(tokenText(v)));
                    s->span = sp;
                    return s;
                }

                throw ParseError("Unsupported AST node in AstLowerer::lowerStmt: '" + tag + "'", sp);
            }

            // =================================================================
            // Expression Lowering
            // =================================================================

            ExprPtr lowerExpr(const std::shared_ptr<peg::Ast> &node)
            {
                if (!node)
                    return nullptr;

                if (!isCanonicalAstNode(node->name) || isSemanticSlotTag(node->name))
                {
                    if (auto inner = unwrapToAstNode(node))
                        return lowerExpr(inner);
                    return nullptr;
                }

                SourceSpan sp = makeSpan(node);
                int ln = sp.line;
                const std::string &tag = node->name;

                SlotMap slots;
                collectSlots(node, slots);

                if (tag == "IntLiteral" || tag == "FloatLiteral" || tag == "NumberLiteral" || tag == "ImaginaryLiteral")
                {
                    const auto v = literals::decodeNumber(trimStr(tokenText(node)), sp);
                    ExprPtr e;
                    if (v.kind == literals::NumberValue::Kind::INT)
                        e = std::make_unique<IntLiteral>(v.i, ln);
                    else if (v.kind == literals::NumberValue::Kind::FLOAT)
                        e = std::make_unique<FloatLiteral>(v.d, ln);
                    else
                        e = std::make_unique<ImaginaryLiteral>(v.d, ln);
                    e->span = sp;
                    return e;
                }
                if (tag == "StringLiteral")
                {
                    auto e = std::make_unique<StringLiteral>(unquoteString(tokenText(node), false, ln), ln, false, false);
                    e->span = sp;
                    return e;
                }
                if (tag == "RawStringLiteral")
                {
                    std::string t = tokenText(node);
                    if (!t.empty() && t[0] == 'r')
                        t = t.substr(1);
                    auto e = std::make_unique<StringLiteral>(unquoteString(t, true), ln, true, false);
                    e->span = sp;
                    return e;
                }
                if (tag == "BytesLiteral")
                {
                    std::string t = tokenText(node);
                    if (!t.empty() && t[0] == 'b')
                        t = t.substr(1);
                    bool triple = false;
                    char quote = '"';
                    auto e = std::make_unique<BytesLiteral>(literals::decodeBytes(literals::stripQuotes(t, triple, quote), ln), ln);
                    e->span = sp;
                    return e;
                }
                if (tag == "FStringExpr")
                {
                    std::string t = tokenText(node);
                    if (!t.empty() && t[0] == 'f')
                        t = t.substr(1);
                    return lowerFString(t, sp);
                }
                if (tag == "BoolLiteral")
                {
                    bool val = hasSlotTag(node, "slot_true");
                    auto e = std::make_unique<BoolLiteral>(val, ln);
                    e->span = sp;
                    return e;
                }
                if (tag == "NoneLiteral")
                {
                    auto e = std::make_unique<NoneLiteral>(ln);
                    e->span = sp;
                    return e;
                }
                if (tag == "Identifier")
                {
                    auto e = std::make_unique<Identifier>(trimStr(tokenText(node)), ln);
                    e->span = sp;
                    return e;
                }

                if (tag == "BinaryExpr")
                {
                    ExprPtr lhs = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_lhs")));
                    std::string op = normalizeOpNode(firstSlot(slots, "slot_op"));
                    ExprPtr rhs;
                    if (op == "belong" || op == "not belong")
                    {
                        // RHS is a type name, not an expression: keep it as a bare Identifier
                        rhs = std::make_unique<Identifier>(trimStr(tokenText(firstSlot(slots, "slot_rhs"))), ln);
                    }
                    else
                        rhs = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_rhs")));
                    auto e = std::make_unique<BinaryExpr>(std::move(lhs), std::move(op), std::move(rhs), ln);
                    e->span = sp;
                    return e;
                }

                if (tag == "ChainedComparisonExpr")
                {
                    std::vector<ExprPtr> operands;
                    std::vector<std::string> ops;
                    if (auto fSlot = firstSlot(slots, "slot_lhs"))
                        operands.push_back(lowerExpr(unwrapToAstNode(fSlot)));
                    if (auto opIt = slots.find("slot_op"); opIt != slots.end())
                    {
                        for (const auto &opAst : opIt->second)
                            ops.push_back(normalizeOpNode(opAst));
                    }
                    if (auto rIt = slots.find("slot_rhs"); rIt != slots.end())
                    {
                        for (const auto &rAst : rIt->second)
                            operands.push_back(lowerExpr(unwrapToAstNode(rAst)));
                    }
                    if (operands.size() == 2 && ops.size() == 1)
                    {
                        auto e = std::make_unique<BinaryExpr>(
                            std::move(operands[0]), std::move(ops[0]), std::move(operands[1]), ln);
                        e->span = sp;
                        return e;
                    }
                    auto e = std::make_unique<ChainedComparisonExpr>(std::move(operands), std::move(ops), ln);
                    e->span = sp;
                    return e;
                }

                if (tag == "UnaryExpr")
                {
                    std::string op = normalizeOpNode(firstSlot(slots, "slot_op"));
                    if (op == "!")
                        op = "not";
                    ExprPtr opd = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_operand")));
                    auto e = std::make_unique<UnaryExpr>(std::move(op), std::move(opd), ln);
                    e->span = sp;
                    return e;
                }

                if (tag == "PostfixExpr")
                {
                    ExprPtr opd = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_operand")));
                    std::string op = normalizeOpNode(firstSlot(slots, "slot_op"));
                    auto e = std::make_unique<PostfixExpr>(std::move(op), std::move(opd), ln);
                    e->span = sp;
                    return e;
                }

                if (tag == "TernaryExpr")
                {
                    ExprPtr val = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_value")));
                    ExprPtr cond = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_cond")));
                    ExprPtr alt = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_else_value")));
                    auto e = std::make_unique<TernaryExpr>(std::move(val), std::move(cond), std::move(alt), ln);
                    e->span = sp;
                    return e;
                }

                if (tag == "IfExpr")
                {
                    std::vector<IfExprBranch> branches;
                    IfExprBranch firstB;
                    firstB.line = ln;
                    firstB.condition = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_cond")));
                    firstB.value = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_value")));
                    branches.push_back(std::move(firstB));
                    if (auto it = slots.find("slot_elif"); it != slots.end())
                    {
                        for (const auto &en : it->second)
                        {
                            SlotMap eslots;
                            collectSlots(en, eslots);
                            IfExprBranch eb;
                            eb.line = static_cast<int>(en->line) + lineOffset_;
                            eb.condition = lowerExpr(unwrapToAstNode(firstSlot(eslots, "slot_cond")));
                            eb.value = lowerExpr(unwrapToAstNode(firstSlot(eslots, "slot_value")));
                            branches.push_back(std::move(eb));
                        }
                    }
                    IfExprBranch elseB;
                    elseB.line = ln;
                    elseB.condition = nullptr;
                    elseB.value = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_else_value")));
                    branches.push_back(std::move(elseB));
                    auto e = std::make_unique<IfExpr>(std::move(branches), ln);
                    e->span = sp;
                    return e;
                }

                if (tag == "ForExpr")
                {
                    std::vector<std::string> vars;
                    bool hasRest = false;
                    std::string restName;
                    parseVarList(tokenText(firstSlot(slots, "slot_vars")), vars, hasRest, restName);
                    auto iters = lowerExprList(firstSlot(slots, "slot_iterables"));
                    auto body = lowerBlock(firstSlot(slots, "slot_body"));
                    ExprPtr defVal = firstSlot(slots, "slot_default") ? lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_default"))) : nullptr;
                    auto e = std::make_unique<ForExpr>(
                        std::move(vars), std::move(iters), std::move(body), std::move(defVal), hasRest, std::move(restName), ln);
                    e->span = sp;
                    return e;
                }

                if (tag == "WhileExpr")
                {
                    ExprPtr cond = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_cond")));
                    auto body = lowerBlock(firstSlot(slots, "slot_body"));
                    ExprPtr defVal = firstSlot(slots, "slot_default") ? lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_default"))) : nullptr;
                    auto e = std::make_unique<WhileExpr>(std::move(cond), std::move(body), std::move(defVal), ln);
                    e->span = sp;
                    return e;
                }

                if (tag == "LoopExpr")
                {
                    auto body = lowerBlock(firstSlot(slots, "slot_body"));
                    ExprPtr defVal = firstSlot(slots, "slot_default") ? lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_default"))) : nullptr;
                    auto e = std::make_unique<LoopExpr>(std::move(body), std::move(defVal), ln);
                    e->span = sp;
                    return e;
                }

                if (tag == "InCaseExpr")
                {
                    ExprPtr subj = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_subject")));
                    std::vector<InCaseExprClause> clauses;
                    if (auto cSlot = firstSlot(slots, "slot_clauses"))
                    {
                        SlotMap cslots;
                        collectSlots(cSlot, cslots);
                        if (auto it = cslots.find("slot_incase_expr_clause"); it != cslots.end())
                        {
                            for (const auto &brAst : it->second)
                            {
                                SlotMap bslots;
                                collectSlots(brAst, bslots);
                                InCaseExprClause ic;
                                ic.line = static_cast<int>(brAst->line) + lineOffset_;
                                if (auto isSlot = firstSlot(bslots, "slot_kind_is"))
                                {
                                    ic.kind = ClauseKind::IS_VALUE;
                                    ic.values = lowerExprList(isSlot);
                                }
                                else if (auto belSlot = firstSlot(bslots, "slot_kind_belong"))
                                {
                                    ic.kind = ClauseKind::BELONG_TYPE;
                                    {
                                        // the type name only, not the (dialect-renamable) `belong` keyword
                                        SlotMap tmap;
                                        collectSlots(belSlot, tmap);
                                        auto ty = firstSlot(tmap, "slot_type");
                                        ic.typeName = hasSlotTag(belSlot, "slot_type_none") ? std::string("none")
                                                                                           : trimStr(tokenText(ty ? ty : belSlot));
                                    }
                                }
                                else if (auto bindSlot = firstSlot(bslots, "slot_kind_bind"))
                                {
                                    ic.kind = ClauseKind::BIND_CAPTURE;
                                    {
                                        // the bound name only, not the (dialect-renamable) `bind` keyword
                                        SlotMap nmap;
                                        collectSlots(bindSlot, nmap);
                                        auto nm = firstSlot(nmap, "slot_name");
                                        ic.bindName = trimStr(tokenText(nm ? nm : bindSlot));
                                    }
                                }
                                if (auto gSlot = firstSlot(bslots, "slot_guard"))
                                    ic.guard = lowerExpr(unwrapToAstNode(gSlot));
                                ic.result = lowerExpr(unwrapToAstNode(firstSlot(bslots, "slot_value")));
                                clauses.push_back(std::move(ic));
                            }
                        }
                    }
                    ExprPtr elseVal = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_else_value")));
                    auto e = std::make_unique<InCaseExpr>(std::move(subj), std::move(clauses), std::move(elseVal), ln);
                    e->span = sp;
                    return e;
                }

                if (tag == "ListComprehension")
                {
                    ExprPtr val = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_value")));
                    auto clauses = lowerCompClauses(firstSlot(slots, "slot_clauses"));
                    auto e = std::make_unique<ListComprehension>(std::move(val), std::move(clauses), ln);
                    e->span = sp;
                    return e;
                }
                if (tag == "SetComprehension")
                {
                    ExprPtr val = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_value")));
                    auto clauses = lowerCompClauses(firstSlot(slots, "slot_clauses"));
                    auto e = std::make_unique<SetComprehension>(std::move(val), std::move(clauses), ln);
                    e->span = sp;
                    return e;
                }
                if (tag == "MapComprehension")
                {
                    ExprPtr key = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_key")));
                    ExprPtr val = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_value")));
                    auto clauses = lowerCompClauses(firstSlot(slots, "slot_clauses"));
                    auto e = std::make_unique<MapComprehension>(std::move(key), std::move(val), std::move(clauses), ln);
                    e->span = sp;
                    return e;
                }

                if (tag == "CallExpr")
                {
                    auto calleeAst = unwrapToAstNode(firstSlot(slots, "slot_callee"));
                    std::vector<ExprPtr> args = lowerExprList(firstSlot(slots, "slot_args"));
                    if (calleeAst && calleeAst->name == "MemberAccess")
                    {
                        SlotMap mslots;
                        collectSlots(calleeAst, mslots);
                        ExprPtr obj = lowerExpr(unwrapToAstNode(firstSlot(mslots, "slot_object")));
                        std::string memberName = trimStr(tokenText(firstSlot(mslots, "slot_member")));
                        std::vector<ExprPtr> methodArgs;
                        methodArgs.reserve(args.size() + 1);
                        methodArgs.push_back(std::move(obj));
                        for (auto &a : args)
                            methodArgs.push_back(std::move(a));
                        auto e = std::make_unique<CallExpr>(std::move(memberName), std::move(methodArgs), ln);
                        e->isMethodCall = true;
                        e->span = sp;
                        return e;
                    }
                    if (calleeAst && calleeAst->name == "Identifier")
                    {
                        auto e = std::make_unique<CallExpr>(trimStr(tokenText(calleeAst)), std::move(args), ln);
                        e->span = sp;
                        return e;
                    }
                    ExprPtr calleeExpr = lowerExpr(calleeAst);
                    auto e = std::make_unique<CallExpr>(std::move(calleeExpr), std::move(args), ln);
                    e->span = sp;
                    return e;
                }

                if (tag == "NamedArgExpr")
                {
                    std::string name = trimStr(tokenText(firstSlot(slots, "slot_name")));
                    ExprPtr val = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_value")));
                    auto e = std::make_unique<NamedArgExpr>(std::move(name), std::move(val), ln);
                    e->span = sp;
                    return e;
                }

                if (tag == "IndexAccess")
                {
                    ExprPtr obj = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_object")));
                    ExprPtr idx = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_index")));
                    auto e = std::make_unique<IndexAccess>(std::move(obj), std::move(idx), ln);
                    e->span = sp;
                    return e;
                }

                if (tag == "SliceExpr")
                {
                    ExprPtr obj = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_object")));
                    ExprPtr start = firstSlot(slots, "slot_start") ? lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_start"))) : nullptr;
                    ExprPtr end = firstSlot(slots, "slot_end") ? lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_end"))) : nullptr;
                    ExprPtr step = firstSlot(slots, "slot_step") ? lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_step"))) : nullptr;
                    auto e = std::make_unique<SliceExpr>(std::move(obj), std::move(start), std::move(end), std::move(step), ln);
                    e->span = sp;
                    return e;
                }

                if (tag == "MemberAccess")
                {
                    ExprPtr obj = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_object")));
                    std::string mem = trimStr(tokenText(firstSlot(slots, "slot_member")));
                    auto e = std::make_unique<MemberAccess>(std::move(obj), std::move(mem), ln);
                    e->span = sp;
                    return e;
                }

                if (tag == "ListLiteral")
                {
                    auto e = std::make_unique<ListLiteral>(lowerExprList(firstSlot(slots, "slot_elements")), ln);
                    e->span = sp;
                    return e;
                }
                if (tag == "TupleLiteral")
                {
                    std::vector<ExprPtr> elems;
                    collectImmediateExprs(node, elems);
                    auto e = std::make_unique<TupleLiteral>(std::move(elems), ln);
                    e->span = sp;
                    return e;
                }
                if (tag == "SetLiteral")
                {
                    auto e = std::make_unique<SetLiteral>(lowerExprList(firstSlot(slots, "slot_elements")), ln);
                    e->span = sp;
                    return e;
                }
                if (tag == "SmartCastExpr")
                {
                    std::string name = "~" + trimStr(tokenText(firstSlot(slots, "slot_name")));
                    auto e = std::make_unique<CallExpr>(std::move(name), lowerExprList(firstSlot(slots, "slot_args")), ln);
                    e->span = sp;
                    return e;
                }
                if (tag == "FrozenSetLiteral")
                {
                    auto e = std::make_unique<FrozenSetLiteral>(lowerExprList(firstSlot(slots, "slot_elements")), ln);
                    e->span = sp;
                    return e;
                }
                if (tag == "MapLiteral")
                {
                    std::vector<std::pair<ExprPtr, ExprPtr>> entries;
                    if (auto eSlot = firstSlot(slots, "slot_entries"))
                    {
                        for (const auto &entryAst : eSlot->nodes)
                        {
                            std::vector<ExprPtr> kv;
                            collectImmediateExprs(entryAst, kv);
                            if (kv.size() >= 2)
                                entries.emplace_back(std::move(kv[0]), std::move(kv[1]));
                        }
                    }
                    auto e = std::make_unique<MapLiteral>(std::move(entries), ln);
                    e->span = sp;
                    return e;
                }

                if (tag == "SpreadExpr")
                {
                    ExprPtr op = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_operand")));
                    auto e = std::make_unique<SpreadExpr>(std::move(op), ln);
                    e->span = sp;
                    return e;
                }
                if (tag == "AwaitExpr")
                {
                    ExprPtr op = lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_operand")));
                    auto e = std::make_unique<AwaitExpr>(std::move(op), ln);
                    e->span = sp;
                    return e;
                }
                if (tag == "YieldExpr")
                {
                    ExprPtr val = firstSlot(slots, "slot_value") ? lowerExpr(unwrapToAstNode(firstSlot(slots, "slot_value"))) : nullptr;
                    auto e = std::make_unique<YieldExpr>(std::move(val), ln);
                    e->span = sp;
                    return e;
                }
                if (tag == "ShellCmdExpr")
                {
                    std::string cmd = trimStr(tokenText(node));
                    if (!cmd.empty() && cmd[0] == '$')
                        cmd = trimStr(cmd.substr(1));
                    auto e = std::make_unique<ShellCmdExpr>(std::move(cmd), ln);
                    e->span = sp;
                    return e;
                }
                if (tag == "ShellBlock")
                {
                    return lowerShellBlock(node, slots, ln, sp);
                }

                if (tag == "LambdaExpr")
                {
                    std::vector<std::string> params;
                    std::vector<ExprPtr> defs;
                    std::vector<std::string> ptypes;
                    bool isVar = false;
                    std::string vname;
                    if (auto pSlot = firstSlot(slots, "slot_params"))
                        lowerParamList(pSlot, params, defs, ptypes, isVar, vname);
                    std::vector<StmtPtr> body;
                    ExprPtr singleExpr = nullptr;
                    if (auto bSlot = firstSlot(slots, "slot_body"))
                        body = lowerBlock(bSlot);
                    else if (auto vSlot = firstSlot(slots, "slot_value"))
                        singleExpr = lowerExpr(unwrapToAstNode(vSlot));
                    auto e = std::make_unique<LambdaExpr>(std::move(params), std::move(body), std::move(singleExpr), ln);
                    if (std::any_of(defs.begin(), defs.end(), [](const ExprPtr &d) { return d != nullptr; }))
                        e->defaults = std::move(defs);
                    e->span = sp;
                    return e;
                }

                throw ParseError("Unsupported AST node in AstLowerer::lowerExpr: '" + tag + "'", sp);
            }

            // =================================================================
            // Structured Sub-Lowerers
            // =================================================================

            std::unique_ptr<FnDef> lowerFnDef(const std::shared_ptr<peg::Ast> &node,
                                              const SlotMap &slots,
                                              int ln, const SourceSpan &sp)
            {
                std::string name = trimStr(tokenText(firstSlot(slots, "slot_name")));
                std::vector<std::string> params;
                std::vector<ExprPtr> defaults;
                std::vector<std::string> paramTypes;
                bool isVariadic = false;
                std::string variadicName;
                if (auto pSlot = firstSlot(slots, "slot_params"))
                {
                    lowerParamList(pSlot, params, defaults, paramTypes, isVariadic, variadicName);
                }
                auto body = lowerBlock(firstSlot(slots, "slot_body"));
                auto fn = std::make_unique<FnDef>(std::move(name), std::move(params), std::move(body), ln);
                fn->defaults = std::move(defaults);
                fn->paramTypes = std::move(paramTypes);
                fn->isVariadic = isVariadic;
                fn->variadicName = std::move(variadicName);
                if (auto rt = firstSlot(slots, "slot_return_type"))
                    fn->returnType = trimStr(tokenText(rt));
                fn->isAsync = hasSlotTag(node, "slot_async");
                fn->span = sp;
                return fn;
            }

            void lowerParamList(const std::shared_ptr<peg::Ast> &pSlot,
                                std::vector<std::string> &params,
                                std::vector<ExprPtr> &defaults,
                                std::vector<std::string> &paramTypes,
                                bool &isVariadic,
                                std::string &variadicName)
            {
                if (!pSlot)
                    return;
                SlotMap pmap;
                collectSlots(pSlot, pmap);
                if (auto it = pmap.find("param_item"); it != pmap.end())
                {
                    for (const auto &pi : it->second)
                    {
                        SlotMap islots;
                        collectSlots(pi, islots);
                        if (auto vSlot = firstSlot(islots, "slot_variadic"))
                        {
                            isVariadic = true;
                            variadicName = trimStr(tokenText(vSlot));
                            continue;
                        }
                        std::string pName = trimStr(tokenText(firstSlot(islots, "slot_name")));
                        std::string pType = firstSlot(islots, "slot_type") ? trimStr(tokenText(firstSlot(islots, "slot_type"))) : "";
                        ExprPtr defExpr = firstSlot(islots, "slot_value") ? lowerExpr(unwrapToAstNode(firstSlot(islots, "slot_value"))) : nullptr;
                        params.push_back(std::move(pName));
                        paramTypes.push_back(std::move(pType));
                        defaults.push_back(std::move(defExpr));
                    }
                }
            }

            std::vector<CompClause> lowerCompClauses(const std::shared_ptr<peg::Ast> &cSlot)
            {
                std::vector<CompClause> out;
                if (!cSlot)
                    return out;
                SlotMap cslots;
                collectSlots(cSlot, cslots);
                if (auto it = cslots.find("slot_comp_clause"); it != cslots.end())
                {
                    for (const auto &ccAst : it->second)
                    {
                        SlotMap bslots;
                        collectSlots(ccAst, bslots);
                        CompClause fc;
                        fc.isFor = true;
                        bool dummyRest = false;
                        std::string dummyName;
                        parseVarList(tokenText(firstSlot(bslots, "slot_vars")), fc.vars, dummyRest, dummyName);
                        fc.iterable = lowerExpr(unwrapToAstNode(firstSlot(bslots, "slot_iterable")));
                        out.push_back(std::move(fc));
                        if (auto condSlot = firstSlot(bslots, "slot_cond"))
                        {
                            CompClause ic;
                            ic.isFor = false;
                            ic.condition = lowerExpr(unwrapToAstNode(condSlot));
                            out.push_back(std::move(ic));
                        }
                    }
                }
                return out;
            }

            std::unique_ptr<DestructuringPattern> lowerDestructPattern(
                const std::shared_ptr<peg::Ast> &node, std::vector<std::string> &flatNames)
            {
                if (!node)
                    return nullptr;
                for (const auto &c : node->nodes)
                {
                    if (!c) continue;
                    if (auto r = lowerDestructNode(c, flatNames))
                        return r;
                }
                return nullptr;
            }

            /// Lower one node of a destructuring pattern (or search below it).
            std::unique_ptr<DestructuringPattern> lowerDestructNode(
                const std::shared_ptr<peg::Ast> &c, std::vector<std::string> &flatNames)
            {
                {
                    if (c->name == "slot_key")
                        return nullptr;
                    if (c->name == "slot_destruct_list" || c->name == "slot_destruct_tuple")
                    {
                        auto pat = std::make_unique<DestructuringPattern>(DestructuringPattern::Kind::LIST);
                        for (const auto &item : c->nodes)
                        {
                            if (auto sub = lowerDestructPattern(item, flatNames))
                                pat->elements.push_back(std::move(sub));
                        }
                        const bool topLevel = c->name == "slot_destruct_tuple";
                        size_t rests = 0;
                        for (size_t k = 0; k < pat->elements.size(); ++k)
                        {
                            if (pat->elements[k]->kind != DestructuringPattern::Kind::REST)
                                continue;
                            if (++rests > 1)
                                throw ParseError(topLevel ? "Only one rest pattern is allowed in destructuring assignment"
                                                          : "Only one rest pattern is allowed in a list destructuring pattern",
                                                 makeSpan(c));
                        }
                        for (size_t k = 0; k + 1 < pat->elements.size(); ++k)
                            if (pat->elements[k]->kind == DestructuringPattern::Kind::REST)
                                throw ParseError(topLevel ? "Rest pattern must be the last element in destructuring assignment"
                                                          : "Rest pattern must be the last element in a list destructuring pattern",
                                                 makeSpan(c));
                        return pat;
                    }
                    if (c->name == "slot_destruct_map")
                    {
                        auto pat = std::make_unique<DestructuringPattern>(DestructuringPattern::Kind::MAP);
                        for (const auto &item : c->nodes)
                        {
                            if (item && item->name == "slot_destruct_map_item")
                            {
                                SlotMap mslots;
                                collectSlots(item, mslots);
                                auto keySlot = firstSlot(mslots, "slot_key");
                                if (!keySlot)
                                {
                                    // shorthand {x}: key "x" bound to x
                                    std::string key = trimStr(tokenText(firstSlot(mslots, "slot_name")));
                                    if (key != "_") flatNames.push_back(key);
                                    pat->entries.emplace_back(
                                        key, std::make_unique<DestructuringPattern>(DestructuringPattern::Kind::NAME, key));
                                    continue;
                                }
                                // {key: pattern}: the value pattern is the item's
                                // destructuring child (not inside the key)
                                std::unique_ptr<DestructuringPattern> valPat;
                                for (const auto &ch : item->nodes)
                                {
                                    if (!ch || ch == keySlot)
                                        continue;
                                    if ((valPat = lowerDestructNode(ch, flatNames)))
                                        break;
                                }
                                if (!valPat)
                                    throw ParseError("Expected destructuring pattern", makeSpan(item));
                                // A quoted key is a literal key; any other key is
                                // an expression evaluated at run time.
                                auto keyAst = unwrapToAstNode(keySlot);
                                if (keyAst && keyAst->name == "StringLiteral")
                                    pat->entries.emplace_back(unquoteString(tokenText(keyAst), false), std::move(valPat));
                                else
                                    pat->entries.emplace_back("", std::move(valPat), lowerExpr(keyAst));
                            }
                        }
                        return pat;
                    }
                    if (c->name == "slot_destruct_rest")
                    {
                        std::string n = trimStr(tokenText(c));
                        if (n != "_") flatNames.push_back(n);
                        return std::make_unique<DestructuringPattern>(DestructuringPattern::Kind::REST, n);
                    }
                    if (c->name == "slot_destruct_name")
                    {
                        std::string n = trimStr(tokenText(c));
                        if (n != "_") flatNames.push_back(n);
                        return std::make_unique<DestructuringPattern>(DestructuringPattern::Kind::NAME, n);
                    }
                    if (auto sub = lowerDestructPattern(c, flatNames))
                        return sub;
                }
                return nullptr;
            }

            void lowerClassBody(const std::shared_ptr<peg::Ast> &bodySlot,
                                std::vector<StructFieldDef> &fields,
                                std::vector<std::unique_ptr<FnDef>> &methods,
                                std::vector<PropertyDef> &props,
                                AccessLevel currentAccess = AccessLevel::PUBLIC)
            {
                if (!bodySlot)
                    return;
                for (const auto &c : bodySlot->nodes)
                {
                    if (!c) continue;
                    if (c->name == "slot_access_section")
                    {
                        AccessLevel lvl = currentAccess;
                        if (hasSlotTag(c, "slot_access_private")) lvl = AccessLevel::PRIVATE;
                        else if (hasSlotTag(c, "slot_access_protected")) lvl = AccessLevel::PROTECTED;
                        else if (hasSlotTag(c, "slot_access_public")) lvl = AccessLevel::PUBLIC;
                        lowerClassBody(c, fields, methods, props, lvl);
                    }
                    else if (c->name == "slot_class_method")
                    {
                        SlotMap mslots;
                        collectSlots(c, mslots);
                        bool isStat = hasSlotTag(c, "slot_static");
                        bool isAbs = hasSlotTag(c, "slot_abstract");
                        if (auto sig = firstSlot(mslots, "slot_abstract_sig"))
                        {
                            SlotMap sslots;
                            collectSlots(sig, sslots);
                            std::vector<std::string> params;
                            std::vector<ExprPtr> defs;
                            std::vector<std::string> ptypes;
                            bool isVar = false;
                            std::string vname;
                            if (auto pSlot = firstSlot(sslots, "slot_params"))
                                lowerParamList(pSlot, params, defs, ptypes, isVar, vname);
                            auto fn = std::make_unique<FnDef>(trimStr(tokenText(firstSlot(sslots, "slot_name"))),
                                                              std::move(params), std::vector<StmtPtr>{},
                                                              static_cast<int>(sig->line) + lineOffset_);
                            fn->span = makeSpan(sig);
                            fn->access = currentAccess;
                            fn->isStatic = isStat;
                            fn->isAbstract = true;
                            methods.push_back(std::move(fn));
                            continue;
                        }
                        auto fnAst = unwrapToAstNode(c);
                        if (fnAst && fnAst->name == "FnDef")
                        {
                            SlotMap fslots;
                            collectSlots(fnAst, fslots);
                            auto fn = lowerFnDef(fnAst, fslots, static_cast<int>(fnAst->line) + lineOffset_, makeSpan(fnAst));
                            fn->access = currentAccess;
                            fn->isStatic = isStat;
                            fn->isAbstract = isAbs;
                            methods.push_back(std::move(fn));
                        }
                    }
                    else if (c->name == "slot_class_field")
                    {
                        SlotMap fslots;
                        collectSlots(c, fslots);
                        StructFieldDef fd;
                        fd.name = trimStr(tokenText(firstSlot(fslots, "slot_name")));
                        fd.defaultValue = lowerExpr(unwrapToAstNode(firstSlot(fslots, "slot_value")));
                        fd.line = static_cast<int>(c->line) + lineOffset_;
                        fd.access = currentAccess;
                        fd.isStatic = hasSlotTag(c, "slot_static");
                        fields.push_back(std::move(fd));
                    }
                    else if (c->name == "slot_property")
                    {
                        // Legacy: one PropertyDef per name, accessors named __get_<p> / __set_<p>.
                        const int propLine = static_cast<int>(c->line) + lineOffset_;
                        SlotMap pslots;
                        collectSlots(c, pslots);
                        auto accessor = firstSlot(pslots, "slot_prop_get");
                        const bool isGetter = accessor != nullptr;
                        if (!accessor)
                            accessor = firstSlot(pslots, "slot_prop_set");
                        if (!accessor)
                            continue;
                        SlotMap amap;
                        collectSlots(accessor, amap);
                        const std::string propName = trimStr(tokenText(firstSlot(amap, "slot_name")));
                        auto fn = lowerFnDef(accessor, amap, propLine, makeSpan(accessor));
                        fn->name = (isGetter ? "__get_" : "__set_") + propName;
                        // legacy accessors carry plain parameter names only
                        fn->paramTypes.clear();
                        fn->defaults.clear();
                        PropertyDef *pd = nullptr;
                        for (auto &p : props)
                            if (p.name == propName)
                                pd = &p;
                        if (!pd)
                        {
                            PropertyDef np;
                            np.name = propName;
                            np.line = propLine;
                            np.access = currentAccess;
                            props.push_back(std::move(np));
                            pd = &props.back();
                        }
                        if (isGetter)
                            pd->getter = std::move(fn);
                        else
                            pd->setter = std::move(fn);
                    }
                    else
                    {
                        lowerClassBody(c, fields, methods, props, currentAccess);
                    }
                }
            }

            std::unique_ptr<ShellBlock> lowerShellBlock(const std::shared_ptr<peg::Ast> &node,
                                                        const SlotMap &slots,
                                                        int ln, const SourceSpan &sp)
            {
                auto sb = std::make_unique<ShellBlock>(ShellBlockMode::PLAIN, ln);
                sb->span = sp;
                if (auto mSlot = firstSlot(slots, "slot_mode"))
                {
                    std::string m = trimStr(tokenText(mSlot));
                    if (m == "capture")
                        sb->mode = ShellBlockMode::CAPTURE;
                    else
                        throw ParseError("Expected 'capture' after 'shell->', got '" + m + "'", ln);
                }
                if (auto bodySlot = firstSlot(slots, "slot_body"))
                {
                    std::string body = tokenText(bodySlot);
                    if (body.size() >= 2 && body.front() == '{' && body.back() == '}')
                        body = body.substr(1, body.size() - 2);
                    const int bodyLine = static_cast<int>(bodySlot->line) + lineOffset_;
                    sb->segments = literals::splitShellBody(body, bodyLine);
                    for (const auto &seg : sb->segments)
                        if (seg.isExpr)
                            sb->interpolatedExprs.push_back(parseSubExpr(seg.text, seg.line));
                }
                if (auto aSlot = firstSlot(slots, "slot_args"))
                {
                    bool first = true;
                    for (auto &arg : lowerExprList(aSlot))
                    {
                        const bool isFirst = first;
                        first = false;
                        if (isFirst && !dynamic_cast<NamedArgExpr *>(arg.get()))
                        {
                            // shell(bash) { ... }: a bare word is the shell's
                            // name; anything else is an expression for it.
                            ShellOption opt;
                            opt.name = "shell";
                            opt.line = ln;
                            if (auto *id = dynamic_cast<Identifier *>(arg.get()))
                                opt.value = std::make_unique<StringLiteral>(id->name, ln);
                            else
                                opt.value = std::move(arg);
                            sb->options.push_back(std::move(opt));
                            continue;
                        }
                        if (auto *na = dynamic_cast<NamedArgExpr *>(arg.get()))
                        {
                            ShellOption opt;
                            opt.name = na->name;
                            opt.value = std::move(na->value);
                            opt.line = ln;
                            sb->options.push_back(std::move(opt));
                        }
                    }
                }
                return sb;
            }

            std::vector<std::string> extractDecorators(const std::shared_ptr<peg::Ast> &slotDecs) const
            {
                std::vector<std::string> out;
                if (!slotDecs)
                    return out;
                SlotMap dmap;
                collectSlots(slotDecs, dmap);
                if (auto it = dmap.find("slot_decorator"); it != dmap.end())
                {
                    for (const auto &d : it->second)
                        out.push_back(hasSlotTag(d, "kw_immutable") ? std::string("immutable") : trimStr(tokenText(d)));
                }
                return out;
            }

            void collectImmediateExprs(const std::shared_ptr<peg::Ast> &node, std::vector<ExprPtr> &out)
            {
                if (!node)
                    return;
                for (const auto &c : node->nodes)
                {
                    if (!c)
                        continue;
                    if (isCanonicalAstNode(c->name) && !isSemanticSlotTag(c->name))
                    {
                        if (auto e = lowerExpr(c))
                            out.push_back(std::move(e));
                    }
                    else
                    {
                        collectImmediateExprs(c, out);
                    }
                }
            }

            std::vector<ExprPtr> lowerExprList(const std::shared_ptr<peg::Ast> &slotNode)
            {
                std::vector<ExprPtr> out;
                if (!slotNode)
                    return out;
                collectImmediateExprs(slotNode, out);
                return out;
            }

            static std::vector<std::string> splitCommaIds(const std::string &raw)
            {
                std::vector<std::string> out;
                std::istringstream iss(raw);
                std::string tok;
                while (std::getline(iss, tok, ','))
                {
                    tok = trimStr(tok);
                    if (!tok.empty())
                        out.push_back(tok);
                }
                return out;
            }

            static void parseVarList(const std::string &raw,
                                     std::vector<std::string> &vars,
                                     bool &hasRest,
                                     std::string &restName)
            {
                std::istringstream iss(raw);
                std::string tok;
                while (std::getline(iss, tok, ','))
                {
                    tok = trimStr(tok);
                    if (tok.rfind("...", 0) == 0)
                    {
                        hasRest = true;
                        restName = trimStr(tok.substr(3));
                    }
                    else if (!tok.empty())
                    {
                        vars.push_back(tok);
                    }
                }
            }

            StmtPtr lowerBringStmt(const SlotMap &slots, int ln, const SourceSpan &sp)
            {
                std::string fromDir = trimStr(tokenText(firstSlot(slots, "slot_from")));
                if (!fromDir.empty())
                    fromDir = unquoteString(fromDir, false);
                std::string aliasesText = trimStr(tokenText(firstSlot(slots, "slot_aliases")));
                std::vector<std::string> aliases = aliasesText.empty() ? std::vector<std::string>{} : splitCommaIds(aliasesText);

                std::vector<BringPart> parts;
                if (auto partsSlot = firstSlot(slots, "slot_parts"))
                {
                    SlotMap pslots;
                    collectSlots(partsSlot, pslots);
                    if (auto it = pslots.find("slot_bring_part"); it != pslots.end())
                    {
                        for (const auto &bpAst : it->second)
                        {
                            SlotMap bslots;
                            collectSlots(bpAst, bslots);
                            BringPart bp;
                            if (auto itemsAst = firstSlot(bslots, "slot_bring_items"))
                            {
                                bp.items = splitCommaIds(tokenText(itemsAst));
                            }
                            else
                            {
                                bp.bringAll = true;
                            }
                            if (auto modAst = firstSlot(bslots, "slot_bring_mod"))
                            {
                                bp.hasModulePath = true;
                                std::string modStr = trimStr(tokenText(modAst));
                                size_t pos = 0;
                                while (pos < modStr.size())
                                {
                                    auto arr = modStr.find("->", pos);
                                    if (arr == std::string::npos)
                                    {
                                        bp.modulePath.push_back(trimStr(modStr.substr(pos)));
                                        break;
                                    }
                                    bp.modulePath.push_back(trimStr(modStr.substr(pos, arr - pos)));
                                    pos = arr + 2;
                                }
                            }
                            if (auto fileAst = firstSlot(bslots, "slot_bring_file"))
                            {
                                bp.filePath = unquoteString(trimStr(tokenText(fileAst)), false);
                            }
                            else if (!fromDir.empty() && !bp.hasModulePath &&
                                     fromDir.size() >= 4 && fromDir.substr(fromDir.size() - 4) == ".xel")
                            {
                                bp.filePath = fromDir;
                                fromDir.clear();
                            }
                            parts.push_back(std::move(bp));
                        }
                    }
                }

                // More aliases than imported items is an error (legacy parser wording).
                if (!aliases.empty())
                {
                    size_t totalItems = 0;
                    for (const auto &part : parts)
                        totalItems += part.bringAll ? 1 : part.items.size();
                    if (aliases.size() > totalItems)
                        throw ParseError("Too many aliases: " + std::to_string(aliases.size()) +
                                             " aliases for " + std::to_string(totalItems) + " imported items",
                                         sp);
                }

                auto s = std::make_unique<BringStmt>(std::move(parts), std::move(aliases), std::move(fromDir), ln);
                s->span = sp;
                return s;
            }
        };

    } // namespace peg_frontend
} // namespace xell
