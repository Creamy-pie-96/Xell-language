#pragma once

// =============================================================================
// treesitter_engine.hpp — Dynamic Tree-sitter runtime & incremental AST engine
// =============================================================================
// Embeds the C tree-sitter runtime and dynamically loads compiled .so/.dylib/.dll
// grammar parsers + .scm query files (highlights.scm, folds.scm) configured in
// LanguageRegistry.
// =============================================================================

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <tree_sitter/api.h>

#include "../editor/sum_tree.hpp"
#include "../highlight/highlighter.hpp"
#include "../theme/theme.hpp"
#include "language_registry.hpp"

namespace xterm
{

    struct TsLanguageHandle
    {
        std::string languageId;
        void *dlHandle = nullptr;
        const TSLanguage *tsLang = nullptr;
        TSQuery *highlightsQuery = nullptr;
        TSQuery *foldsQuery = nullptr;

        ~TsLanguageHandle();
        TsLanguageHandle() = default;
        TsLanguageHandle(const TsLanguageHandle &) = delete;
        TsLanguageHandle &operator=(const TsLanguageHandle &) = delete;
    };

    class TsGrammarLoader
    {
    public:
        TsGrammarLoader() = default;
        ~TsGrammarLoader() = default;

        /// Add a search root for grammar .so files and .scm queries (e.g. "assets/tree-sitter").
        void addSearchPath(const std::string &dir);

        /// Load (or return cached) TsLanguageHandle for a LanguageConfig.
        /// Returns nullptr if no grammar is configured or loading fails.
        const TsLanguageHandle *getOrLoad(const LanguageConfig &cfg);

        /// Register an already-loaded TSLanguage* (e.g. statically linked or in tests).
        const TsLanguageHandle *registerStatic(const std::string &langId,
                                               const TSLanguage *tsLang,
                                               const std::string &highlightsScm = "",
                                               const std::string &foldsScm = "");

    private:
        std::vector<std::string> searchPaths_;
        std::unordered_map<std::string, std::unique_ptr<TsLanguageHandle>> cache_;

        std::string resolveFile(const std::string &relOrAbs) const;
        static std::string readFileText(const std::string &path);
    };

    // ─── Per-Buffer Incremental Tree-sitter Document ─────────────────────────

    class TsDocument
    {
    public:
        TsDocument() = default;
        ~TsDocument();

        TsDocument(const TsDocument &) = delete;
        TsDocument &operator=(const TsDocument &) = delete;

        bool attach(const TsLanguageHandle *lang, const std::string &fullText);
        bool attach(const TsLanguageHandle *lang, const TextSnapshot &snapshot);
        void detach();

        bool isAttached() const { return lang_ != nullptr && tree_ != nullptr; }
        const TsLanguageHandle *language() const { return lang_; }

        /// Incrementally update the AST after an edit, then re-parse.
        void applyEdit(uint32_t startByte,
                       uint32_t oldEndByte,
                       uint32_t newEndByte,
                       TSPoint startPoint,
                       TSPoint oldEndPoint,
                       TSPoint newEndPoint,
                       const std::string &fullText);

        void applyEdit(uint32_t startByte,
                       uint32_t oldEndByte,
                       uint32_t newEndByte,
                       TSPoint startPoint,
                       TSPoint oldEndPoint,
                       TSPoint newEndPoint,
                       const TextSnapshot &snapshot);

        /// Full re-parse (used on file load or full buffer replacement).
        void reparseFull(const std::string &fullText);
        void reparseFull(const TextSnapshot &snapshot);

        /// Highlight a single line `[lineStartByte, lineStartByte + lineLen)` into ColoredSpans.
        std::vector<ColoredSpan> highlightLine(uint32_t lineStartByte,
                                               uint32_t lineLen,
                                               const SyntaxColors &syn,
                                               Color defaultFg) const;

        /// Query foldable `(startRow, endRow)` ranges from folds.scm (0-based).
        std::vector<std::pair<int, int>> queryFoldRanges() const;

        /// Find matching/enclosing bracket or scope node at `(row, col)`.
        bool enclosingRange(uint32_t row, uint32_t col,
                            TSPoint &outStart, TSPoint &outEnd) const;

        static Color colorForCapture(const std::string &captureName,
                                     const SyntaxColors &syn,
                                     Color defaultFg);

    private:
        const TsLanguageHandle *lang_ = nullptr;
        TSParser *parser_ = nullptr;
        TSTree *tree_ = nullptr;
        mutable TSQueryCursor *queryCursor_ = nullptr;
    };

} // namespace xterm
