#include "treesitter_engine.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace fs = std::filesystem;

namespace xterm
{

    // =========================================================================
    // TsLanguageHandle
    // =========================================================================

    TsLanguageHandle::~TsLanguageHandle()
    {
        if (highlightsQuery)
            ts_query_delete(highlightsQuery);
        if (foldsQuery)
            ts_query_delete(foldsQuery);
        if (dlHandle)
        {
#ifdef _WIN32
            FreeLibrary(static_cast<HMODULE>(dlHandle));
#else
            dlclose(dlHandle);
#endif
        }
    }

    // =========================================================================
    // TsGrammarLoader
    // =========================================================================

    void TsGrammarLoader::addSearchPath(const std::string &dir)
    {
        if (!dir.empty())
            searchPaths_.push_back(dir);
    }

    std::string TsGrammarLoader::resolveFile(const std::string &relOrAbs) const
    {
        if (relOrAbs.empty())
            return "";
        std::error_code ec;
        if (fs::path(relOrAbs).is_absolute() && fs::exists(relOrAbs, ec))
            return relOrAbs;

        for (const auto &base : searchPaths_)
        {
            fs::path candidate = fs::path(base) / relOrAbs;
            if (fs::exists(candidate, ec))
                return candidate.string();
        }
        if (fs::exists(relOrAbs, ec))
            return relOrAbs;
        return "";
    }

    std::string TsGrammarLoader::readFileText(const std::string &path)
    {
        if (path.empty())
            return "";
        std::ifstream f(path);
        if (!f.is_open())
            return "";
        return std::string((std::istreambuf_iterator<char>(f)),
                           std::istreambuf_iterator<char>());
    }

    const TsLanguageHandle *TsGrammarLoader::registerStatic(const std::string &langId,
                                                            const TSLanguage *tsLang,
                                                            const std::string &highlightsScm,
                                                            const std::string &foldsScm)
    {
        if (!tsLang || langId.empty())
            return nullptr;

        auto handle = std::make_unique<TsLanguageHandle>();
        handle->languageId = langId;
        handle->tsLang = tsLang;

        if (!highlightsScm.empty())
        {
            uint32_t errOff = 0;
            TSQueryError errType = TSQueryErrorNone;
            handle->highlightsQuery = ts_query_new(
                tsLang, highlightsScm.data(),
                static_cast<uint32_t>(highlightsScm.size()),
                &errOff, &errType);
        }
        if (!foldsScm.empty())
        {
            uint32_t errOff = 0;
            TSQueryError errType = TSQueryErrorNone;
            handle->foldsQuery = ts_query_new(
                tsLang, foldsScm.data(),
                static_cast<uint32_t>(foldsScm.size()),
                &errOff, &errType);
        }

        const TsLanguageHandle *ptr = handle.get();
        cache_[langId] = std::move(handle);
        return ptr;
    }

    const TsLanguageHandle *TsGrammarLoader::getOrLoad(const LanguageConfig &cfg)
    {
        auto it = cache_.find(cfg.id);
        if (it != cache_.end())
            return it->second.get();

        if (cfg.treeSitter.grammar.empty() || cfg.treeSitter.symbol.empty())
            return nullptr;

        std::string grammarPath = resolveFile(cfg.treeSitter.grammar);
        if (grammarPath.empty())
            return nullptr;

        void *dl = nullptr;
        using TsLangFn = const TSLanguage *(*)();
        TsLangFn langFn = nullptr;

#ifdef _WIN32
        HMODULE mod = LoadLibraryA(grammarPath.c_str());
        if (!mod)
            return nullptr;
        dl = static_cast<void *>(mod);
        langFn = reinterpret_cast<TsLangFn>(GetProcAddress(mod, cfg.treeSitter.symbol.c_str()));
#else
        dl = dlopen(grammarPath.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!dl)
            return nullptr;
        langFn = reinterpret_cast<TsLangFn>(dlsym(dl, cfg.treeSitter.symbol.c_str()));
#endif

        if (!langFn)
        {
#ifdef _WIN32
            FreeLibrary(static_cast<HMODULE>(dl));
#else
            dlclose(dl);
#endif
            return nullptr;
        }

        const TSLanguage *tsLang = langFn();
        if (!tsLang)
        {
#ifdef _WIN32
            FreeLibrary(static_cast<HMODULE>(dl));
#else
            dlclose(dl);
#endif
            return nullptr;
        }

        auto handle = std::make_unique<TsLanguageHandle>();
        handle->languageId = cfg.id;
        handle->dlHandle = dl;
        handle->tsLang = tsLang;

        std::string hlSrc = readFileText(resolveFile(cfg.treeSitter.highlights));
        if (!hlSrc.empty())
        {
            uint32_t errOff = 0;
            TSQueryError errType = TSQueryErrorNone;
            handle->highlightsQuery = ts_query_new(
                tsLang, hlSrc.data(), static_cast<uint32_t>(hlSrc.size()), &errOff, &errType);
            if (!handle->highlightsQuery)
            {
                std::cerr << "[ts] highlights query error for " << cfg.id
                          << " at offset " << errOff << " (code " << static_cast<int>(errType) << ")\n";
            }
        }

        std::string foldSrc = readFileText(resolveFile(cfg.treeSitter.folds));
        if (!foldSrc.empty())
        {
            uint32_t errOff = 0;
            TSQueryError errType = TSQueryErrorNone;
            handle->foldsQuery = ts_query_new(
                tsLang, foldSrc.data(), static_cast<uint32_t>(foldSrc.size()), &errOff, &errType);
        }

        const TsLanguageHandle *ptr = handle.get();
        cache_[cfg.id] = std::move(handle);
        return ptr;
    }

    // =========================================================================
    // TsDocument
    // =========================================================================

    TsDocument::~TsDocument()
    {
        detach();
    }

    void TsDocument::detach()
    {
        if (queryCursor_)
        {
            ts_query_cursor_delete(queryCursor_);
            queryCursor_ = nullptr;
        }
        if (tree_)
        {
            ts_tree_delete(tree_);
            tree_ = nullptr;
        }
        if (parser_)
        {
            ts_parser_delete(parser_);
            parser_ = nullptr;
        }
        lang_ = nullptr;
    }

    namespace
    {
        const char *tsSnapshotRead(void *payload, uint32_t byteIndex,
                                   TSPoint /*position*/, uint32_t *bytesRead)
        {
            const auto *snap = static_cast<const TextSnapshot *>(payload);
            auto [ptr, len] = snap->chunkAtByte(byteIndex);
            *bytesRead = len;
            return ptr;
        }
    } // namespace

    bool TsDocument::attach(const TsLanguageHandle *lang, const std::string &fullText)
    {
        detach();
        if (!lang || !lang->tsLang)
            return false;

        parser_ = ts_parser_new();
        if (!parser_ || !ts_parser_set_language(parser_, lang->tsLang))
        {
            detach();
            return false;
        }

        lang_ = lang;
        tree_ = ts_parser_parse_string(parser_, nullptr, fullText.data(),
                                       static_cast<uint32_t>(fullText.size()));
        return tree_ != nullptr;
    }

    bool TsDocument::attach(const TsLanguageHandle *lang, const TextSnapshot &snapshot)
    {
        detach();
        if (!lang || !lang->tsLang)
            return false;

        parser_ = ts_parser_new();
        if (!parser_ || !ts_parser_set_language(parser_, lang->tsLang))
        {
            detach();
            return false;
        }

        lang_ = lang;
        TextSnapshot localSnap = snapshot; // stays alive on stack for ts_parser_parse
        TSInput input{&localSnap, tsSnapshotRead, TSInputEncodingUTF8, nullptr};
        tree_ = ts_parser_parse(parser_, nullptr, input);
        return tree_ != nullptr;
    }

    void TsDocument::reparseFull(const std::string &fullText)
    {
        if (!parser_ || !lang_)
            return;
        if (queryCursor_)
        {
            ts_query_cursor_delete(queryCursor_);
            queryCursor_ = nullptr;
        }
        if (tree_)
        {
            ts_tree_delete(tree_);
            tree_ = nullptr;
        }
        tree_ = ts_parser_parse_string(parser_, nullptr, fullText.data(),
                                       static_cast<uint32_t>(fullText.size()));
    }

    void TsDocument::reparseFull(const TextSnapshot &snapshot)
    {
        if (!parser_ || !lang_)
            return;
        if (queryCursor_)
        {
            ts_query_cursor_delete(queryCursor_);
            queryCursor_ = nullptr;
        }
        if (tree_)
        {
            ts_tree_delete(tree_);
            tree_ = nullptr;
        }
        TextSnapshot localSnap = snapshot; // stays alive on stack for ts_parser_parse
        TSInput input{&localSnap, tsSnapshotRead, TSInputEncodingUTF8, nullptr};
        tree_ = ts_parser_parse(parser_, nullptr, input);
    }

    void TsDocument::applyEdit(uint32_t startByte,
                               uint32_t oldEndByte,
                               uint32_t newEndByte,
                               TSPoint startPoint,
                               TSPoint oldEndPoint,
                               TSPoint newEndPoint,
                               const std::string &fullText)
    {
        if (!parser_ || !lang_)
            return;

        if (tree_)
        {
            TSInputEdit edit{
                startByte,
                oldEndByte,
                newEndByte,
                startPoint,
                oldEndPoint,
                newEndPoint};
            ts_tree_edit(tree_, &edit);
        }

        TSTree *newTree = ts_parser_parse_string(parser_, tree_, fullText.data(),
                                                 static_cast<uint32_t>(fullText.size()));
        if (tree_)
            ts_tree_delete(tree_);
        tree_ = newTree;
    }

    void TsDocument::applyEdit(uint32_t startByte,
                               uint32_t oldEndByte,
                               uint32_t newEndByte,
                               TSPoint startPoint,
                               TSPoint oldEndPoint,
                               TSPoint newEndPoint,
                               const TextSnapshot &snapshot)
    {
        if (!parser_ || !lang_)
            return;

        if (tree_)
        {
            TSInputEdit edit{
                startByte,
                oldEndByte,
                newEndByte,
                startPoint,
                oldEndPoint,
                newEndPoint};
            ts_tree_edit(tree_, &edit);
        }

        TextSnapshot localSnap = snapshot; // stays alive on stack for ts_parser_parse
        TSInput input{&localSnap, tsSnapshotRead, TSInputEncodingUTF8, nullptr};
        TSTree *newTree = ts_parser_parse(parser_, tree_, input);
        if (tree_)
            ts_tree_delete(tree_);
        tree_ = newTree;
    }

    Color TsDocument::colorForCapture(const std::string &cap,
                                      const SyntaxColors &syn,
                                      Color defaultFg)
    {
        auto startsWith = [&](const char *prefix)
        {
            size_t len = std::char_traits<char>::length(prefix);
            return cap.size() >= len && cap.compare(0, len, prefix) == 0 &&
                   (cap.size() == len || cap[len] == '.');
        };

        if (startsWith("comment"))
            return syn.comment;
        if (startsWith("string"))
            return syn.string;
        if (startsWith("number") || startsWith("float"))
            return syn.number;
        if (startsWith("constant") || startsWith("boolean"))
            return syn.constant;
        if (startsWith("keyword"))
            return syn.keyword;
        if (startsWith("operator"))
            return syn.operatorToken;
        if (startsWith("type"))
            return syn.type;
        if (startsWith("function") || startsWith("method"))
            return syn.function;
        if (startsWith("property") || startsWith("field"))
            return syn.member;
        if (startsWith("variable"))
            return syn.variable;
        if (startsWith("punctuation"))
            return syn.punctuation;
        if (startsWith("preproc") || startsWith("attribute"))
            return syn.preprocessor;
        if (startsWith("text.title") || startsWith("markup.heading"))
            return syn.keyword;
        if (startsWith("text.literal") || startsWith("markup.raw"))
            return syn.string;
        if (startsWith("text.uri") || startsWith("markup.link"))
            return syn.type;
        if (startsWith("text.reference"))
            return syn.function;
        if (startsWith("markup.list") || startsWith("markup.quote"))
            return syn.punctuation;
        return defaultFg;
    }

    std::vector<ColoredSpan> TsDocument::highlightLine(uint32_t lineStartByte,
                                                       uint32_t lineLen,
                                                       const SyntaxColors &syn,
                                                       Color defaultFg) const
    {
        std::vector<ColoredSpan> result;
        if (lineLen == 0)
            return result;

        if (!tree_ || !lang_ || !lang_->highlightsQuery)
        {
            result.push_back({0, static_cast<int>(lineLen), defaultFg, Color(0, 0, 0, 0)});
            return result;
        }

        struct RawSpan
        {
            int start;
            int end;
            Color fg;
        };
        std::vector<RawSpan> captures;

        if (!queryCursor_)
            queryCursor_ = ts_query_cursor_new();
        TSQueryCursor *cursor = queryCursor_;
        ts_query_cursor_set_byte_range(cursor, lineStartByte, lineStartByte + lineLen);
        ts_query_cursor_exec(cursor, lang_->highlightsQuery, ts_tree_root_node(tree_));

        TSQueryMatch match;
        uint32_t captureIndex = 0;
        while (ts_query_cursor_next_capture(cursor, &match, &captureIndex))
        {
            const TSQueryCapture &c = match.captures[captureIndex];
            uint32_t s = ts_node_start_byte(c.node);
            uint32_t e = ts_node_end_byte(c.node);
            if (e <= lineStartByte || s >= lineStartByte + lineLen)
                continue;

            int localStart = static_cast<int>(std::max(s, lineStartByte) - lineStartByte);
            int localEnd = static_cast<int>(std::min(e, lineStartByte + lineLen) - lineStartByte);
            if (localEnd <= localStart)
                continue;

            uint32_t nameLen = 0;
            const char *namePtr = ts_query_capture_name_for_id(lang_->highlightsQuery, c.index, &nameLen);
            std::string capName(namePtr, nameLen);
            Color fg = colorForCapture(capName, syn, defaultFg);
            captures.push_back({localStart, localEnd, fg});
        }

        // Flatten captures into non-overlapping spans covering [0, lineLen)
        std::vector<Color> colColors(lineLen, defaultFg);
        for (const auto &sp : captures)
        {
            for (int i = sp.start; i < sp.end && i < static_cast<int>(lineLen); ++i)
                colColors[i] = sp.fg;
        }

        int spanStart = 0;
        for (int i = 1; i <= static_cast<int>(lineLen); ++i)
        {
            if (i == static_cast<int>(lineLen) ||
                !(colColors[i].r == colColors[spanStart].r &&
                  colColors[i].g == colColors[spanStart].g &&
                  colColors[i].b == colColors[spanStart].b &&
                  colColors[i].a == colColors[spanStart].a))
            {
                result.push_back({spanStart, i, colColors[spanStart], Color(0, 0, 0, 0)});
                spanStart = i;
            }
        }
        return result;
    }

    std::vector<std::pair<int, int>> TsDocument::queryFoldRanges() const
    {
        std::vector<std::pair<int, int>> folds;
        if (!tree_ || !lang_ || !lang_->foldsQuery)
            return folds;

        TSQueryCursor *cursor = ts_query_cursor_new();
        ts_query_cursor_exec(cursor, lang_->foldsQuery, ts_tree_root_node(tree_));

        TSQueryMatch match;
        uint32_t captureIndex = 0;
        while (ts_query_cursor_next_capture(cursor, &match, &captureIndex))
        {
            TSNode node = match.captures[captureIndex].node;
            TSPoint sp = ts_node_start_point(node);
            TSPoint ep = ts_node_end_point(node);
            if (ep.row > sp.row)
                folds.emplace_back(static_cast<int>(sp.row), static_cast<int>(ep.row));
        }
        ts_query_cursor_delete(cursor);
        return folds;
    }

    bool TsDocument::enclosingRange(uint32_t row, uint32_t col,
                                    TSPoint &outStart, TSPoint &outEnd) const
    {
        if (!tree_)
            return false;
        TSPoint pt{row, col};
        TSNode root = ts_tree_root_node(tree_);
        TSNode node = ts_node_descendant_for_point_range(root, pt, pt);
        if (ts_node_is_null(node))
            return false;
        TSNode parent = ts_node_parent(node);
        if (!ts_node_is_null(parent))
            node = parent;
        outStart = ts_node_start_point(node);
        outEnd = ts_node_end_point(node);
        return true;
    }

} // namespace xterm
