#pragma once

// =============================================================================
// GrammarValidator (Layer C) — Validates & compiles .xesy PEG grammars once
// =============================================================================

#include "../common/dialect_convert.hpp"
#include "../lib/errors/error.hpp"
#include "../PEG/peglib.h"
#include "ast_schema.hpp"
#include "default_grammar.hpp"
#include <regex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace xell
{
    namespace peg_frontend
    {

        struct GrammarValidationResult
        {
            bool valid = true;
            std::vector<std::string> errors;
        };

        class GrammarValidator
        {
        public:
            /// Validate a resolved XesyConfig and compile its grammar into a binary blob
            /// in a single pass (no double-compilation).
            static GrammarValidationResult validateAndCompile(
                const dialect::XesyConfig &cfg,
                std::vector<uint8_t> *outBlob = nullptr,
                bool throwOnError = true)
            {
                GrammarValidationResult res;

                // 1. Validate [KeyWords] keys are known canonical Xell keywords
                const auto &kwMap = keywordRuleNames();
                for (const auto &[canonical, custom] : cfg.keywords)
                {
                    if (kwMap.find(canonical) == kwMap.end())
                    {
                        int ln = 1;
                        auto it = cfg.keywordLines.find(canonical);
                        if (it != cfg.keywordLines.end())
                            ln = it->second;
                        std::string msg = "Unknown keyword '" + canonical + "' in [KeyWords] of '" +
                                          cfg.filePath + "' (line " + std::to_string(ln) + ")";
                        res.valid = false;
                        res.errors.push_back(msg);
                        if (throwOnError)
                            throw ModuleError(msg, ln);
                    }
                }

                // 1b. Validate [Operators] keys are known canonical operator symbols
                const auto &opMap = operatorRuleNames();
                for (const auto &[canonical, custom] : cfg.operators)
                {
                    if (opMap.find(canonical) == opMap.end())
                    {
                        int ln = 1;
                        auto it = cfg.operatorLines.find(canonical);
                        if (it != cfg.operatorLines.end())
                            ln = it->second;
                        std::string msg = "Unknown operator '" + canonical + "' in [Operators] of '" +
                                          cfg.filePath + "' (line " + std::to_string(ln) + ")";
                        res.valid = false;
                        res.errors.push_back(msg);
                        if (throwOnError)
                            throw ModuleError(msg, ln);
                    }
                }

                // 1c. Custom block delimiters: both, xell layout only, distinct,
                //     and not spelled like a keyword of the dialect.
                if (!cfg.meta.blockStart.empty() || !cfg.meta.blockEnd.empty())
                {
                    const int ln = cfg.meta.blockDelimLine ? cfg.meta.blockDelimLine : 1;
                    std::string problem;
                    if (cfg.meta.blockStart.empty() || cfg.meta.blockEnd.empty())
                        problem = "block_start and block_end must be set together";
                    else if (cfg.meta.layout != "xell")
                        problem = "block_start / block_end need layout = \"xell\" (the " + cfg.meta.layout +
                                  " layout has its own delimiters)";
                    else if (cfg.meta.blockStart == cfg.meta.blockEnd)
                        problem = "block_start and block_end must differ";
                    else
                    {
                        for (const auto &[canonical, rule] : keywordRuleNames())
                        {
                            auto it = cfg.keywords.find(canonical);
                            const std::string &word = (it != cfg.keywords.end() && !it->second.empty()) ? it->second : canonical;
                            if (word == cfg.meta.blockStart || word == cfg.meta.blockEnd)
                            {
                                problem = "block delimiter '" + word + "' is already the keyword '" + canonical + "'";
                                break;
                            }
                        }
                    }
                    if (!problem.empty())
                    {
                        std::string msg = "Invalid block delimiters in [Meta] of '" + cfg.filePath + "' (line " +
                                          std::to_string(ln) + "): " + problem;
                        res.valid = false;
                        res.errors.push_back(msg);
                        if (throwOnError)
                            throw ModuleError(msg, ln);
                    }
                }

                // 2. Compose the full PEG grammar with line mapping
                ComposedGrammar composed = composePegGrammarWithMap(cfg);

                std::vector<std::string> order;
                std::map<std::string, std::string> rules;
                mergePegRulesInto(composed.text, order, rules);

                // Build ruleName -> ast_name map
                std::unordered_map<std::string, std::string> ruleAstName;
                std::regex astNameRe(R"(\{\s*[^}]*\bast_name\s*:\s*([A-Za-z_][A-Za-z0-9_]*)\b[^}]*\})");
                for (const auto &rName : order)
                {
                    const std::string &rText = rules[rName];
                    std::smatch m;
                    if (std::regex_search(rText, m, astNameRe))
                    {
                        std::string tag = m[1].str();
                        ruleAstName[rName] = tag;

                        if (!isSemanticSlotTag(tag) && !isCanonicalAstNode(tag))
                        {
                            std::string msg = "Grammar error in rule '" + rName +
                                              "': unknown ast_name '" + tag + "' (not a canonical Xell AST node)";
                            res.valid = false;
                            res.errors.push_back(msg);
                            if (throwOnError)
                                throw ModuleError(msg, cfg.pegStartLine);
                        }
                    }
                }

                // 3. Validate required semantic slots on user [PEG] rules (stopping at nested AST nodes)
                if (!cfg.pegRules.empty())
                {
                    std::vector<std::string> userOrder;
                    std::map<std::string, std::string> userRules;
                    mergePegRulesInto(cfg.pegRules, userOrder, userRules);

                    for (const auto &rName : userOrder)
                    {
                        auto it = ruleAstName.find(rName);
                        if (it == ruleAstName.end())
                            continue;
                        const std::string &tag = it->second;
                        if (isSemanticSlotTag(tag))
                            continue;

                        const auto &schema = canonicalAstSchema().at(tag);
                        if (schema.requiredSlots.empty())
                            continue;

                        std::unordered_set<std::string> reachableSlots;
                        std::unordered_set<std::string> visitedRules;
                        collectReachableSlots(rules[rName], rules, ruleAstName, visitedRules, reachableSlots, 0);

                        for (const auto &reqSlot : schema.requiredSlots)
                        {
                            if (reachableSlots.find(reqSlot) == reachableSlots.end())
                            {
                                std::string msg = "Grammar validation error in '" + cfg.filePath +
                                                  "' rule '" + rName + "' ({ ast_name: " + tag +
                                                  " }): missing required semantic slot '" + reqSlot + "'";
                                res.valid = false;
                                res.errors.push_back(msg);
                                if (throwOnError)
                                    throw ModuleError(msg, cfg.pegStartLine);
                            }
                        }
                    }
                }

                // 4. Single-pass compile with cpp-peglib, mapping error line back to user .xesy line
                peg::parser parser;
                std::string pegErr;
                int pegErrLine = 1;
                parser.set_logger([&](size_t line, size_t col, const std::string &msg, const std::string &) {
                    if (pegErr.empty())
                    {
                        int mappedLine = static_cast<int>(line);
                        if (line < composed.lineToUserLine.size() && composed.lineToUserLine[line] > 0)
                            mappedLine = composed.lineToUserLine[line];
                        pegErrLine = mappedLine;
                        pegErr = "PEG grammar error in '" +
                                 (cfg.filePath.empty() ? std::string("<default>") : cfg.filePath) +
                                 "' at line " + std::to_string(mappedLine) + ":" +
                                 std::to_string(col) + ": " + msg;
                    }
                });

                if (!parser.load_grammar(composed.text.c_str(), composed.text.size()))
                {
                    if (pegErr.empty())
                        pegErr = "Failed to compile PEG grammar";
                    res.valid = false;
                    res.errors.push_back(pegErr);
                    if (throwOnError)
                        throw ModuleError(pegErr, pegErrLine);
                }
                else if (outBlob)
                {
                    *outBlob = parser.serialize_grammar();
                }

                return res;
            }

            static GrammarValidationResult validate(const dialect::XesyConfig &cfg,
                                                    bool throwOnError = true)
            {
                return validateAndCompile(cfg, nullptr, throwOnError);
            }

        private:
            static void collectReachableSlots(
                const std::string &ruleBody,
                const std::map<std::string, std::string> &allRules,
                const std::unordered_map<std::string, std::string> &ruleAstName,
                std::unordered_set<std::string> &visited,
                std::unordered_set<std::string> &outSlots,
                int depth)
            {
                if (depth > 8)
                    return;

                auto arrowPos = ruleBody.find("<-");
                std::string rhs = (arrowPos != std::string::npos) ? ruleBody.substr(arrowPos + 2) : ruleBody;

                std::string cleaned;
                bool inSq = false, inDq = false, inBrace = false;
                auto isUnescaped = [&](size_t idx) -> bool {
                    size_t bs = 0;
                    while (bs < idx && rhs[idx - 1 - bs] == '\\')
                        bs++;
                    return (bs % 2) == 0;
                };
                for (size_t i = 0; i < rhs.size(); ++i)
                {
                    char c = rhs[i];
                    if (c == '\'' && !inDq && !inBrace && isUnescaped(i))
                    {
                        inSq = !inSq;
                        continue;
                    }
                    if (c == '"' && !inSq && !inBrace && isUnescaped(i))
                    {
                        inDq = !inDq;
                        continue;
                    }
                    if (c == '{' && !inSq && !inDq)
                    {
                        inBrace = true;
                        continue;
                    }
                    if (c == '}' && inBrace)
                    {
                        inBrace = false;
                        continue;
                    }
                    if (!inSq && !inDq && !inBrace)
                        cleaned += c;
                }

                std::regex idRe(R"(\b([A-Za-z_][A-Za-z0-9_]*)\b)");
                auto begin = std::sregex_iterator(cleaned.begin(), cleaned.end(), idRe);
                auto end = std::sregex_iterator();
                for (auto it = begin; it != end; ++it)
                {
                    std::string sym = (*it)[1].str();
                    auto astIt = ruleAstName.find(sym);
                    if (astIt != ruleAstName.end())
                    {
                        if (isSemanticSlotTag(astIt->second))
                        {
                            outSlots.insert(astIt->second);
                            // Stop recursion at semantic slot boundaries to match AstLowerer::collectSlots()
                            continue;
                        }
                        // Stop recursion at nested canonical AST nodes so inner slots
                        // do not leak into outer required-slot validation!
                        else if (isCanonicalAstNode(astIt->second))
                        {
                            continue;
                        }
                    }

                    if (visited.insert(sym).second)
                    {
                        auto rIt = allRules.find(sym);
                        if (rIt != allRules.end())
                        {
                            collectReachableSlots(rIt->second, allRules, ruleAstName, visited, outSlots, depth + 1);
                        }
                    }
                }
            }
        };

    } // namespace peg_frontend
} // namespace xell
