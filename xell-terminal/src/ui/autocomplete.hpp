#pragma once

// =============================================================================
// autocomplete.hpp — Autocompletion popup for the Xell Terminal IDE
// =============================================================================
// Floating overlay that provides:
//   - Keyword completions (54 keywords from language_data.json)
//   - Builtin completions (372 builtins across 23 categories)
//   - User-defined symbol completions (from current buffer scan)
//   - Snippet completions
//   - Fuzzy matching with scoring
// =============================================================================

#include <string>
#include <vector>
#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <fstream>
#include <sstream>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <regex>
#include "../terminal/types.hpp"
#include "../theme/theme_loader.hpp"
#include "common/dialect_convert.hpp"
#include "snippet_engine.hpp"

namespace xterm
{

    // ─── Completion item ─────────────────────────────────────────────────

    enum class CompletionKind
    {
        Keyword,
        Builtin,
        Function,
        Variable,
        Class,
        Module,
        Snippet,
        Constant,
    };

    struct CompletionItem
    {
        std::string label;      // main text
        std::string detail;     // short description
        std::string signature;  // function signature
        std::string category;   // builtin category
        std::string insertText; // text to insert (may differ from label, e.g. snippet placeholders)
        CompletionKind kind = CompletionKind::Keyword;
        int score = 0; // fuzzy match score
    };

    // ─── Completion database ─────────────────────────────────────────────

    class CompletionDB
    {
    public:
        bool loadFromJSON(const std::string &path)
        {
            std::ifstream file(path);
            if (!file.is_open())
                return false;

            std::string content((std::istreambuf_iterator<char>(file)),
                                std::istreambuf_iterator<char>());

            parseLanguageData(content);
            loadBuiltinMembers(); // populate type members for -> access
            return !allItems_.empty();
        }

        /// Dynamically load canonical keywords, builtins, and operators directly
        /// from `xell --dump-lang-meta` (Single Source of Truth, zero hardcoding).
        bool loadFromXellBinary(const std::string &xellBin = "xell")
        {
            if (xellBin.empty())
                return false;
            std::string cmd = "\"" + xellBin + "\" --dump-lang-meta 2>/dev/null";
#ifdef _WIN32
            FILE *fp = _popen(cmd.c_str(), "r");
#else
            FILE *fp = popen(cmd.c_str(), "r");
#endif
            if (!fp)
                return false;

            std::string jsonOut;
            char buf[4096];
            while (fgets(buf, sizeof(buf), fp))
                jsonOut += buf;
#ifdef _WIN32
            int rc = _pclose(fp);
#else
            int rc = pclose(fp);
#endif
            if (rc != 0 || jsonOut.empty())
                return false;

            try
            {
                auto root = xell::json::parse(jsonOut);
                if (!root.isObject())
                    return false;

                if (root.has("keywords") && root["keywords"].isObject())
                {
                    for (const auto &kv : root["keywords"].asObject())
                    {
                        CompletionItem item;
                        item.label = kv.first;
                        item.kind = CompletionKind::Keyword;
                        item.detail = "keyword";
                        allItems_.push_back(std::move(item));
                    }
                }

                if (root.has("builtins") && root["builtins"].isObject())
                {
                    for (const auto &[modName, modVal] : root["builtins"].asObject())
                    {
                        if (!modVal.isObject() || !modVal.has("functions") || !modVal["functions"].isArray())
                            continue;
                        for (const auto &fnVal : modVal["functions"].asArray())
                        {
                            if (!fnVal.isString())
                                continue;
                            CompletionItem item;
                            item.label = fnVal.asString();
                            item.kind = CompletionKind::Builtin;
                            item.category = modName;
                            item.detail = modName + " builtin";
                            item.signature = item.label + "()";
                            allItems_.push_back(std::move(item));
                        }
                    }
                }

                if (root.has("operators") && root["operators"].isArray())
                {
                    for (const auto &opVal : root["operators"].asArray())
                    {
                        if (opVal.isString())
                            addOperatorItem(opVal.asString(), "operator");
                    }
                }

                loadBuiltinMembers();
                return !allItems_.empty();
            }
            catch (...)
            {
                return false;
            }
        }

        /// Detect @grammar in the active buffer and resolve its .xesy [KeyWords].
        void applyDialect(const std::vector<std::string> &lines,
                          const std::string &sourceFilePath = "")
        {
            std::ostringstream top;
            int nonBlank = 0;
            for (const auto &ln : lines)
            {
                top << ln << "\n";
                bool hasNonWs = false;
                for (char ch : ln)
                {
                    if (ch != ' ' && ch != '\t' && ch != '\r')
                    {
                        hasNonWs = true;
                        break;
                    }
                }
                if (hasNonWs && ++nonBlank >= 6)
                    break;
            }

            auto gd = dialect::parseGrammarDirective(top.str());
            std::string key = sourceFilePath + "|" + (gd.found ? gd.xesyPath : "");
            if (key == lastDialectKey_)
                return;

            lastDialectKey_ = key;
            dialectCanonToCustom_.clear();
            dialectCustomToCanon_.clear();

            if (!gd.found)
                return;

            try
            {
                std::string xesyPath = dialect::resolveXesyPath(sourceFilePath, gd.xesyPath);
                if (xesyPath.empty() || !std::filesystem::exists(xesyPath))
                    return;

                auto cfg = dialect::resolveXesyChain(xesyPath);
                for (const auto &[canon, custom] : cfg.keywords)
                {
                    if (!custom.empty())
                    {
                        dialectCanonToCustom_[canon] = custom;
                        dialectCustomToCanon_[custom] = canon;
                    }
                }
            }
            catch (...)
            {
            }
        }

        void addUserSymbol(const std::string &name, CompletionKind kind,
                           const std::string &detail = "")
        {
            // Don't add duplicates
            for (auto &item : userItems_)
                if (item.label == name)
                    return;

            CompletionItem item;
            item.label = name;
            item.kind = kind;
            item.detail = detail;
            userItems_.push_back(item);
        }

        void clearUserSymbols() { userItems_.clear(); }

        int userSymbolCount() const { return (int)userItems_.size(); }

        // Load snippet definitions as completion items
        void loadSnippets(const SnippetEngine &engine)
        {
            for (auto &sn : engine.snippets())
            {
                CompletionItem item;
                item.label = sn.prefix;
                item.kind = CompletionKind::Snippet;
                item.detail = "snippet";
                item.signature = sn.description;
                snippetItems_.push_back(item);
            }
        }

        // Scan a buffer for user-defined names (regex-based scan)
        void scanBuffer(const std::vector<std::string> &lines)
        {
            clearUserSymbols();
            std::unordered_set<std::string> seen;

            auto kwAlias = [&](const std::string &canon) -> std::string
            {
                auto it = dialectCanonToCustom_.find(canon);
                if (it != dialectCanonToCustom_.end() && !it->second.empty())
                    return it->second;
                return canon;
            };
            auto escRegex = [](const std::string &s) -> std::string
            {
                std::string out;
                for (char c : s)
                {
                    if (std::string("\\.^$|()[]{}*+?").find(c) != std::string::npos)
                        out += '\\';
                    out += c;
                }
                return out;
            };

            // Dynamic regex patterns (respect active @grammar [KeyWords])
            const std::regex fnPattern("^\\s*" + escRegex(kwAlias("fn")) + "\\s+([a-zA-Z_]\\w*)");
            const std::regex letBePattern("^\\s*(?:" + escRegex(kwAlias("let")) + "|" + escRegex(kwAlias("be")) + ")\\s+([a-zA-Z_]\\w*)");
            const std::regex classPattern("^\\s*(?:" + escRegex(kwAlias("class")) + "|" + escRegex(kwAlias("struct")) + ")\\s+([a-zA-Z_]\\w*)");
            const std::regex modulePattern("^\\s*" + escRegex(kwAlias("module")) + "\\s+([a-zA-Z_]\\w*)");
            const std::regex bringPattern("^\\s*" + escRegex(kwAlias("bring")) + "\\s+([a-zA-Z_]\\w*)");
            const std::regex forPattern("^\\s*" + escRegex(kwAlias("for")) + "\\s+([a-zA-Z_]\\w*)\\s+" + escRegex(kwAlias("in")) + "\\b");
            const std::regex catchPattern("^\\s*" + escRegex(kwAlias("catch")) + "\\s+([a-zA-Z_]\\w*)");
            // Variable assignment: name = value (but not ==, =>, or inside expressions)
            static const std::regex varPattern(R"(^\s*([a-zA-Z_]\w*)\s*=(?!=)(?!>))");
            // Lambda: name => body
            const std::regex lambdaPattern("^\\s*(?:" + escRegex(kwAlias("let")) + "|" + escRegex(kwAlias("be")) + ")?\\s*([a-zA-Z_]\\w*)\\s*=>\\s*");

            auto tryMatch = [&](const std::string &line, const std::regex &pat, CompletionKind kind)
            {
                std::smatch m;
                if (std::regex_search(line, m, pat) && m.size() > 1)
                {
                    std::string name = m[1].str();
                    if (!name.empty() && seen.find(name) == seen.end())
                    {
                        seen.insert(name);
                        addUserSymbol(name, kind);
                    }
                }
            };

            for (auto &line : lines)
            {
                tryMatch(line, fnPattern, CompletionKind::Function);
                tryMatch(line, letBePattern, CompletionKind::Variable);
                tryMatch(line, classPattern, CompletionKind::Class);
                tryMatch(line, modulePattern, CompletionKind::Module);
                tryMatch(line, bringPattern, CompletionKind::Module);
                tryMatch(line, forPattern, CompletionKind::Variable);
                tryMatch(line, catchPattern, CompletionKind::Variable);
                tryMatch(line, varPattern, CompletionKind::Variable);
                tryMatch(line, lambdaPattern, CompletionKind::Function);
            }
        }

        // ── Load symbols from --check-symbols JSON output ─────────────
        // Replaces scanBuffer with AST-derived symbols.
        // JSON format: [{"name":"x","kind":"function","detail":"fn x(a,b)","params":["a","b"]}, ...]
        void loadASTSymbols(const std::string &json)
        {
            clearUserSymbols();
            moduleMembers_.clear(); // clear old scoped members too
            if (json.empty() || json[0] != '[')
            {
                // Re-populate builtin members (they were cleared)
                loadBuiltinMembers();
                return;
            }

            // Lightweight JSON array-of-objects parser (no dependency)
            size_t pos = 1; // skip '['
            while (pos < json.size())
            {
                // Find next '{'
                pos = json.find('{', pos);
                if (pos == std::string::npos)
                    break;

                // Find matching '}' while respecting strings/escapes
                size_t end = findJsonObjectEnd(json, pos);
                if (end == std::string::npos)
                    break;

                std::string obj = json.substr(pos, end - pos + 1);
                pos = end + 1;

                // Extract fields with simple string search
                std::string name = extractJsonStr(obj, "name");
                std::string kind = extractJsonStr(obj, "kind");
                std::string detail = extractJsonStr(obj, "detail");
                std::string scope = extractJsonStr(obj, "scope");

                if (name.empty())
                    continue;

                // Skip parameters (method params etc.)
                if (kind == "parameter")
                    continue;

                CompletionKind ck = CompletionKind::Variable;
                if (kind == "function" || kind == "method")
                    ck = CompletionKind::Function;
                else if (kind == "class")
                    ck = CompletionKind::Class;
                else if (kind == "module")
                    ck = CompletionKind::Module;
                else if (kind == "import")
                    ck = CompletionKind::Module;
                else if (kind == "constant")
                    ck = CompletionKind::Constant;

                // If this symbol has a parent scope, it's a member — add to moduleMembers_
                if (!scope.empty())
                {
                    CompletionItem item;
                    item.label = name;
                    item.kind = ck;
                    item.detail = detail.empty() ? (scope + " member") : detail;
                    moduleMembers_[scope].push_back(item);
                }
                else
                {
                    // Top-level symbol — add to global user completions
                    addUserSymbol(name, ck, detail);
                }
            }

            // Re-populate builtin type members (string, list, map, etc.)
            loadBuiltinMembers();
        }

        bool isOperatorChar(char ch) const
        {
            return operatorChars_.count(ch) > 0;
        }

        // Fuzzy match: find completions matching prefix
        std::vector<CompletionItem> match(const std::string &prefix, int maxResults = 20) const
        {
            if (prefix.empty())
                return {};

            std::vector<CompletionItem> results;
            std::string lowerPrefix = toLower(prefix);

            auto score = [&](const CompletionItem &item) -> int
            {
                std::string lowerLabel = toLower(item.label);

                // Exact prefix match — highest score
                if (lowerLabel.substr(0, lowerPrefix.size()) == lowerPrefix)
                    return 1000 - (int)item.label.size(); // shorter = better

                // Fuzzy: all chars appear in order
                int pi = 0;
                int bonus = 0;
                for (int li = 0; li < (int)lowerLabel.size() && pi < (int)lowerPrefix.size(); li++)
                {
                    if (lowerLabel[li] == lowerPrefix[pi])
                    {
                        if (li == 0 || lowerLabel[li - 1] == '_')
                            bonus += 10; // word boundary match
                        pi++;
                    }
                }
                if (pi == (int)lowerPrefix.size())
                    return 500 + bonus - (int)item.label.size();

                return -1; // no match
            };

            // Score all items (projecting active @grammar [KeyWords] dynamically)
            for (auto &item : allItems_)
            {
                CompletionItem candidate = item;
                if (candidate.kind == CompletionKind::Keyword && !dialectCanonToCustom_.empty())
                {
                    auto it = dialectCanonToCustom_.find(candidate.label);
                    if (it != dialectCanonToCustom_.end() && !it->second.empty())
                    {
                        candidate.detail = "keyword (" + candidate.label + ")";
                        candidate.label = it->second;
                        candidate.insertText = it->second;
                    }
                }
                int s = score(candidate);
                if (s >= 0)
                {
                    candidate.score = s;
                    results.push_back(std::move(candidate));
                }
            }
            for (auto &item : userItems_)
            {
                int s = score(item);
                if (s >= 0)
                {
                    CompletionItem copy = item;
                    copy.score = s + 100; // user symbols get priority boost
                    results.push_back(copy);
                }
            }
            for (auto &item : snippetItems_)
            {
                int s = score(item);
                if (s >= 0)
                {
                    CompletionItem copy = item;
                    copy.score = s + 50; // snippets get moderate boost
                    results.push_back(copy);
                }
            }

            // Sort by score (highest first)
            std::sort(results.begin(), results.end(),
                      [](const CompletionItem &a, const CompletionItem &b)
                      { return a.score > b.score; });

            if ((int)results.size() > maxResults)
                results.resize(maxResults);

            return results;
        }

        // Match only members of a specific module (for -> access)
        std::vector<CompletionItem> matchModuleMembers(const std::string &moduleName,
                                                       const std::string &prefix,
                                                       int maxResults = 20) const
        {
            auto it = moduleMembers_.find(moduleName);
            if (it == moduleMembers_.end())
                return {};

            std::vector<CompletionItem> results;
            std::string lowerPrefix = toLower(prefix);

            for (auto &item : it->second)
            {
                std::string lowerLabel = toLower(item.label);
                int s = -1;
                if (prefix.empty())
                    s = 500 - (int)item.label.size(); // show all members
                else if (lowerLabel.substr(0, lowerPrefix.size()) == lowerPrefix)
                    s = 1000 - (int)item.label.size();
                else
                {
                    // Fuzzy match
                    int pi = 0;
                    for (int li = 0; li < (int)lowerLabel.size() && pi < (int)lowerPrefix.size(); li++)
                        if (lowerLabel[li] == lowerPrefix[pi])
                            pi++;
                    if (pi == (int)lowerPrefix.size())
                        s = 500 - (int)item.label.size();
                }
                if (s >= 0)
                {
                    CompletionItem copy = item;
                    copy.score = s + 200; // high priority for member access
                    results.push_back(copy);
                }
            }

            std::sort(results.begin(), results.end(),
                      [](const CompletionItem &a, const CompletionItem &b)
                      { return a.score > b.score; });
            if ((int)results.size() > maxResults)
                results.resize(maxResults);
            return results;
        }

        bool hasModuleMembers(const std::string &moduleName) const
        {
            if (moduleName == "__any__")
                return true; // __any__ always "has members" (combined fallback)
            return moduleMembers_.count(moduleName) > 0;
        }

        // Match members for __any__ (combined string+list+map+collection methods)
        // Also handles looking up a specific type key (__string__, __list__, etc.)
        // For __any__, deduplicates across all builtin type scopes
        std::vector<CompletionItem> matchAnyMembers(const std::string &prefix,
                                                    int maxResults = 25) const
        {
            std::vector<CompletionItem> combined;
            std::unordered_set<std::string> seen;

            // Gather from all builtin type scopes
            static const std::vector<std::string> builtinTypes = {
                "__string__", "__list__", "__map__", "__number__",
                "__bytes__", "__type__"};

            for (auto &typeKey : builtinTypes)
            {
                auto it = moduleMembers_.find(typeKey);
                if (it == moduleMembers_.end())
                    continue;
                for (auto &item : it->second)
                {
                    if (seen.insert(item.label).second)
                        combined.push_back(item);
                }
            }

            // Now fuzzy-match from combined
            std::vector<CompletionItem> results;
            std::string lowerPrefix = toLower(prefix);

            for (auto &item : combined)
            {
                std::string lowerLabel = toLower(item.label);
                int s = -1;
                if (prefix.empty())
                    s = 500 - (int)item.label.size();
                else if (lowerLabel.substr(0, lowerPrefix.size()) == lowerPrefix)
                    s = 1000 - (int)item.label.size();
                else
                {
                    int pi = 0;
                    for (int li = 0; li < (int)lowerLabel.size() && pi < (int)lowerPrefix.size(); li++)
                        if (lowerLabel[li] == lowerPrefix[pi])
                            pi++;
                    if (pi == (int)lowerPrefix.size())
                        s = 500 - (int)item.label.size();
                }
                if (s >= 0)
                {
                    CompletionItem copy = item;
                    copy.score = s + 150; // slightly lower than exact module members
                    results.push_back(copy);
                }
            }

            std::sort(results.begin(), results.end(),
                      [](const CompletionItem &a, const CompletionItem &b)
                      { return a.score > b.score; });
            if ((int)results.size() > maxResults)
                results.resize(maxResults);
            return results;
        }

    private:
        std::vector<CompletionItem> allItems_;
        std::unordered_map<std::string, std::string> dialectCanonToCustom_;
        std::unordered_map<std::string, std::string> dialectCustomToCanon_;
        std::string lastDialectKey_;
        std::vector<CompletionItem> userItems_;
        std::vector<CompletionItem> snippetItems_;
        std::unordered_map<std::string, std::vector<CompletionItem>> moduleMembers_;
        std::unordered_set<char> operatorChars_;

        static std::string toLower(const std::string &s)
        {
            std::string result = s;
            for (auto &c : result)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return result;
        }

        // Extract a string value from a JSON object substring: "key":"value"
        static std::string extractJsonStr(const std::string &obj, const std::string &key)
        {
            std::string needle = "\"" + key + "\"";
            size_t pos = obj.find(needle);
            if (pos == std::string::npos)
                return "";
            pos = obj.find(':', pos + needle.size());
            if (pos == std::string::npos)
                return "";
            pos = obj.find('"', pos + 1);
            if (pos == std::string::npos)
                return "";
            size_t end = obj.find('"', pos + 1);
            if (end == std::string::npos)
                return "";
            return obj.substr(pos + 1, end - pos - 1);
        }

        // Minimal JSON parser for language_data.json
        void parseLanguageData(const std::string &json)
        {
            // Parse keywords
            size_t kwPos = json.find("\"keywords\"");
            if (kwPos != std::string::npos)
            {
                size_t arrStart = json.find('[', kwPos);
                if (arrStart != std::string::npos)
                    parseKeywordArray(json, arrStart);
            }

            // Parse builtins
            size_t biPos = json.find("\"builtins\"");
            if (biPos != std::string::npos)
            {
                size_t arrStart = json.find('[', biPos);
                if (arrStart != std::string::npos)
                    parseBuiltinArray(json, arrStart);
            }

            // Parse operators
            size_t opPos = json.find("\"operators\"");
            if (opPos != std::string::npos)
            {
                size_t arrStart = json.find('[', opPos);
                if (arrStart != std::string::npos)
                    parseOperatorArray(json, arrStart);
            }

            // Parse debug decorators
            size_t ddPos = json.find("\"debugDecorators\"");
            if (ddPos != std::string::npos)
            {
                size_t arrStart = json.find('[', ddPos);
                if (arrStart != std::string::npos)
                    parseDecoratorArray(json, arrStart);
            }

            // Backwards compatibility: older language_data.json may not ship operators yet.
            if (operatorChars_.empty())
            {
                const char *fallbackOps[] = {
                    "$", "->", "=>", "=", "==", "!=", "<", ">", "<=", ">=",
                    "+", "-", "*", "/", "%", "**", "++", "--",
                    "|>", "&&", "||", "&", "|", "^", "~", "@"};
                for (auto op : fallbackOps)
                    addOperatorItem(op, "operator");
            }
        }

        void parseKeywordArray(const std::string &json, size_t pos)
        {
            // Find each {"name":"..."} object
            while (pos < json.size())
            {
                size_t namePos = json.find("\"name\"", pos);
                if (namePos == std::string::npos)
                    break;

                // Check if we've left the keywords array
                size_t arrEnd = json.find(']', pos);
                if (arrEnd != std::string::npos && namePos > arrEnd)
                    break;

                std::string name = extractString(json, namePos);
                if (name.empty())
                {
                    pos = namePos + 6;
                    continue;
                }

                CompletionItem item;
                item.label = name;
                item.kind = CompletionKind::Keyword;

                // Try to extract detail
                size_t detailPos = json.find("\"detail\"", namePos);
                if (detailPos != std::string::npos && detailPos < namePos + 500)
                    item.detail = extractString(json, detailPos);

                // Try to extract hover.sig
                size_t sigPos = json.find("\"sig\"", namePos);
                if (sigPos != std::string::npos && sigPos < namePos + 500)
                    item.signature = extractString(json, sigPos);

                allItems_.push_back(item);
                pos = namePos + name.size() + 8;
            }
        }

        void parseBuiltinArray(const std::string &json, size_t pos)
        {
            while (pos < json.size())
            {
                size_t namePos = json.find("\"name\"", pos);
                if (namePos == std::string::npos)
                    break;

                // Check if we've left the builtins array
                size_t arrEnd = json.find(']', pos);
                if (arrEnd != std::string::npos && namePos > arrEnd)
                    break;

                std::string name = extractString(json, namePos);
                if (name.empty())
                {
                    pos = namePos + 6;
                    continue;
                }

                CompletionItem item;
                item.label = name;
                item.kind = CompletionKind::Builtin;

                // Category
                size_t catPos = json.find("\"category\"", namePos);
                if (catPos != std::string::npos && catPos < namePos + 300)
                    item.category = extractString(json, catPos);

                item.detail = item.category.empty() ? "builtin" : item.category + " builtin";

                // Try hover.sig
                size_t sigPos = json.find("\"sig\"", namePos);
                if (sigPos != std::string::npos && sigPos < namePos + 500)
                    item.signature = extractString(json, sigPos);

                allItems_.push_back(item);
                pos = namePos + name.size() + 8;
            }
        }

        void parseDecoratorArray(const std::string &json, size_t pos)
        {
            // Parse debug decorator completions: [{"name":"@debug on","detail":"...","insertText":"..."}, ...]
            while (pos < json.size())
            {
                size_t namePos = json.find("\"name\"", pos);
                if (namePos == std::string::npos)
                    break;

                // Check if we've left the array
                size_t arrEnd = json.find(']', pos);
                if (arrEnd != std::string::npos && namePos > arrEnd)
                    break;

                std::string name = extractString(json, namePos);
                if (name.empty())
                {
                    pos = namePos + 6;
                    continue;
                }

                CompletionItem item;
                item.label = name;
                item.kind = CompletionKind::Keyword;

                // Extract detail
                size_t detailPos = json.find("\"detail\"", namePos);
                if (detailPos != std::string::npos && detailPos < namePos + 500)
                    item.detail = extractString(json, detailPos);

                // Extract insertText for snippet expansion
                size_t insPos = json.find("\"insertText\"", namePos);
                if (insPos != std::string::npos && insPos < namePos + 500)
                    item.insertText = extractString(json, insPos);

                allItems_.push_back(item);
                pos = namePos + name.size() + 8;
            }
        }

        void parseOperatorArray(const std::string &json, size_t pos)
        {
            while (pos < json.size())
            {
                size_t symbolPos = json.find("\"symbol\"", pos);
                if (symbolPos == std::string::npos)
                    break;

                // Check if we've left the operators array
                size_t arrEnd = json.find(']', pos);
                if (arrEnd != std::string::npos && symbolPos > arrEnd)
                    break;

                std::string symbol = extractString(json, symbolPos);
                if (symbol.empty())
                {
                    pos = symbolPos + 8;
                    continue;
                }

                std::string detail = "operator";
                size_t detailPos = json.find("\"detail\"", symbolPos);
                if (detailPos != std::string::npos && detailPos < symbolPos + 300)
                {
                    std::string parsedDetail = extractString(json, detailPos);
                    if (!parsedDetail.empty())
                        detail = parsedDetail;
                }

                addOperatorItem(symbol, detail);
                pos = symbolPos + symbol.size() + 10;
            }
        }

        void addOperatorItem(const std::string &symbol, const std::string &detail)
        {
            if (symbol.empty())
                return;

            // Track chars used by operators to help prefix extraction logic.
            for (char ch : symbol)
            {
                if (!std::isalnum(static_cast<unsigned char>(ch)) && !std::isspace(static_cast<unsigned char>(ch)))
                    operatorChars_.insert(ch);
            }

            for (const auto &item : allItems_)
                if (item.label == symbol && item.detail == detail)
                    return;

            CompletionItem item;
            item.label = symbol;
            item.kind = CompletionKind::Keyword;
            item.detail = detail;
            item.insertText = symbol;
            allItems_.push_back(item);
        }

        static size_t findJsonObjectEnd(const std::string &json, size_t start)
        {
            if (start >= json.size() || json[start] != '{')
                return std::string::npos;

            int depth = 0;
            bool inString = false;
            bool escaped = false;

            for (size_t i = start; i < json.size(); i++)
            {
                char ch = json[i];

                if (escaped)
                {
                    escaped = false;
                    continue;
                }
                if (ch == '\\')
                {
                    escaped = true;
                    continue;
                }
                if (ch == '"')
                {
                    inString = !inString;
                    continue;
                }
                if (inString)
                    continue;

                if (ch == '{')
                    depth++;
                else if (ch == '}')
                {
                    depth--;
                    if (depth == 0)
                        return i;
                }
            }

            return std::string::npos;
        }

        // Populate moduleMembers_ with builtin type members for -> access.
        // Maps language_data.json categories to special scope keys:
        //   "string"     → "__string__"
        //   "list"       → "__list__"  (also gets "collection" entries)
        //   "map"        → "__map__"   (also gets "collection" entries)
        //   "collection" → shared by __list__, __map__
        //   "regex"      → "__string__" (regex methods on strings)
        //   "bytes"      → "__bytes__"
        // This allows -> on string literals, list literals, etc.
        void loadBuiltinMembers()
        {
            // Category → builtin type scope keys
            // Some categories map to multiple types (collection → list, map)
            static const std::unordered_map<std::string, std::vector<std::string>> categoryToTypes = {
                {"string", {"__string__"}},
                {"regex", {"__string__"}},
                {"textproc", {"__string__"}},
                {"list", {"__list__"}},
                {"collection", {"__list__", "__map__"}},
                {"map", {"__map__"}},
                {"math", {"__number__"}},
                {"bytes", {"__bytes__"}},
                {"io", {"__io__"}},
                {"fs", {"__fs__"}},
                {"json", {"__json__"}},
                {"datetime", {"__datetime__"}},
                {"type", {"__type__"}},
                {"hash", {"__hash__"}},
            };

            for (auto &item : allItems_)
            {
                if (item.kind != CompletionKind::Builtin || item.category.empty())
                    continue;

                auto it = categoryToTypes.find(item.category);
                if (it == categoryToTypes.end())
                    continue;

                for (auto &typeKey : it->second)
                {
                    CompletionItem member;
                    member.label = item.label;
                    member.kind = CompletionKind::Function; // builtins are callable
                    member.detail = item.category + " method";
                    member.signature = item.signature;
                    moduleMembers_[typeKey].push_back(member);
                }
            }
        }

        std::string extractString(const std::string &json, size_t keyPos) const
        {
            // Find the colon after the key
            size_t colon = json.find(':', keyPos);
            if (colon == std::string::npos)
                return "";

            // Find opening quote
            size_t start = json.find('"', colon + 1);
            if (start == std::string::npos)
                return "";
            start++;

            // Find closing quote (handle escapes)
            std::string result;
            for (size_t i = start; i < json.size(); i++)
            {
                if (json[i] == '\\' && i + 1 < json.size())
                {
                    result += json[i + 1];
                    i++;
                }
                else if (json[i] == '"')
                {
                    break;
                }
                else
                {
                    result += json[i];
                }
            }
            return result;
        }
    };

    // ─── Autocomplete popup (visual component) ──────────────────────────

    class AutocompletePopup
    {
    public:
        AutocompletePopup(const ThemeData &theme) : theme_(theme)
        {
            loadColors();
        }

        // Show the popup at a screen position with these completions
        void show(int screenRow, int screenCol, const std::string &prefix,
                  CompletionDB &db)
        {
            prefix_ = prefix;
            items_ = db.match(prefix);
            if (items_.empty())
            {
                visible_ = false;
                return;
            }
            visible_ = true;
            selectedIdx_ = 0;
            scrollOffset_ = 0;
            anchorRow_ = screenRow;
            anchorCol_ = screenCol;
        }

        // Show the popup with pre-built items (for module member access)
        void showItems(int screenRow, int screenCol, const std::string &prefix,
                       const std::vector<CompletionItem> &items)
        {
            prefix_ = prefix;
            items_ = items;
            if (items_.empty())
            {
                visible_ = false;
                return;
            }
            visible_ = true;
            selectedIdx_ = 0;
            scrollOffset_ = 0;
            anchorRow_ = screenRow;
            anchorCol_ = screenCol;
        }

        void hide()
        {
            visible_ = false;
            items_.clear();
            scrollOffset_ = 0;
        }

        bool isVisible() const { return visible_; }

        // Update filter (as user types more)
        void updateFilter(const std::string &prefix, CompletionDB &db)
        {
            if (!visible_)
                return;
            prefix_ = prefix;
            items_ = db.match(prefix);
            clampSelectionAndScroll();
        }

        // Update filter with pre-built items (for module member access)
        void updateFilterItems(const std::string &prefix,
                               const std::vector<CompletionItem> &items)
        {
            if (!visible_)
                return;
            prefix_ = prefix;
            items_ = items;
            clampSelectionAndScroll();
        }

        // Navigation
        void moveUp()
        {
            if (selectedIdx_ > 0)
            {
                selectedIdx_--;
                // Scroll up if selection is above visible window
                if (selectedIdx_ < scrollOffset_)
                    scrollOffset_ = selectedIdx_;
            }
        }

        void moveDown()
        {
            if (selectedIdx_ < (int)items_.size() - 1)
            {
                selectedIdx_++;
                // Scroll down if selection is below visible window
                int maxVisible = std::min((int)items_.size(), maxVisibleItems_);
                if (selectedIdx_ >= scrollOffset_ + maxVisible)
                    scrollOffset_ = selectedIdx_ - maxVisible + 1;
            }
        }

        // Accept the selected item
        const CompletionItem *accept() const
        {
            if (!visible_ || items_.empty())
                return nullptr;
            return &items_[selectedIdx_];
        }

        // Render the popup as an overlay (cells to blit on top of screen)
        struct PopupRender
        {
            std::vector<std::vector<Cell>> cells;
            int x, y, w, h;
        };

        void applyUITheme(const UITheme &t)
        {
            popupBg_ = t.surfaces.elevatedBg.withAlpha(255);
            popupFg_ = t.text.primary;
            selectedBg_ = t.controls.itemSelected.withAlpha(255);
            selectedFg_ = t.text.primary;
        }

        PopupRender render() const
        {
            PopupRender out;
            if (!visible_ || items_.empty())
                return out;

            int maxVisible = std::min((int)items_.size(), maxVisibleItems_);
            int labelWidth = 0;
            int detailWidth = 0;

            for (auto &item : items_)
            {
                labelWidth = std::max(labelWidth, (int)item.label.size());
                detailWidth = std::max(detailWidth, (int)item.detail.size());
            }

            int iconW = 2;
            int padding = 2;
            int totalWidth = iconW + labelWidth + padding + detailWidth + padding;
            totalWidth = std::min(totalWidth, 60);
            totalWidth = std::max(totalWidth, 20);

            out.w = totalWidth;
            out.h = maxVisible;
            out.x = anchorCol_;
            out.y = anchorRow_ + 1; // below cursor

            out.cells.resize(maxVisible);
            for (int i = 0; i < maxVisible; i++)
            {
                int itemIdx = i + scrollOffset_;
                if (itemIdx >= (int)items_.size())
                    break;

                out.cells[i].resize(totalWidth);
                bool selected = (itemIdx == selectedIdx_);
                Color bg = selected ? selectedBg_ : popupBg_;
                Color fg = selected ? selectedFg_ : popupFg_;

                for (auto &c : out.cells[i])
                {
                    c.ch = U' ';
                    c.bg = bg;
                    c.fg = fg;
                    c.dirty = true;
                }

                auto &item = items_[itemIdx];

                // Kind icon
                char icon = kindIcon(item.kind);
                out.cells[i][0].ch = static_cast<char32_t>(static_cast<unsigned char>(icon));
                out.cells[i][0].fg = kindColor(item.kind);
                out.cells[i][0].bold = true;

                // Label
                {
                    size_t si = 0;
                    int j = 0;
                    while (si < item.label.size() && j + iconW < totalWidth)
                    {
                        out.cells[i][iconW + j].ch = utf8Decode(item.label, si);
                        out.cells[i][iconW + j].fg = fg;
                        out.cells[i][iconW + j].bold = selected;
                        j++;
                    }
                }

                // Detail (right-aligned, dimmer)
                int detailStart = totalWidth - (int)item.detail.size() - 1;
                if (detailStart > iconW + labelWidth + 1)
                {
                    Color dimFg = {128, 128, 128};
                    size_t si = 0;
                    int j = 0;
                    while (si < item.detail.size() && detailStart + j < totalWidth)
                    {
                        out.cells[i][detailStart + j].ch = utf8Decode(item.detail, si);
                        out.cells[i][detailStart + j].fg = dimFg;
                        j++;
                    }
                }
            }

            // Draw scrollbar indicator on right edge if there are more items than visible
            int totalItems = (int)items_.size();
            if (totalItems > maxVisible && totalWidth > 1)
            {
                // Calculate scrollbar thumb position and size
                int thumbSize = std::max(1, maxVisible * maxVisible / totalItems);
                int maxScroll = totalItems - maxVisible; // maximum scrollOffset_
                int trackRange = maxVisible - thumbSize; // range the thumb can travel
                int thumbPos = 0;
                if (maxScroll > 0)
                    thumbPos = scrollOffset_ * trackRange / maxScroll;
                thumbPos = std::clamp(thumbPos, 0, trackRange);

                Color scrollTrack = {60, 60, 60};
                Color scrollThumb = {120, 120, 120};

                int lastCol = totalWidth - 1;
                for (int i = 0; i < maxVisible; i++)
                {
                    if (i < (int)out.cells.size() && lastCol < (int)out.cells[i].size())
                    {
                        bool isThumb = (i >= thumbPos && i < thumbPos + thumbSize);
                        out.cells[i][lastCol].ch = isThumb ? U'█' : U'░';
                        out.cells[i][lastCol].fg = isThumb ? scrollThumb : scrollTrack;
                    }
                }
            }

            return out;
        }

    private:
        const ThemeData &theme_;
        std::vector<CompletionItem> items_;
        std::string prefix_;
        int selectedIdx_ = 0;
        int scrollOffset_ = 0; // first visible item index for scrolling

        void clampSelectionAndScroll()
        {
            if (items_.empty())
            {
                hide();
                return;
            }
            selectedIdx_ = std::clamp(selectedIdx_, 0, (int)items_.size() - 1);
            int maxScroll = std::max(0, (int)items_.size() - maxVisibleItems_);
            scrollOffset_ = std::clamp(scrollOffset_, 0, maxScroll);
            if (selectedIdx_ < scrollOffset_)
                scrollOffset_ = selectedIdx_;
            else if (selectedIdx_ >= scrollOffset_ + maxVisibleItems_)
                scrollOffset_ = selectedIdx_ - maxVisibleItems_ + 1;
            scrollOffset_ = std::clamp(scrollOffset_, 0, maxScroll);
        }
        int anchorRow_ = 0;
        int anchorCol_ = 0;
        bool visible_ = false;
        int maxVisibleItems_ = 12;

        Color popupBg_ = {38, 38, 38};
        Color popupFg_ = {204, 204, 204};
        Color selectedBg_ = {4, 57, 94};
        Color selectedFg_ = {255, 255, 255};

        void loadColors()
        {
            popupBg_ = getUIColor(theme_, "popup_bg", popupBg_);
            popupFg_ = getUIColor(theme_, "popup_fg", popupFg_);
            selectedBg_ = getUIColor(theme_, "popup_selected_bg", selectedBg_);
            selectedFg_ = getUIColor(theme_, "popup_selected_fg", selectedFg_);
        }

        static char kindIcon(CompletionKind kind)
        {
            switch (kind)
            {
            case CompletionKind::Keyword:
                return 'K';
            case CompletionKind::Builtin:
                return 'B';
            case CompletionKind::Function:
                return 'F';
            case CompletionKind::Variable:
                return 'V';
            case CompletionKind::Class:
                return 'C';
            case CompletionKind::Module:
                return 'M';
            case CompletionKind::Snippet:
                return 'S';
            case CompletionKind::Constant:
                return '#';
            }
            return '?';
        }

        Color kindColor(CompletionKind kind) const
        {
            switch (kind)
            {
            case CompletionKind::Keyword:
                return {198, 120, 221}; // purple
            case CompletionKind::Builtin:
                return {86, 182, 194}; // cyan
            case CompletionKind::Function:
                return {97, 175, 239}; // blue
            case CompletionKind::Variable:
                return {224, 108, 117}; // red
            case CompletionKind::Class:
                return {229, 192, 123}; // yellow
            case CompletionKind::Module:
                return {152, 195, 121}; // green
            case CompletionKind::Snippet:
                return {209, 154, 102}; // orange
            case CompletionKind::Constant:
                return {209, 154, 102}; // orange
            }
            return popupFg_;
        }
    };

} // namespace xterm
