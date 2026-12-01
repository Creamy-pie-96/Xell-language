#pragma once

// =============================================================================
// LayoutPreprocessor (Phase 2.5) — Indentation layout pre-pass for PEG
// =============================================================================
// Converts indentation changes into synthetic INDENT (\x1E) and DEDENT (\x1F)
// markers while preserving exact newline counts and recording per-line column
// adjustments for SourceSpan accuracy.
// =============================================================================

#include "../lib/errors/error.hpp"
#include <sstream>
#include <string>
#include <vector>

namespace xell
{
    namespace peg_frontend
    {

        struct LayoutResult
        {
            std::string text;
            std::vector<int> lineColAdjustments; // 1-based line -> synthetic prefix bytes
        };

        class LayoutPreprocessor
        {
        public:
            static constexpr char INDENT_CHAR = '\x1E';
            static constexpr char DEDENT_CHAR = '\x1F';

            static LayoutResult processIndentLayoutWithMap(const std::string &source)
            {
                std::vector<int> indentStack = {0};
                std::ostringstream out;
                LayoutResult res;
                res.lineColAdjustments.push_back(0); // 0-index unused

                std::istringstream iss(source);
                std::string line;
                int lineNum = 0;
                int bracketDepth = 0;
                bool inBlockComment = false;

                while (std::getline(iss, line))
                {
                    lineNum++;
                    bool hasCr = (!line.empty() && line.back() == '\r');
                    if (hasCr)
                        line.pop_back();

                    int prefixBytes = 0;

                    size_t firstNonWs = line.find_first_not_of(" \t");
                    bool isBlankOrComment = inBlockComment ||
                                            (firstNonWs == std::string::npos) ||
                                            (line[firstNonWs] == '#');

                    // If line starts with --> (and not already inBlockComment), scan past any
                    // single-line --> ... <-- block comments to see if real code follows!
                    size_t effectiveIndentCol = (firstNonWs != std::string::npos) ? firstNonWs : 0;
                    if (!isBlankOrComment && firstNonWs + 2 < line.size() &&
                        line.compare(firstNonWs, 3, "-->") == 0)
                    {
                        size_t scan = firstNonWs;
                        bool stillCommentOnly = false;
                        while (scan < line.size())
                        {
                            while (scan < line.size() && (line[scan] == ' ' || line[scan] == '\t'))
                                scan++;
                            if (scan >= line.size() || line[scan] == '#')
                            {
                                stillCommentOnly = true;
                                break;
                            }
                            if (scan + 2 < line.size() && line.compare(scan, 3, "-->") == 0)
                            {
                                auto closePos = line.find("<--", scan + 3);
                                if (closePos == std::string::npos)
                                {
                                    stillCommentOnly = true;
                                    break;
                                }
                                scan = closePos + 3;
                                continue;
                            }
                            break; // real code found after block comment
                        }
                        if (stillCommentOnly)
                            isBlankOrComment = true;
                        else
                            effectiveIndentCol = firstNonWs; // line's leading whitespace determines indent
                    }

                    if (!isBlankOrComment && bracketDepth == 0)
                    {
                        int indent = 0;
                        for (size_t i = 0; i < effectiveIndentCol; ++i)
                        {
                            indent += (line[i] == '\t') ? 4 : 1;
                        }

                        int currentIndent = indentStack.back();
                        if (indent > currentIndent)
                        {
                            indentStack.push_back(indent);
                            out << INDENT_CHAR;
                            prefixBytes += 1;
                        }
                        else if (indent < currentIndent)
                        {
                            while (indentStack.size() > 1 && indentStack.back() > indent)
                            {
                                indentStack.pop_back();
                                out << DEDENT_CHAR << ' ';
                                prefixBytes += 2;
                            }
                            if (indentStack.back() != indent)
                            {
                                throw ParseError(
                                    "Inconsistent indentation (dedent does not match any outer level)",
                                    lineNum);
                            }
                        }
                    }

                    res.lineColAdjustments.push_back(prefixBytes);

                    // Track strings (with proper backslash parity), # comments, --> ... <-- block comments, and brackets
                    bool inSq = false, inDq = false;
                    auto isUnescaped = [&](size_t idx) -> bool {
                        size_t bs = 0;
                        while (bs < idx && line[idx - 1 - bs] == '\\')
                            bs++;
                        return (bs % 2) == 0;
                    };

                    for (size_t i = 0; i < line.size(); ++i)
                    {
                        char c = line[i];
                        if (inBlockComment)
                        {
                            if (i + 2 < line.size() && line.compare(i, 3, "<--") == 0)
                            {
                                inBlockComment = false;
                                i += 2;
                            }
                            continue;
                        }

                        if (c == '\'' && !inDq && isUnescaped(i))
                        {
                            inSq = !inSq;
                        }
                        else if (c == '"' && !inSq && isUnescaped(i))
                        {
                            inDq = !inDq;
                        }
                        else if (!inSq && !inDq)
                        {
                            if (c == '#')
                                break;
                            if (i + 2 < line.size() && line.compare(i, 3, "-->") == 0)
                            {
                                inBlockComment = true;
                                i += 2;
                                continue;
                            }
                            if (c == '(' || c == '[' || c == '{')
                                bracketDepth++;
                            else if ((c == ')' || c == ']' || c == '}') && bracketDepth > 0)
                                bracketDepth--;
                        }
                    }

                    out << line;
                    if (hasCr)
                        out << '\r';
                    out << '\n';
                }

                // Close any remaining open indentation blocks at EOF
                while (indentStack.size() > 1)
                {
                    indentStack.pop_back();
                    out << DEDENT_CHAR;
                }

                res.text = out.str();
                return res;
            }

            static std::string processIndentLayout(const std::string &source)
            {
                return processIndentLayoutWithMap(source).text;
            }
        };

    } // namespace peg_frontend
} // namespace xell
