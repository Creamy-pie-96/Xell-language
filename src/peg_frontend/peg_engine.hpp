#pragma once

// =============================================================================
// XellPegEngine (Layer B) — Scannerless Packrat PEG Parser + Layout + Error Reporting
// =============================================================================

#include "../PEG/peglib.h"
#include "../common/dialect_convert.hpp"
#include "../common/source_span.hpp"
#include "../lib/errors/error.hpp"
#include "ast_lowerer.hpp"
#include "dialect_converter.hpp"
#include "default_grammar.hpp"
#include "grammar_validator.hpp"
#include "layout_preprocessor.hpp"
#include "peg_error_mapper.hpp"
#include <algorithm>
#include <cctype>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace xell
{
    namespace peg_frontend
    {

        /// A keyword occurrence in the ORIGINAL source text (byte offsets), for
        /// in-place dialect conversion: everything outside these spans —
        /// comments, blank lines, indentation, formatting — is left untouched.
        struct KeywordSpan
        {
            std::string canonical; // canonical Xell keyword, e.g. "if"
            std::string rule;      // grammar rule, e.g. "KW_IF"
            size_t offset = 0;     // byte offset in the original source
            size_t length = 0;     // byte length of the keyword as written
            int line = 0;          // 1-based line in the original source
            int col = 0;           // 1-based column in the original source
        };

        class XellPegEngine
        {
        public:
            /// Parse source code using either a resolved XesyConfig or the default Xell PEG grammar.
            static std::shared_ptr<Program> parse(const std::string &source,
                                                  const dialect::XesyConfig &cfg,
                                                  uint32_t fileId = 0,
                                                  const std::string &filePath = "<unknown>")
            {
                auto blob = getOrCompileBlob(cfg);
                std::string prepared;
                std::vector<int> colAdjustments;
                std::shared_ptr<peg::Ast> ast = parseTree(source, cfg, *blob, fileId, filePath, prepared, colAdjustments);
                return lowerTree(ast, blob, prepared, colAdjustments, fileId, filePath);
            }

            /// Every keyword token of `source` (parsed with `cfg`), in source order,
            /// with byte offsets into `source` itself (indent-layout markers are
            /// mapped back out). Throws ParseError/LexerError like parse().
            static std::vector<KeywordSpan> collectKeywordSpans(const std::string &source,
                                                                const dialect::XesyConfig &cfg,
                                                                const std::string &filePath = "<unknown>")
            {
                auto blob = getOrCompileBlob(cfg);
                std::string prepared;
                std::vector<int> colAdjustments;
                auto ast = parseTree(source, cfg, *blob, 0, filePath, prepared, colAdjustments);

                std::unordered_map<std::string, std::string> ruleToCanonical;
                for (const auto &[canonical, rule] : keywordRuleNames())
                    ruleToCanonical[rule] = canonical;

                // Original line starts (the layout pass keeps one prepared line per source line).
                std::vector<size_t> lineStarts{0, 0};
                for (size_t i = 0; i < source.size(); ++i)
                    if (source[i] == '\n')
                        lineStarts.push_back(i + 1);

                std::vector<KeywordSpan> out;
                std::function<void(const std::shared_ptr<peg::Ast> &)> walk = [&](const std::shared_ptr<peg::Ast> &n)
                {
                    if (!n)
                        return;
                    auto it = ruleToCanonical.find(n->original_name);
                    if (it != ruleToCanonical.end())
                    {
                        std::string word(n->token);
                        while (!word.empty() && std::isspace(static_cast<unsigned char>(word.back())))
                            word.pop_back();
                        KeywordSpan ks;
                        ks.canonical = it->second;
                        ks.rule = it->first;
                        ks.line = static_cast<int>(n->line);
                        ks.col = static_cast<int>(n->column);
                        if (ks.line > 0 && static_cast<size_t>(ks.line) < colAdjustments.size())
                            ks.col -= colAdjustments[ks.line];
                        ks.length = word.size();
                        if (ks.line > 0 && static_cast<size_t>(ks.line) < lineStarts.size())
                            ks.offset = lineStarts[ks.line] + static_cast<size_t>(std::max(0, ks.col - 1));
                        out.push_back(std::move(ks));
                        return;
                    }
                    for (const auto &c : n->nodes)
                        walk(c);
                };
                walk(ast);
                std::sort(out.begin(), out.end(), [](const KeywordSpan &a, const KeywordSpan &b)
                          { return a.offset < b.offset; });
                out.erase(std::unique(out.begin(), out.end(), [](const KeywordSpan &a, const KeywordSpan &b)
                                      { return a.offset == b.offset; }),
                          out.end());
                return out;
            }

            /// Rewrite the keywords of `source` from dialect `from` to dialect `to`
            /// in place. Only keyword spans change; comments, blank lines and all
            /// other formatting are preserved byte for byte. Block layout (`: ;` vs
            /// braces vs indentation) is not converted here.
            static std::string convertKeywords(const std::string &source,
                                               const dialect::XesyConfig &from,
                                               const dialect::XesyConfig &to,
                                               const std::string &filePath = "<unknown>")
            {
                auto spans = collectKeywordSpans(source, from, filePath);
                std::string out = source;
                for (auto it = spans.rbegin(); it != spans.rend(); ++it)
                {
                    auto kw = to.keywords.find(it->canonical);
                    const std::string &word = kw != to.keywords.end() ? kw->second : it->canonical;
                    out.replace(it->offset, it->length, word);
                }
                return out;
            }

            /// Convert `source` from dialect `from` to dialect `to`: keywords,
            /// operators ([Operators]) and block layout (`: ;` / braces /
            /// indentation). Only those tokens change; comments, blank lines,
            /// strings and relative indentation are kept. The result is parsed
            /// with `to` and must give the same canonical token stream, or a
            /// ParseError is thrown. `source` must not contain an @grammar line.
            static std::string convertDialect(const std::string &source,
                                              const dialect::XesyConfig &from,
                                              const dialect::XesyConfig &to,
                                              const std::string &filePath = "<unknown>")
            {
                auto blob = getOrCompileBlob(from);
                std::string prepared;
                std::vector<int> colAdjustments;
                auto tree = parseTree(source, from, *blob, 0, filePath, prepared, colAdjustments);
                const auto fromSub = subParser(blob);
                std::string out = DialectConverter::convert(source, prepared, colAdjustments, tree, from, to, fromSub);

                // Safety net: the output must parse in the target dialect and
                // carry the same keywords, operators, names and literals.
                auto toBlob = getOrCompileBlob(to);
                std::string toPrepared;
                std::vector<int> toAdj;
                std::shared_ptr<peg::Ast> toTree;
                try
                {
                    toTree = parseTree(out, to, *toBlob, 0, filePath, toPrepared, toAdj);
                }
                catch (const XellError &e)
                {
                    throw ParseError(std::string("Dialect conversion produced invalid code: ") + e.what(), 1);
                }
                if (DialectConverter::canonicalTokens(tree, fromSub) !=
                    DialectConverter::canonicalTokens(toTree, subParser(toBlob)))
                    throw ParseError("Dialect conversion changed the program structure (keyword/operator spelling "
                                     "collides with a name in the target dialect?)",
                                     1);
                return out;
            }

            /// Parser for interpolated expressions in one dialect (no layout pass:
            /// an expression has no blocks). nullptr result = does not parse.
            static DialectConverter::SubParse subParser(const std::shared_ptr<const std::vector<uint8_t>> &blob)
            {
                return [blob](const std::string &text) -> std::shared_ptr<peg::Ast>
                {
                    peg::parser p;
                    if (!p.load_blob(*blob))
                        return nullptr;
                    p.enable_packrat_parsing();
                    p.enable_ast<peg::Ast>(false, false);
                    p.set_error_reporter([](const peg::ErrorReport &) {});
                    // Ast tokens are views into the parsed text, and callers
                    // pass temporaries: the tree returned owns a copy.
                    struct Parsed
                    {
                        std::string text;
                        std::shared_ptr<peg::Ast> ast;
                    };
                    auto parsed = std::make_shared<Parsed>();
                    parsed->text = text;
                    if (!p.parse_n(parsed->text.data(), parsed->text.size(), parsed->ast, "<interpolation>"))
                        return nullptr;
                    return std::shared_ptr<peg::Ast>(parsed, parsed->ast.get());
                };
            }

            static void clearCache()
            {
                std::lock_guard<std::mutex> lk(cacheMtx());
                blobCache().clear();
            }

        private:
            static std::shared_ptr<peg::Ast> parseTree(const std::string &source,
                                                       const dialect::XesyConfig &cfg,
                                                       const std::vector<uint8_t> &blobBytes,
                                                       uint32_t fileId,
                                                       const std::string &filePath,
                                                       std::string &prepared,
                                                       std::vector<int> &colAdjustments)
            {
                const auto *blob = &blobBytes;

                prepared = source;
                colAdjustments.clear();
                if (cfg.meta.layout == "indent")
                {
                    auto layoutRes = LayoutPreprocessor::processIndentLayoutWithMap(source);
                    prepared = std::move(layoutRes.text);
                    colAdjustments = std::move(layoutRes.lineColAdjustments);
                }

                peg::parser parser;
                if (!parser.load_blob(*blob))
                {
                    throw ModuleError("Internal PEG blob load failure for grammar '" + cfg.filePath + "'", 1);
                }
                parser.enable_packrat_parsing();
                parser.enable_ast<peg::Ast>(/*collapse_mode=*/false, /*opt_mode=*/false);

                bool failed = false;
                PegFailure failure;
                parser.set_error_reporter([&](const peg::ErrorReport &report) {
                    if (failed)
                        return;
                    failed = true;
                    failure.line = report.line;
                    failure.col = report.col;
                    failure.position = report.position;
                    failure.unexpected = report.unexpected_token;
                    failure.expectedLiterals = report.expected_literals;
                    failure.expectedRules = report.expected_rules;
                    failure.message = report.message;
                });

                std::shared_ptr<peg::Ast> ast;
                if (!parser.parse_n(prepared.data(), prepared.size(), ast,
                                    filePath.empty() ? "<unknown>" : filePath.c_str()))
                {
                    // D20: syntax diagnostics go through the mapper (legacy wording).
                    MappedError me = PegErrorMapper::map(failure, prepared, cfg, &parser);
                    if (me.message.empty())
                        me.message = "Syntax error";
                    int errCol = me.col;
                    if (me.line > 0 && static_cast<size_t>(me.line) < colAdjustments.size())
                        errCol = std::max(1, errCol - colAdjustments[me.line]);
                    SourceSpan sp{fileId, me.line, errCol, me.line, errCol};
                    if (me.lexical)
                        throw LexerError(me.message, me.line);
                    throw ParseError(me.message, sp);
                }

                // Statements sharing a line need `.` or a block end between them.
                MappedError sep;
                if (PegErrorMapper::checkStatementSeparation(ast, prepared, sep))
                {
                    int errCol = sep.col;
                    if (sep.line > 0 && static_cast<size_t>(sep.line) < colAdjustments.size())
                        errCol = std::max(1, errCol - colAdjustments[sep.line]);
                    throw ParseError(sep.message, SourceSpan{fileId, sep.line, errCol, sep.line, errCol});
                }
                return ast;
            }

            static std::shared_ptr<Program> lowerTree(const std::shared_ptr<peg::Ast> &ast,
                                                      const std::shared_ptr<const std::vector<uint8_t>> &blob,
                                                      const std::string &prepared,
                                                      const std::vector<int> &colAdjustments,
                                                      uint32_t fileId,
                                                      const std::string &filePath)
            {
                // Provide sub-expression parser callback using the SAME active PEG grammar!
                AstLowerer::SubExprParser subExprFn;
                subExprFn = [blob, &subExprFn, fileId, &filePath](const std::string &exprSrc, int lineOffset) -> ExprPtr {
                    peg::parser subParser;
                    if (!subParser.load_blob(*blob))
                        throw ParseError("Internal PEG blob load failure for sub-expression", lineOffset);
                    subParser.enable_packrat_parsing();
                    subParser.enable_ast<peg::Ast>(false, false);

                    std::string subErr;
                    subParser.set_error_reporter([&](const peg::ErrorReport &rep) {
                        if (subErr.empty())
                            subErr = rep.message.empty() ? "Invalid interpolated expression" : rep.message;
                    });

                    std::shared_ptr<peg::Ast> subAst;
                    if (!subParser.parse_n(exprSrc.data(), exprSrc.size(), subAst,
                                           filePath.empty() ? "<interp>" : filePath.c_str()))
                    {
                        throw ParseError(subErr.empty() ? "Invalid interpolated expression" : subErr, lineOffset);
                    }

                    AstLowerer subLowerer(fileId, subExprFn, lineOffset - 1);
                    auto subProg = subLowerer.lower(subAst);
                    if (subProg && subProg->statements.size() == 1)
                    {
                        if (auto *es = dynamic_cast<ExprStmt *>(subProg->statements[0].get()))
                            return std::move(es->expr);
                    }
                    throw ParseError("Expected expression inside interpolation", lineOffset);
                };

                AstLowerer lowerer(fileId, subExprFn, 0, &colAdjustments);
                lowerer.setSourceText(&prepared);
                return lowerer.lower(ast);
            }

            static std::mutex &cacheMtx()
            {
                static std::mutex m;
                return m;
            }

            static std::unordered_map<std::string, std::shared_ptr<const std::vector<uint8_t>>> &blobCache()
            {
                static std::unordered_map<std::string, std::shared_ptr<const std::vector<uint8_t>>> cache;
                return cache;
            }

            static std::shared_ptr<const std::vector<uint8_t>> getOrCompileBlob(const dialect::XesyConfig &cfg)
            {
                std::string key = (cfg.contentHash.empty() ? std::string("__default__") : cfg.contentHash) +
                                  "|" + cfg.meta.layout + "|" + cfg.meta.inherits;
                {
                    std::lock_guard<std::mutex> lk(cacheMtx());
                    auto it = blobCache().find(key);
                    if (it != blobCache().end())
                        return it->second;
                }

                // Single-pass validation + compilation
                auto blob = std::make_shared<std::vector<uint8_t>>();
                GrammarValidator::validateAndCompile(cfg, blob.get(), /*throwOnError=*/true);

                std::lock_guard<std::mutex> lk(cacheMtx());
                auto [it, _] = blobCache().emplace(key, blob);
                return it->second;
            }
        };

    } // namespace peg_frontend
} // namespace xell
