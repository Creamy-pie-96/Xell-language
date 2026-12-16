#pragma once

// =============================================================================
// DialectConverter — source-to-source conversion between two .xesy dialects
// =============================================================================
// Works on the parse tree of the SOURCE dialect and rewrites the original text
// in place, so comments, blank lines, strings and relative indentation are kept
// byte for byte. Three kinds of edits are produced:
//
//   1. keywords    KW_* leaves  -> the target dialect's [KeyWords] spelling
//   2. operators   OP_* leaves  -> the target dialect's [Operators] spelling
//   3. block layout (only when the layouts differ): openers / closers of every
//      BlockStart .. BlockEnd pair are translated between
//        xell   `: ... ;`   (if/elif/else and try/catch/finally share one `;`)
//        brace  `{ ... }`   (every branch closes)
//        indent `:` + deeper indentation (closers are implicit)
//      Closers are replaced, inserted (on their own line, at the header's
//      indentation) or deleted. One-line blocks are split onto separate lines
//      when the target is the indent layout.
//
// The engine (XellPegEngine::convertDialect) re-parses the result with the
// target dialect and checks that the token stream is unchanged.
// =============================================================================

#include "../PEG/peglib.h"
#include "../common/dialect_convert.hpp"
#include "../lib/errors/error.hpp"
#include "default_grammar.hpp"
#include "literal_decoder.hpp"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace xell
{
    namespace peg_frontend
    {

        class DialectConverter
        {
        public:
            /// Parses an interpolated expression (f-string `{...}`, shell `@{...}`)
            /// with the dialect's grammar; returns nullptr when it does not parse.
            using SubParse = std::function<std::shared_ptr<peg::Ast>(const std::string &)>;

            /// `prepared` is the text the tree was parsed from (indent layout:
            /// with INDENT/DEDENT markers), `colAdjustments` the per-line marker
            /// byte counts from the layout pass (empty for other layouts).
            static std::string convert(const std::string &source,
                                       const std::string &prepared,
                                       const std::vector<int> &colAdjustments,
                                       const std::shared_ptr<peg::Ast> &tree,
                                       const dialect::XesyConfig &from,
                                       const dialect::XesyConfig &to,
                                       const SubParse &fromSub = nullptr)
            {
                refuseBlockRuleOverrides(from, "from");
                refuseBlockRuleOverrides(to, "to");
                DialectConverter c(source, prepared, colAdjustments, from, to);
                c.fromSub_ = fromSub;
                c.collectWords(tree, std::string::npos);
                if (c.fromLayout_ != c.toLayout_ || c.fromOpen_ != c.toOpen_ || c.fromClose_ != c.toClose_)
                {
                    c.collectBlocks(tree, nullptr);
                    c.layoutEdits();
                }
                return c.apply();
            }

            /// Canonical token stream of a parse tree: keywords and operators by
            /// canonical name, every other token leaf by text. Used to check that
            /// a conversion changed spelling and layout only.
            static std::vector<std::string> canonicalTokens(const std::shared_ptr<peg::Ast> &tree,
                                                            const SubParse &sub = nullptr)
            {
                std::vector<std::string> out;
                // A block whose only content is a bare `none` counts as empty: the
                // indent layout writes an empty block that way.
                auto skipped = [](const peg::Ast &k)
                {
                    const std::string &r = k.original_name;
                    return r == "_" || r == "HS" || r == "BlockStart" || r == "BlockEnd" || r == "StmtTerm" ||
                           r == "LineComment" || r == "BlockComment";
                };
                std::function<bool(const peg::Ast &)> onlyNone = [&](const peg::Ast &k) -> bool
                {
                    if (k.original_name == "KW_NONE")
                        return true;
                    if (k.is_token)
                        return false;
                    const peg::Ast *only = nullptr;
                    for (const auto &c : k.nodes)
                    {
                        if (!c || skipped(*c))
                            continue;
                        if (only)
                            return false;
                        only = c.get();
                    }
                    return only && onlyNone(*only);
                };
                auto isNonePlaceholder = [&](const peg::Ast &k)
                {
                    const std::string &r = k.original_name;
                    return (r == "Statement" || r == "ClassMember" || r == "slot_none_member") && onlyNone(k);
                };
                const auto kw = ruleToKeyword();
                const auto &ops = operatorCanonicalByRule();
                std::function<void(const std::shared_ptr<peg::Ast> &)> walk = [&](const std::shared_ptr<peg::Ast> &n)
                {
                    if (!n)
                        return;
                    const std::string &r = n->original_name;
                    if (r == "_" || r == "HS" || r == "BlockStart" || r == "BlockEnd" || r == "StmtTerm" ||
                        r == "LineComment" || r == "BlockComment")
                        return;
                    if (auto it = kw.find(r); it != kw.end())
                    {
                        out.push_back("kw:" + it->second);
                        return;
                    }
                    if (auto it = ops.find(r); it != ops.end())
                    {
                        out.push_back("op:" + it->second);
                        return;
                    }
                    if (n->is_token)
                    {
                        std::string t(n->token);
                        while (!t.empty() && std::isspace(static_cast<unsigned char>(t.back())))
                            t.pop_back();
                        auto ranges = interpolations(*n, t);
                        if (ranges.empty() || !sub)
                        {
                            if (!t.empty())
                                out.push_back(t);
                            return;
                        }
                        // Literal text verbatim, interpolated code canonically.
                        size_t pos = 0;
                        for (const auto &[s, e] : ranges)
                        {
                            out.push_back("text:" + t.substr(pos, s - pos));
                            auto subTree = sub(t.substr(s, e - s));
                            if (!subTree)
                                out.push_back("code:" + t.substr(s, e - s));
                            else
                                for (auto &tok : canonicalTokens(subTree, sub))
                                    out.push_back(std::move(tok));
                            pos = e;
                        }
                        out.push_back("text:" + t.substr(pos));
                        return;
                    }
                    const peg::Ast *only = nullptr;
                    size_t significant = 0;
                    for (const auto &ch : n->nodes)
                        if (ch && !skipped(*ch))
                        {
                            ++significant;
                            only = ch.get();
                        }
                    if (significant == 1 && isNonePlaceholder(*only))
                        return;
                    for (const auto &ch : n->nodes)
                        walk(ch);
                };
                walk(tree);
                return out;
            }

            /// Rules whose shape decides where blocks open and close; a dialect
            /// that redefines one in [PEG] has delimiters the converter cannot
            /// know, so conversion into or out of it is refused.
            static void refuseBlockRuleOverrides(const dialect::XesyConfig &cfg, const char *direction)
            {
                if (cfg.pegRules.empty())
                    return;
                std::istringstream in(cfg.pegRules);
                std::string line, rule;
                auto isWordChar = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
                auto mentionsBlock = [&](const std::string &text)
                {
                    for (const char *w : {"BlockStart", "BlockEnd"})
                        for (size_t p = text.find(w); p != std::string::npos; p = text.find(w, p + 1))
                        {
                            size_t e = p + std::strlen(w);
                            if ((p == 0 || !isWordChar(text[p - 1])) && (e >= text.size() || !isWordChar(text[e])))
                                return true;
                        }
                    return false;
                };
                while (std::getline(in, line))
                {
                    size_t i = line.find_first_not_of(" \t");
                    if (i == std::string::npos || line[i] == '#')
                        continue;
                    size_t arrow = line.find("<-");
                    if (arrow != std::string::npos)
                    {
                        std::string head = line.substr(0, arrow);
                        head.erase(0, head.find_first_not_of(" \t"));
                        head.erase(head.find_last_not_of(" \t") + 1);
                        if (!head.empty() && std::all_of(head.begin(), head.end(), isWordChar))
                            rule = head;
                    }
                    if (!rule.empty() && (rule == "BlockStart" || rule == "BlockEnd" || mentionsBlock(line)))
                        throw ParseError(std::string("Cannot convert ") + direction + " dialect '" +
                                             (cfg.meta.dialectName.empty() ? cfg.filePath : cfg.meta.dialectName) +
                                             "': its [PEG] section redefines block rule '" + rule +
                                             "'. Conversion needs the block delimiters from [Meta] "
                                             "(layout, or block_start / block_end)",
                                         1);
                }
            }

            /// Expression ranges [start, end) inside the token text `t` of an
            /// f-string (`{expr}` / `{expr:spec}`, not `{{`) or a shell block
            /// (`@{expr}`); empty for every other token.
            static std::vector<std::pair<size_t, size_t>> interpolations(const peg::Ast &n, const std::string &t)
            {
                std::vector<std::pair<size_t, size_t>> out;
                const bool fstr = n.original_name == "FStringExpr";
                const bool shell = n.original_name == "slot_body" && !t.empty() && t.front() == '{';
                if (!fstr && !shell)
                    return out;
                // Matching '}' for a '{' at i (strings and nesting skipped).
                auto closeOf = [&](size_t i) -> size_t
                {
                    int depth = 0;
                    char q = 0;
                    for (size_t j = i; j < t.size(); ++j)
                    {
                        char c = t[j];
                        if (q)
                        {
                            if (c == '\\')
                                ++j;
                            else if (c == q)
                                q = 0;
                            continue;
                        }
                        if (c == '"' || c == '\'')
                            q = c;
                        else if (c == '{')
                            ++depth;
                        else if (c == '}' && --depth == 0)
                            return j;
                    }
                    return std::string::npos;
                };
                if (fstr)
                {
                    // The token is the quoted body: skip the opening quote(s).
                    size_t q = t.compare(0, 3, "\"\"\"") == 0 ? 3 : 1;
                    for (size_t i = q; i + q < t.size(); ++i)
                    {
                        if (t[i] == '\\')
                        {
                            ++i;
                            continue;
                        }
                        if ((t[i] == '{' || t[i] == '}') && i + 1 < t.size() && t[i + 1] == t[i])
                        {
                            ++i;
                            continue;
                        }
                        if (t[i] != '{')
                            continue;
                        size_t j = closeOf(i);
                        if (j == std::string::npos)
                            break;
                        std::string inner = t.substr(i + 1, j - i - 1);
                        size_t len = literals::splitFormatSpec(inner).first.size();
                        out.push_back({i + 1, i + 1 + len});
                        i = j;
                    }
                }
                else
                {
                    for (size_t i = 1; i + 1 < t.size(); ++i)
                    {
                        if (t[i] != '@' || t[i + 1] != '{')
                            continue;
                        size_t j = closeOf(i + 1);
                        if (j == std::string::npos)
                            break;
                        out.push_back({i + 2, j});
                        i = j;
                    }
                }
                return out;
            }

        private:
            struct Edit
            {
                size_t start = 0;
                size_t end = 0; // exclusive; == start for an insertion
                std::string text;
                size_t seq = 0; // keeps insertions at one offset in creation order
            };

            struct Block
            {
                size_t open = 0;      // opener offset (':' or '{') in the source
                size_t bodyStart = 0; // first body byte (== bodyEnd when empty)
                size_t bodyEnd = 0;   // one past the last non-space body byte
                size_t header = 0;    // where the block's header begins
                bool hasCloser = false;
                size_t close = 0;     // closer offset when hasCloser
                const peg::Ast *chain = nullptr; // IfStmt / TryCatchStmt owning a branch chain
                bool chainFinal = true;
                Block *parent = nullptr;
            };

            DialectConverter(const std::string &source, const std::string &prepared,
                             const std::vector<int> &colAdj,
                             const dialect::XesyConfig &from, const dialect::XesyConfig &to)
                : src_(source), prep_(prepared), colAdj_(colAdj), from_(from), to_(to),
                  fromLayout_(from.meta.layout), toLayout_(to.meta.layout),
                  fromOpen_(from.meta.blockOpen()), fromClose_(from.meta.blockClose()),
                  toOpen_(to.meta.blockOpen()), toClose_(to.meta.blockClose())
            {
                auto kw = to.keywords.find("none");
                toNone_ = (kw != to.keywords.end() && !kw->second.empty()) ? kw->second : "none";
                srcLineStarts_.push_back(0);
                for (size_t i = 0; i < src_.size(); ++i)
                    if (src_[i] == '\n')
                        srcLineStarts_.push_back(i + 1);
                prepLineStarts_.push_back(0);
                for (size_t i = 0; i < prep_.size(); ++i)
                    if (prep_[i] == '\n')
                        prepLineStarts_.push_back(i + 1);
            }

            const std::string &src_;
            const std::string &prep_;
            const std::vector<int> &colAdj_;
            const dialect::XesyConfig &from_;
            const dialect::XesyConfig &to_;
            std::string fromLayout_, toLayout_;
            std::string fromOpen_, fromClose_, toOpen_, toClose_; // block delimiters as written
            std::string toNone_;                                  // target spelling of `none`
            std::vector<size_t> srcLineStarts_, prepLineStarts_;
            std::vector<Edit> edits_;
            SubParse fromSub_;
            std::vector<std::unique_ptr<Block>> blocks_;
            size_t seq_ = 0;
            static constexpr const char *kIndentUnit = "    ";

            // ---- offsets ----------------------------------------------------

            /// Prepared-text offset -> source offset (layout markers sit only at
            /// line starts, so a line keeps its bytes after its marker prefix).
            size_t toSource(size_t p) const
            {
                if (fromLayout_ != "indent")
                    return std::min(p, src_.size());
                auto it = std::upper_bound(prepLineStarts_.begin(), prepLineStarts_.end(), p);
                size_t line = static_cast<size_t>(it - prepLineStarts_.begin()) - 1; // 0-based
                if (line >= srcLineStarts_.size())
                    return src_.size();
                size_t col = p - prepLineStarts_[line];
                size_t adj = (line + 1 < colAdj_.size()) ? static_cast<size_t>(colAdj_[line + 1]) : 0;
                size_t off = srcLineStarts_[line] + (col > adj ? col - adj : 0);
                return std::min(off, src_.size());
            }

            size_t lineStartOf(size_t off) const
            {
                while (off > 0 && src_[off - 1] != '\n')
                    --off;
                return off;
            }

            size_t lineEndOf(size_t off) const
            {
                size_t e = src_.find('\n', off);
                if (e == std::string::npos)
                    return src_.size();
                if (e > off && src_[e - 1] == '\r')
                    return e - 1;
                return e;
            }

            std::string indentOf(size_t off) const
            {
                size_t ls = lineStartOf(off), i = ls;
                while (i < src_.size() && (src_[i] == ' ' || src_[i] == '\t'))
                    ++i;
                return src_.substr(ls, i - ls);
            }

            /// Trim spaces, tabs and newlines backwards from `end` (not below `floor`).
            size_t trimBack(size_t end, size_t floor) const
            {
                while (end > floor && std::isspace(static_cast<unsigned char>(src_[end - 1])))
                    --end;
                return end;
            }

            size_t indentWidth(size_t off) const
            {
                size_t w = 0;
                for (char ch : indentOf(off))
                    w += ch == '\t' ? 4 : 1;
                return w;
            }

            /// Trim a body's end back over whitespace, block comments and comment
            /// lines that sit at or left of the header (they follow the block;
            /// the indent layout puts its DEDENT only on the next code line).
            size_t trimBodyEnd(size_t end, size_t floor, size_t headerWidth) const
            {
                for (;;)
                {
                    end = trimBack(end, floor);
                    if (end >= floor + 3 && src_.compare(end - 3, 3, "<--") == 0)
                    {
                        size_t open = src_.rfind("-->", end - 3);
                        if (open == std::string::npos || open < floor)
                            return end;
                        // Only a comment that starts its own line is skipped.
                        size_t ls = lineStartOf(open);
                        bool own = true;
                        for (size_t i = ls; i < open; ++i)
                            if (src_[i] != ' ' && src_[i] != '\t')
                                own = false;
                        if (!own || indentWidth(open) > headerWidth)
                            return end;
                        end = ls;
                        continue;
                    }
                    size_t ls = lineStartOf(end > 0 ? end - 1 : 0);
                    if (ls < floor)
                        return end;
                    size_t i = ls;
                    while (i < end && (src_[i] == ' ' || src_[i] == '\t'))
                        ++i;
                    if (i < end && src_[i] == '#' && indentWidth(ls) <= headerWidth && ls > floor)
                    {
                        end = ls;
                        continue;
                    }
                    return end;
                }
            }

            static bool isIdentChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

            void addEdit(size_t start, size_t end, std::string text)
            {
                edits_.push_back({start, end, std::move(text), seq_++});
            }

            static std::map<std::string, std::string> ruleToKeyword()
            {
                std::map<std::string, std::string> m;
                for (const auto &[canonical, rule] : keywordRuleNames())
                    m[rule] = canonical;
                return m;
            }

            // ---- 1 + 2: keyword and operator spellings ------------------------

            /// `base` == npos: `tree` is the main tree (prepared-text positions);
            /// otherwise it is an interpolated expression starting at source
            /// offset `base`.
            void collectWords(const std::shared_ptr<peg::Ast> &tree, size_t base)
            {
                const auto kw = ruleToKeyword();
                const auto &ops = operatorCanonicalByRule();
                auto at = [&](size_t p) { return base == std::string::npos ? toSource(p) : base + p; };
                std::function<void(const std::shared_ptr<peg::Ast> &)> walk = [&](const std::shared_ptr<peg::Ast> &n)
                {
                    if (!n)
                        return;
                    const std::string &r = n->original_name;
                    if (n->is_token && fromSub_)
                    {
                        std::string t(n->token);
                        auto ranges = interpolations(*n, t);
                        if (!ranges.empty())
                        {
                            // Token text begins where the token does (after `f` for f-strings).
                            size_t tokStart = at(n->position);
                            if (r == "FStringExpr")
                                tokStart += 1;
                            for (const auto &[s, e] : ranges)
                                if (auto subTree = fromSub_(t.substr(s, e - s)))
                                    collectWords(subTree, tokStart + s);
                            return;
                        }
                    }
                    std::string canonical;
                    const std::map<std::string, std::string> *target = nullptr;
                    if (auto it = kw.find(r); it != kw.end())
                    {
                        canonical = it->second;
                        target = &to_.keywords;
                    }
                    else if (auto it2 = ops.find(r); it2 != ops.end())
                    {
                        canonical = it2->second;
                        target = &to_.operators;
                    }
                    if (!target)
                    {
                        for (const auto &ch : n->nodes)
                            walk(ch);
                        return;
                    }
                    std::string written(n->token);
                    while (!written.empty() && std::isspace(static_cast<unsigned char>(written.back())))
                        written.pop_back();
                    auto t = target->find(canonical);
                    std::string word = (t != target->end() && !t->second.empty()) ? t->second : canonical;
                    if (word == written)
                        return;
                    size_t start = at(n->position);
                    size_t end = start + written.size();
                    // Keep words apart from their neighbours: a+b -> a plus b.
                    if (!word.empty() && isIdentChar(word.front()) && start > 0 && isIdentChar(src_[start - 1]))
                        word = " " + word;
                    if (!word.empty() && isIdentChar(word.back()) && end < src_.size() && isIdentChar(src_[end]))
                        word += " ";
                    addEdit(start, end, word);
                };
                walk(tree);
            }

            // ---- 3: block layout ---------------------------------------------

            static bool isWs(const peg::Ast &n)
            {
                return n.original_name == "_" || n.original_name == "HS";
            }

            static bool isChainOwner(const peg::Ast &n)
            {
                return n.original_name == "IfStmt" || n.original_name == "TryCatchStmt";
            }

            static bool isChainBranch(const peg::Ast &n)
            {
                return n.original_name == "slot_elif" || n.original_name == "slot_catch_clause" ||
                       n.original_name == "FinallyClause";
            }

            /// Siblings that start the next branch of an if / try chain.
            static bool isContinuation(const peg::Ast &n)
            {
                return n.original_name == "slot_elif" || n.original_name == "KW_ELSE" ||
                       n.original_name == "slot_catches" || n.original_name == "FinallyClause" ||
                       n.original_name == "slot_catch_clause";
            }

            bool isRealCloser(const peg::Ast &n) const
            {
                size_t s = toSource(n.position);
                return n.length > 0 && !fromClose_.empty() && fromLayout_ != "indent" &&
                       src_.compare(s, fromClose_.size(), fromClose_) == 0;
            }

            /// Body bounds from the siblings between index `from` (exclusive) and
            /// `to` (exclusive).
            void setBody(Block &b, const std::vector<std::shared_ptr<peg::Ast>> &kids, size_t from, size_t to)
            {
                size_t openEnd = b.open + fromOpen_.size();
                b.bodyStart = b.bodyEnd = openEnd;
                bool any = false;
                for (size_t i = from + 1; i < to && i < kids.size(); ++i)
                {
                    const auto &k = *kids[i];
                    if (isWs(k) || k.length == 0)
                        continue;
                    // An indent-layout DEDENT marker is not body text (it maps to
                    // the start of the next code line).
                    if (fromLayout_ == "indent" && k.original_name == "BlockEnd")
                        continue;
                    size_t s = toSource(k.position);
                    size_t e = trimBodyEnd(toSource(k.position + k.length), openEnd, indentWidth(b.header));
                    if (!any)
                        b.bodyStart = s;
                    b.bodyEnd = std::max(b.bodyEnd, e);
                    any = true;
                }
                if (!any)
                    b.bodyStart = b.bodyEnd = openEnd;
            }

            Block *enclosing(size_t off) const
            {
                Block *best = nullptr;
                for (const auto &b : blocks_)
                    if (b->open < off && off <= std::max(b->bodyEnd, b->open + fromOpen_.size()) && (!best || b->open > best->open))
                        best = b.get();
                return best;
            }

            void collectBlocks(const std::shared_ptr<peg::Ast> &n, const peg::Ast *chainOwner)
            {
                if (!n)
                    return;
                const auto &kids = n->nodes;
                const peg::Ast *owner = isChainOwner(*n) ? n.get() : (isChainBranch(*n) ? chainOwner : nullptr);
                if (n->original_name == "slot_access_section")
                {
                    // `private:` is a plain ':' in the xell / brace layouts; its
                    // indent-layout INDENT / DEDENT pair is not a block to convert.
                    for (const auto &k : kids)
                        if (k->original_name != "BlockStart" && k->original_name != "BlockEnd")
                            collectBlocks(k, nullptr);
                    return;
                }
                if (!owner && n->original_name == "slot_catches")
                {
                    // Transparent wrapper of the catch clauses of a try chain.
                    for (const auto &k : kids)
                        collectBlocks(k, chainOwner);
                    return;
                }

                if (owner)
                {
                    // Chain node: a block runs to its own closer or to the next branch.
                    std::vector<size_t> usedClosers;
                    for (size_t i = 0; i < kids.size(); ++i)
                    {
                        if (kids[i]->original_name != "BlockStart")
                            continue;
                        auto b = std::make_unique<Block>();
                        b->open = toSource(kids[i]->position);
                        b->chain = owner;
                        size_t stop = kids.size();
                        size_t closerIdx = kids.size();
                        for (size_t j = i + 1; j < kids.size(); ++j)
                        {
                            if (kids[j]->original_name == "BlockEnd")
                            {
                                closerIdx = j;
                                stop = j;
                                break;
                            }
                            if (isContinuation(*kids[j]) || kids[j]->original_name == "BlockStart")
                            {
                                stop = j;
                                break;
                            }
                        }
                        b->header = headerFor(kids, i, *n);
                        setBody(*b, kids, i, stop);
                        if (closerIdx < kids.size())
                        {
                            usedClosers.push_back(closerIdx);
                            if (isRealCloser(*kids[closerIdx]))
                            {
                                b->hasCloser = true;
                                b->close = toSource(kids[closerIdx]->position);
                            }
                        }
                        blocks_.push_back(std::move(b));
                    }
                    // xell layout: the chain's one `;` is a direct child of the
                    // owner that no branch claimed; it closes the final branch.
                    std::vector<size_t> sharedClosers;
                    if (isChainOwner(*n))
                        for (size_t i = 0; i < kids.size(); ++i)
                            if (kids[i]->original_name == "BlockEnd" && isRealCloser(*kids[i]) &&
                                std::find(usedClosers.begin(), usedClosers.end(), i) == usedClosers.end())
                                sharedClosers.push_back(toSource(kids[i]->position));
                    for (const auto &k : kids)
                        collectBlocks(k, owner);
                    if (isChainOwner(*n))
                        finishChain(*n, sharedClosers);
                    return;
                }

                // Ordinary node: BlockStart / BlockEnd siblings pair like brackets.
                std::vector<std::pair<Block *, size_t>> stack;
                for (size_t i = 0; i < kids.size(); ++i)
                {
                    const auto &k = *kids[i];
                    if (k.original_name == "BlockStart")
                    {
                        auto b = std::make_unique<Block>();
                        b->open = toSource(k.position);
                        b->header = headerFor(kids, i, *n);
                        stack.push_back({b.get(), i});
                        blocks_.push_back(std::move(b));
                    }
                    else if (k.original_name == "BlockEnd" && !stack.empty())
                    {
                        auto [b, openIdx] = stack.back();
                        stack.pop_back();
                        setBody(*b, kids, openIdx, i);
                        if (isRealCloser(k))
                        {
                            b->hasCloser = true;
                            b->close = toSource(k.position);
                        }
                    }
                }
                for (auto &[b, openIdx] : stack)
                    setBody(*b, kids, openIdx, kids.size());
                for (const auto &k : kids)
                    collectBlocks(k, nullptr);
            }

            /// Header of the block opened by kids[i]: the last keyword before it
            /// (`else`, `finally` ...) when there is one, else the node itself.
            size_t headerFor(const std::vector<std::shared_ptr<peg::Ast>> &kids, size_t i, const peg::Ast &node) const
            {
                for (size_t j = i; j-- > 0;)
                {
                    const auto &k = *kids[j];
                    if (k.original_name == "KW_ELSE" || k.original_name == "KW_FINALLY" ||
                        k.original_name == "KW_TRY" || k.original_name == "KW_DO")
                        return toSource(k.position);
                    if (k.original_name == "BlockStart" || k.original_name == "BlockEnd")
                        break;
                }
                return toSource(node.position);
            }

            /// Mark chain order; a closer left on the owner (xell: one `;` for the
            /// whole chain) belongs to the chain's final branch.
            void finishChain(const peg::Ast &owner, const std::vector<size_t> &sharedClosers)
            {
                std::vector<Block *> chain;
                for (const auto &b : blocks_)
                    if (b->chain == &owner)
                        chain.push_back(b.get());
                std::sort(chain.begin(), chain.end(), [](const Block *a, const Block *b) { return a->open < b->open; });
                for (size_t i = 0; i < chain.size(); ++i)
                    chain[i]->chainFinal = (i + 1 == chain.size());
                if (chain.empty() || sharedClosers.empty())
                    return;
                Block *last = chain.back();
                if (!last->hasCloser)
                {
                    last->hasCloser = true;
                    last->close = sharedClosers.back();
                }
            }

            bool needsCloser(const Block &b) const
            {
                if (toLayout_ == "indent")
                    return false;
                if (toLayout_ == "brace")
                    return true;
                return !b.chain || b.chainFinal; // xell: one closer per chain
            }

            /// Indentation the block's header has in the OUTPUT: one-line parents
            /// are split for the indent layout, which pushes their children right.
            std::string headerIndent(const Block &b) const
            {
                Block *p = enclosing(b.header);
                if (toLayout_ == "indent" && p && p->bodyStart == b.header &&
                    lineStartOf(p->open) == lineStartOf(b.header))
                    return headerIndent(*p) + kIndentUnit;
                return indentOf(b.header);
            }

            /// `:` sits right after its header (`if x:`); every other opener is
            /// a separate word or symbol (`if x {`, `if x begin`).
            static bool gluedOpener(const std::string &open) { return open == ":"; }

            /// `text` replacing [start, end): a word delimiter is kept apart from
            /// the code around it (`x;` -> `x end`, `f();g()` -> `f() end g()`).
            std::string padded(size_t start, size_t end, const std::string &text) const
            {
                std::string out = text;
                if (!text.empty() && isIdentChar(text.front()) && start > 0 &&
                    !std::isspace(static_cast<unsigned char>(src_[start - 1])))
                    out = " " + out;
                if (!text.empty() && isIdentChar(text.back()) && end < src_.size() &&
                    !std::isspace(static_cast<unsigned char>(src_[end])))
                    out += " ";
                return out;
            }

            void layoutEdits()
            {
                for (const auto &bp : blocks_)
                    bp->parent = enclosing(bp->open);

                // Innermost blocks first: closers inserted at the same offset must
                // close the inner block before the outer one.
                std::vector<Block *> order;
                for (const auto &bp : blocks_)
                    order.push_back(bp.get());
                std::stable_sort(order.begin(), order.end(), [](const Block *a, const Block *b) { return a->open > b->open; });
                for (Block *bp : order)
                {
                    Block &b = *bp;
                    const std::string hIndent = headerIndent(b);
                    const bool emptyBody = b.bodyStart >= b.bodyEnd;

                    const size_t openEnd = b.open + fromOpen_.size();
                    // -- opener --
                    if (toLayout_ == "indent")
                    {
                        // The opener ends its line; pull it up if it stood alone.
                        size_t prev = trimBack(b.open, 0);
                        std::string opener = ":";
                        size_t start = (prev < b.open && src_.find('\n', prev) < b.open) ? prev : spaceBefore(b.open);
                        if (emptyBody)
                        {
                            // An indent block needs a statement: write `none`.
                            const std::string placeholder = "\n" + hIndent + kIndentUnit + toNone_;
                            if (restIsBlank(openEnd))
                            {
                                // `class E:  # note` + closer below: `none` after the comment line.
                                addEdit(start, openEnd, opener);
                                addEdit(lineEndOf(openEnd), lineEndOf(openEnd), placeholder);
                            }
                            else
                            {
                                addEdit(start, openEnd, opener + placeholder);
                            }
                        }
                        else
                        {
                            bool sameLine = src_.find('\n', b.open) >= b.bodyStart;
                            if (sameLine)
                                addEdit(start, b.bodyStart, opener + "\n" + hIndent + kIndentUnit);
                            else
                                addEdit(start, openEnd, opener);
                        }
                    }
                    else
                    {
                        std::string opener = toOpen_;
                        const bool spaced = !gluedOpener(toOpen_);
                        if (spaced && b.open > 0 && !std::isspace(static_cast<unsigned char>(src_[b.open - 1])))
                            opener = " " + opener;
                        if (isIdentChar(toOpen_.back()) && openEnd < src_.size() &&
                            !std::isspace(static_cast<unsigned char>(src_[openEnd])))
                            opener += " ";
                        addEdit(spaced ? b.open : spaceBefore(b.open), openEnd, opener);
                    }

                    // -- closer --
                    const bool need = needsCloser(b);
                    if (need && b.hasCloser)
                    {
                        addEdit(b.close, b.close + fromClose_.size(), padded(b.close, b.close + fromClose_.size(), toClose_));
                    }
                    else if (need && !b.hasCloser)
                    {
                        insertCloser(b, hIndent);
                    }
                    else if (!need && b.hasCloser)
                    {
                        deleteCloser(b, hIndent);
                    }
                    else if (toLayout_ == "indent")
                    {
                        // Non-final branch of a one-line xell chain:
                        // `if c: A else: B ;` -> `else` starts its own line.
                        size_t after = b.bodyEnd;
                        while (after < src_.size() && (src_[after] == ' ' || src_[after] == '\t'))
                            ++after;
                        if (after < lineEndOf(b.bodyEnd) && src_[after] != '#')
                            addEdit(b.bodyEnd, after, "\n" + hIndent);
                    }
                }
            }

            /// `if x {` -> `if x:`: a separate opener's leading space goes with it.
            size_t spaceBefore(size_t open) const
            {
                if (gluedOpener(fromOpen_))
                    return open;
                size_t s = open;
                while (s > 0 && (src_[s - 1] == ' ' || src_[s - 1] == '\t'))
                    --s;
                if (s == 0 || s == open || src_[s - 1] == '\n')
                    return open;
                // Keep the space after an operator: `(a) => {` -> `(a) => :`.
                const char p = src_[s - 1];
                return (isIdentChar(p) || p == ')' || p == ']' || p == '"' || p == '\'') ? s : open;
            }

            size_t lineNumber(size_t off) const
            {
                auto it = std::upper_bound(srcLineStarts_.begin(), srcLineStarts_.end(), off);
                return static_cast<size_t>(it - srcLineStarts_.begin());
            }

            /// Is the rest of the line after `off` empty or only a comment?
            bool restIsBlank(size_t off) const
            {
                size_t e = lineEndOf(off);
                size_t i = off;
                while (i < e && (src_[i] == ' ' || src_[i] == '\t'))
                    ++i;
                return i >= e || src_[i] == '#';
            }

            void insertCloser(const Block &b, const std::string &hIndent)
            {
                if (restIsBlank(b.bodyEnd))
                {
                    // Closer on its own line after the body's last line.
                    addEdit(lineEndOf(b.bodyEnd), lineEndOf(b.bodyEnd), "\n" + hIndent + toClose_);
                }
                else
                {
                    // One-line form: `if a: x elif b: y ;` -> `if a { x } elif b { y }`
                    std::string closer = " " + toClose_;
                    if (isIdentChar(toClose_.back()) && b.bodyEnd < src_.size() &&
                        !std::isspace(static_cast<unsigned char>(src_[b.bodyEnd])))
                        closer += " ";
                    addEdit(b.bodyEnd, b.bodyEnd, closer);
                }
            }

            bool isDeletedCloserAt(size_t off) const
            {
                for (const auto &bp : blocks_)
                    if (bp->hasCloser && bp->close == off && !needsCloser(*bp))
                        return true;
                return false;
            }

            void deleteCloser(const Block &b, const std::string &hIndent)
            {
                const size_t c = b.close;
                const size_t ls = lineStartOf(c);
                bool aloneBefore = true;
                for (size_t i = ls; i < c; ++i)
                    if (src_[i] != ' ' && src_[i] != '\t')
                        aloneBefore = false;
                const size_t cEnd = c + fromClose_.size();
                size_t after = cEnd;
                while (after < src_.size() && (src_[after] == ' ' || src_[after] == '\t'))
                    ++after;
                const size_t le = lineEndOf(c);
                const bool restEmpty = after >= le;

                if (aloneBefore && restEmpty)
                {
                    // The whole line is just the closer: drop it with its newline.
                    size_t nl = src_.find('\n', c);
                    addEdit(ls, nl == std::string::npos ? src_.size() : nl + 1, "");
                    return;
                }
                if (aloneBefore)
                {
                    // `} else {` / `; # note`: what follows takes the closer's place.
                    addEdit(c, after, "");
                    return;
                }
                // Code before it on the line: drop the closer and the space before it.
                size_t from = c;
                while (from > ls && (src_[from - 1] == ' ' || src_[from - 1] == '\t'))
                    --from;
                addEdit(from, cEnd, "");
                if (toLayout_ == "indent" && !restEmpty && src_[after] != '#' && !isDeletedCloserAt(after))
                {
                    // `if a: x ; print(2)`: the next statement goes to its own line.
                    addEdit(cEnd, after, "\n" + hIndent);
                }
            }

            // ---- apply ---------------------------------------------------------

            std::string apply()
            {
                std::stable_sort(edits_.begin(), edits_.end(), [](const Edit &a, const Edit &b) {
                    if (a.start != b.start)
                        return a.start < b.start;
                    if ((a.end == a.start) != (b.end == b.start))
                        return a.end == a.start; // insertions before a replacement at the same offset
                    return a.seq < b.seq;
                });
                std::string out;
                out.reserve(src_.size() + edits_.size() * 4);
                size_t pos = 0;
                for (const auto &e : edits_)
                {
                    if (e.start < pos)
                        throw ParseError("Internal dialect conversion error: overlapping edits at line " +
                                             std::to_string(lineNumber(e.start)),
                                         static_cast<int>(lineNumber(e.start)));
                    out.append(src_, pos, e.start - pos);
                    out += e.text;
                    pos = e.end;
                }
                out.append(src_, pos, std::string::npos);
                return out;
            }
        };

    } // namespace peg_frontend
} // namespace xell
