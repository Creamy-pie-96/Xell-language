#pragma once

// =============================================================================
// Xell Sectioned .xesy Grammar Config & @grammar Directive Utilities
// =============================================================================
//
// Sectioned .xesy format:
//   [Meta]
//   dialect_name = "My Dialect"
//   author = "Zero"
//   xell_version = "0.1.0"
//   inherits = "default"        # "default", "none", or path to parent .xesy
//   layout = "xell"             # "xell", "brace", or "indent"
//   block_start = "begin"       # optional, xell layout only: words / symbols
//   block_end = "end"           #   used in place of ':' and ';'
//   version = "1"
//
//   [KeyWords]
//   if = "jodi"
//   else = "nahole"
//
//   [Operators]                 # canonical operator symbol -> dialect spelling
//   "==" = "equals"
//   "->" = "'s"
//
//   [PEG]
//   IfStmt <- SlotCond 'then' SlotBody (SlotElse)? '.' { ast_name: IfStmt }
//
// =============================================================================

#include <string>
#include <map>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <sstream>
#include <fstream>
#include <filesystem>
#include <algorithm>
#include "json.hpp"
#include "../hash/hash_algorithm.hpp"
#include "../lib/errors/error.hpp"

namespace dialect
{

    // ── Structs ──────────────────────────────────────────────

    struct XesyMeta
    {
        std::string dialectName;
        std::string author;
        std::string xellVersion = "0.1.0";
        std::string inherits = "default"; // "default", "none", or path
        std::string layout = "xell";      // "xell", "brace", or "indent"
        std::string version = "1";
        // Custom block delimiters for the xell layout (`block_start = "begin"`,
        // `block_end = "end"`); empty = ':' / ';'. Like ': ;', an if / try
        // chain shares one closer.
        std::string blockStart;
        std::string blockEnd;
        bool hasInherits = false;
        bool hasLayout = false;
        bool hasVersion = false;
        bool hasBlockDelims = false;
        int blockDelimLine = 0;

        /// Text that opens a block in this layout (indent: the ':' before the INDENT).
        std::string blockOpen() const
        {
            if (layout == "brace")
                return "{";
            if (layout == "indent" || blockStart.empty())
                return ":";
            return blockStart;
        }
        /// Text that closes a block ("" for the indent layout: a DEDENT does).
        std::string blockClose() const
        {
            if (layout == "brace")
                return "}";
            if (layout == "indent")
                return "";
            return blockEnd.empty() ? ";" : blockEnd;
        }
    };

    struct XesyConfig
    {
        XesyMeta meta;
        std::map<std::string, std::string> keywords; // canonical -> custom
        std::unordered_map<std::string, int> keywordLines;
        std::map<std::string, std::string> operators; // canonical symbol -> custom spelling
        std::unordered_map<std::string, int> operatorLines;
        std::string pegRules;
        int pegStartLine = 1;
        std::string filePath;
        std::string contentHash; // SHA-256 of resolved config + inheritance chain
        std::vector<std::string> inheritanceChain;
    };

    struct GrammarDirective
    {
        bool found = false;
        std::string xesyPath; // empty if @grammar with no explicit path
        int lineIndex = -1;   // 0-based line index
        std::string strippedSource;
    };

    // ── Helpers ──────────────────────────────────────────────

    namespace detail
    {
        inline std::string trim(const std::string &s)
        {
            size_t b = s.find_first_not_of(" \t\r\n");
            if (b == std::string::npos)
                return "";
            size_t e = s.find_last_not_of(" \t\r\n");
            return s.substr(b, e - b + 1);
        }

        inline std::string stripQuotes(const std::string &s)
        {
            std::string t = trim(s);
            if (t.size() >= 2 &&
                ((t.front() == '"' && t.back() == '"') ||
                 (t.front() == '\'' && t.back() == '\'')))
            {
                return t.substr(1, t.size() - 2);
            }
            return t;
        }

        /// Split `key = value` where either side may be a quoted string that
        /// itself contains '=' (operator symbols). Returns false if malformed.
        inline bool splitQuotedPair(const std::string &line, std::string &key, std::string &val)
        {
            std::string t = trim(line);
            size_t eq = std::string::npos;
            if (!t.empty() && (t[0] == '"' || t[0] == '\''))
            {
                size_t close = t.find(t[0], 1);
                if (close == std::string::npos)
                    return false;
                key = t.substr(1, close - 1);
                eq = t.find('=', close + 1);
                if (eq == std::string::npos || !trim(t.substr(close + 1, eq - close - 1)).empty())
                    return false;
            }
            else
            {
                eq = t.find('=');
                if (eq == std::string::npos)
                    return false;
                key = trim(t.substr(0, eq));
            }
            val = stripQuotes(t.substr(eq + 1));
            return !key.empty();
        }

        inline std::string stripInlineComment(const std::string &s)
        {
            bool inDouble = false;
            bool inSingle = false;
            auto isUnescaped = [&](size_t idx) -> bool {
                size_t bs = 0;
                while (bs < idx && s[idx - 1 - bs] == '\\')
                    bs++;
                return (bs % 2) == 0;
            };
            for (size_t i = 0; i < s.size(); ++i)
            {
                char c = s[i];
                if (c == '"' && !inSingle && isUnescaped(i))
                    inDouble = !inDouble;
                else if (c == '\'' && !inDouble && isUnescaped(i))
                    inSingle = !inSingle;
                else if (c == '#' && !inDouble && !inSingle)
                    return s.substr(0, i);
            }
            return s;
        }
    } // namespace detail

    // ── Sectioned .xesy Parsing ──────────────────────────────

    /// Parse a single sectioned .xesy file (without resolving inheritance).
    /// Throws xell::ParseError on syntax errors or legacy JSON format.
    inline XesyConfig parseXesyContent(const std::string &content, const std::string &path = "<xesy>")
    {
        XesyConfig cfg;
        cfg.filePath = path;
        cfg.contentHash = xell::hash::sha256_string(content);

        std::string trimmedStart = detail::trim(content);
        if (!trimmedStart.empty() && trimmedStart.front() == '{')
        {
            throw xell::ParseError(
                "Legacy JSON .xesy format is no longer supported in '" + path +
                    "'. Use sectioned [Meta], [KeyWords], and [PEG] format.",
                1);
        }

        enum class Section
        {
            NONE,
            META,
            KEYWORDS,
            OPERATORS,
            PEG
        };

        Section currentSection = Section::NONE;
        std::ostringstream pegStream;
        bool pegStarted = false;

        std::istringstream iss(content);
        std::string line;
        int lineNum = 0;

        while (std::getline(iss, line))
        {
            lineNum++;
            if (!line.empty() && line.back() == '\r')
                line.pop_back();

            std::string t = detail::trim(line);

            // Check section headers
            if (t == "[Meta]" || t == "[meta]")
            {
                currentSection = Section::META;
                continue;
            }
            if (t == "[KeyWords]" || t == "[Keywords]" || t == "[keywords]")
            {
                currentSection = Section::KEYWORDS;
                continue;
            }
            if (t == "[Operators]" || t == "[operators]")
            {
                currentSection = Section::OPERATORS;
                continue;
            }
            if (t == "[PEG]" || t == "[peg]")
            {
                currentSection = Section::PEG;
                if (!pegStarted)
                {
                    cfg.pegStartLine = lineNum + 1;
                    pegStarted = true;
                }
                continue;
            }

            if (currentSection == Section::PEG)
            {
                pegStream << line << "\n";
                continue;
            }

            // Skip blank lines and comments in [Meta] / [KeyWords] / preamble
            std::string noComment = detail::trim(detail::stripInlineComment(t));
            if (noComment.empty())
                continue;

            if (currentSection == Section::NONE)
            {
                throw xell::ParseError(
                    "Unexpected content outside [Meta]/[KeyWords]/[Operators]/[PEG] sections in '" + path + "'",
                    lineNum);
            }

            if (currentSection == Section::OPERATORS)
            {
                // Keys are operator symbols and usually contain '=' themselves,
                // so both sides may be quoted: "==" = "equals".
                std::string key, val;
                if (!detail::splitQuotedPair(noComment, key, val))
                    throw xell::ParseError("Expected '\"op\" = \"spelling\"' in [Operators] in '" + path + "'", lineNum);
                if (!val.empty())
                {
                    if (val.find_first_of(" \t") != std::string::npos)
                        throw xell::ParseError("Operator spelling '" + val + "' must not contain whitespace in '" + path + "'", lineNum);
                    cfg.operators[key] = val;
                    cfg.operatorLines[key] = lineNum;
                }
                continue;
            }

            auto eqPos = noComment.find('=');
            if (eqPos == std::string::npos)
            {
                throw xell::ParseError(
                    "Expected 'key = value' in " + std::string(currentSection == Section::META ? "[Meta]" : "[KeyWords]") +
                        " in '" + path + "'",
                    lineNum);
            }

            std::string key = detail::trim(noComment.substr(0, eqPos));
            std::string val = detail::stripQuotes(noComment.substr(eqPos + 1));

            if (key.empty())
            {
                throw xell::ParseError("Empty key in '" + path + "'", lineNum);
            }

            if (currentSection == Section::META)
            {
                if (key == "dialect_name")
                    cfg.meta.dialectName = val;
                else if (key == "author")
                    cfg.meta.author = val;
                else if (key == "xell_version")
                    cfg.meta.xellVersion = val;
                else if (key == "inherits")
                {
                    cfg.meta.inherits = val.empty() ? "default" : val;
                    cfg.meta.hasInherits = true;
                }
                else if (key == "layout")
                {
                    if (val != "xell" && val != "brace" && val != "indent")
                    {
                        throw xell::ParseError(
                            "Invalid layout '" + val + "' in '" + path + "' (expected 'xell', 'brace', or 'indent')",
                            lineNum);
                    }
                    cfg.meta.layout = val;
                    cfg.meta.hasLayout = true;
                }
                else if (key == "version")
                {
                    cfg.meta.version = val;
                    cfg.meta.hasVersion = true;
                }
                else if (key == "block_start" || key == "block_end")
                {
                    if (val.empty() || val.find_first_of(" \t\r\n") != std::string::npos)
                        throw xell::ParseError("Invalid " + key + " '" + val + "' in '" + path +
                                                   "' (a block delimiter is one word or symbol, without spaces)",
                                               lineNum);
                    (key == "block_start" ? cfg.meta.blockStart : cfg.meta.blockEnd) = val;
                    cfg.meta.hasBlockDelims = true;
                    if (!cfg.meta.blockDelimLine)
                        cfg.meta.blockDelimLine = lineNum;
                }
            }
            else if (currentSection == Section::KEYWORDS)
            {
                if (!val.empty())
                {
                    cfg.keywords[key] = val;
                    cfg.keywordLines[key] = lineNum;
                }
            }
        }

        cfg.pegRules = pegStream.str();
        return cfg;
    }

    inline XesyConfig parseXesyFile(const std::string &path)
    {
        std::ifstream f(path);
        if (!f.is_open())
        {
            throw xell::ModuleError("Cannot open .xesy grammar file '" + path + "'", 1);
        }
        std::string content((std::istreambuf_iterator<char>(f)),
                            std::istreambuf_iterator<char>());
        return parseXesyContent(content, path);
    }

    // ── .xesy Path Resolution ────────────────────────────────

    inline std::string findXesyInDirectory(const std::string &filePath)
    {
        namespace fs = std::filesystem;
        fs::path dir = fs::path(filePath).parent_path();
        if (dir.empty())
            dir = ".";
        if (!fs::exists(dir) || !fs::is_directory(dir))
            return "";

        std::vector<std::string> found;
        for (const auto &entry : fs::directory_iterator(dir))
        {
            if (entry.is_regular_file() && entry.path().extension() == ".xesy")
                found.push_back(entry.path().string());
        }
        std::sort(found.begin(), found.end());
        return found.empty() ? "" : found.front();
    }

    inline std::string resolveXesyPath(const std::string &sourceFilePath,
                                       const std::string &explicitPath)
    {
        namespace fs = std::filesystem;
        if (!explicitPath.empty())
        {
            fs::path p(explicitPath);
            if (p.is_absolute())
                return p.string();
            fs::path baseDir = fs::path(sourceFilePath).parent_path();
            if (baseDir.empty())
                baseDir = ".";
            return (baseDir / p).string();
        }
        return findXesyInDirectory(sourceFilePath);
    }

    /// Resolve a .xesy file and its full `inherits` chain, detecting cycles
    /// and computing a deterministic combined SHA-256 hash.
    inline XesyConfig resolveXesyChain(const std::string &path)
    {
        namespace fs = std::filesystem;

        std::vector<XesyConfig> chain;
        std::unordered_set<std::string> visited;

        std::string currentPath = path;
        while (!currentPath.empty() && currentPath != "default" && currentPath != "none")
        {
            std::string canonical = fs::exists(currentPath)
                                        ? fs::canonical(currentPath).string()
                                        : currentPath;
            if (!visited.insert(canonical).second)
            {
                throw xell::ModuleError(
                    "Cyclic .xesy grammar inheritance detected at '" + currentPath + "'", 1);
            }

            XesyConfig cfg = parseXesyFile(currentPath);
            chain.push_back(cfg);

            const std::string &inh = cfg.meta.inherits;
            if (inh.empty() || inh == "default" || inh == "none")
            {
                currentPath = inh;
                break;
            }
            currentPath = resolveXesyPath(currentPath, inh);
            if (!fs::exists(currentPath))
            {
                throw xell::ModuleError(
                    "Inherited .xesy grammar '" + inh + "' not found (referenced from '" + cfg.filePath + "')",
                    1);
            }
        }

        // Merge from root parent down to child
        XesyConfig merged;
        if (chain.empty())
            return merged;

        merged.meta = chain.front().meta;
        merged.meta.inherits = currentPath; // "default" or "none"
        merged.filePath = chain.front().filePath;
        merged.pegStartLine = chain.front().pegStartLine;

        std::ostringstream combinedRules;
        std::ostringstream hashMaterial;

        // Inherit explicit layout / version from parent if child did not specify them
        for (auto it = chain.rbegin(); it != chain.rend(); ++it)
        {
            if (it->meta.hasLayout && !chain.front().meta.hasLayout)
            {
                merged.meta.layout = it->meta.layout;
                merged.meta.hasLayout = true;
            }
            if (it->meta.hasVersion && !chain.front().meta.hasVersion)
            {
                merged.meta.version = it->meta.version;
                merged.meta.hasVersion = true;
            }
            if (it->meta.hasBlockDelims && !chain.front().meta.hasBlockDelims)
            {
                merged.meta.blockStart = it->meta.blockStart;
                merged.meta.blockEnd = it->meta.blockEnd;
                merged.meta.blockDelimLine = it->meta.blockDelimLine;
                merged.meta.hasBlockDelims = true;
            }
            merged.inheritanceChain.push_back(it->filePath);
            for (const auto &[k, v] : it->keywords)
            {
                merged.keywords[k] = v;
                merged.keywordLines[k] = it->keywordLines.at(k);
            }
            for (const auto &[k, v] : it->operators)
            {
                merged.operators[k] = v;
                merged.operatorLines[k] = it->operatorLines.at(k);
            }
            if (!it->pegRules.empty())
            {
                combinedRules << "\n# --- from " << it->filePath << " ---\n"
                              << it->pegRules;
            }
            hashMaterial << it->contentHash << "|";
        }

        merged.pegRules = combinedRules.str();
        merged.contentHash = xell::hash::sha256_string(hashMaterial.str());
        return merged;
    }

    // ── @grammar Directive Parsing ───────────────────────────

    /// Scan the first 5 non-blank lines for `@grammar` or `@grammar "path.xesy"`.
    /// Replaces the @grammar line with a blank line in `strippedSource` so
    /// 1-based line numbers remain exact for diagnostics and source maps.
    inline GrammarDirective parseGrammarDirective(const std::string &source)
    {
        GrammarDirective result;
        std::istringstream stream(source);
        std::string line;
        std::vector<std::string> lines;
        int lineNum = 0;
        int nonBlankCount = 0;

        while (std::getline(stream, line))
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();

            if (!result.found && nonBlankCount < 5)
            {
                size_t start = line.find_first_not_of(" \t");
                if (start != std::string::npos)
                {
                    std::string trimmed = line.substr(start);
                    // Skip leading comments when counting non-blank lines
                    if (trimmed[0] != '#')
                    {
                        nonBlankCount++;
                        if (trimmed.rfind("@grammar", 0) == 0 &&
                            (trimmed.size() == 8 || trimmed[8] == ' ' || trimmed[8] == '\t' || trimmed[8] == '"' || trimmed[8] == '\''))
                        {
                            result.found = true;
                            result.lineIndex = lineNum;
                            std::string rest = detail::trim(trimmed.substr(8));
                            if (!rest.empty())
                            {
                                char q = rest.front();
                                if (q != '"' && q != '\'')
                                    throw xell::ParseError("@grammar path must be quoted", lineNum + 1);
                                auto q2 = rest.find(q, 1);
                                if (q2 == std::string::npos)
                                    throw xell::ParseError("Unterminated quote in @grammar directive", lineNum + 1);
                                std::string trailing = detail::trim(rest.substr(q2 + 1));
                                if (!trailing.empty() && trailing[0] != '#')
                                    throw xell::ParseError("Unexpected trailing tokens in @grammar directive", lineNum + 1);
                                result.xesyPath = rest.substr(1, q2 - 1);
                            }
                            lines.push_back(""); // preserve line numbering
                            lineNum++;
                            continue;
                        }
                    }
                }
            }
            lines.push_back(line);
            lineNum++;
        }

        if (result.found)
        {
            std::ostringstream out;
            for (size_t i = 0; i < lines.size(); ++i)
            {
                if (i > 0)
                    out << "\n";
                out << lines[i];
            }
            if (!source.empty() && source.back() == '\n')
                out << "\n";
            result.strippedSource = out.str();
        }
        else
        {
            result.strippedSource = source;
        }
        return result;
    }

} // namespace dialect
