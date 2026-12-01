#pragma once

// =============================================================================
// XellPegEngine (Layer B) — Scannerless Packrat PEG Parser + Layout + Error Reporting
// =============================================================================

#include "../PEG/peglib.h"
#include "../common/dialect_convert.hpp"
#include "../common/source_span.hpp"
#include "../lib/errors/error.hpp"
#include "ast_lowerer.hpp"
#include "default_grammar.hpp"
#include "grammar_validator.hpp"
#include "layout_preprocessor.hpp"
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace xell
{
    namespace peg_frontend
    {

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

                std::string prepared = source;
                std::vector<int> colAdjustments;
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

                std::string errMsg;
                int errLine = 1;
                int errCol = 1;
                parser.set_error_reporter([&](const peg::ErrorReport &report) {
                    if (errMsg.empty())
                    {
                        errLine = static_cast<int>(report.line);
                        errCol = static_cast<int>(report.col);
                        if (errLine > 0 && static_cast<size_t>(errLine) < colAdjustments.size())
                        {
                            errCol = std::max(1, errCol - colAdjustments[errLine]);
                        }
                        if (!report.message.empty())
                        {
                            errMsg = report.message;
                        }
                        else
                        {
                            errMsg = "syntax error";
                            if (!report.unexpected_token.empty())
                                errMsg += ", unexpected '" + report.unexpected_token + "'";
                            if (!report.expected_literals.empty())
                            {
                                errMsg += ", expecting ";
                                for (size_t i = 0; i < report.expected_literals.size() && i < 5; ++i)
                                {
                                    if (i > 0) errMsg += " or ";
                                    errMsg += "'" + report.expected_literals[i] + "'";
                                }
                            }
                        }
                    }
                });

                std::shared_ptr<peg::Ast> ast;
                if (!parser.parse_n(prepared.data(), prepared.size(), ast,
                                    filePath.empty() ? "<unknown>" : filePath.c_str()))
                {
                    if (errMsg.empty())
                        errMsg = "Syntax error";
                    SourceSpan sp{fileId, errLine, errCol, errLine, errCol};
                    throw ParseError(errMsg, sp);
                }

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
                return lowerer.lower(ast);
            }

            static void clearCache()
            {
                std::lock_guard<std::mutex> lk(cacheMtx());
                blobCache().clear();
            }

        private:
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
