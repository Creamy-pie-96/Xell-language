#pragma once

// =============================================================================
// FrontendCompiler — Unified front-end entrypoint (Source -> ModuleIR / Program)
// =============================================================================
// Routing rules:
//   1. Files with `@grammar` directive (or explicit grammarPath) -> PEG frontend with that dialect.
//   2. `--legacy` CLI flag (`globalUseLegacy() == true`) or `CompileOptions::useLegacy`
//      -> the old hand-written Lexer + Parser.
//   3. Otherwise -> PEG frontend with the default grammar.
//
// Caching:
//   Uses ModuleIRCache in central cache dir (~/.cache/xell or $XDG_CACHE_HOME/xell)
//   overridable by XELL_CACHE_DIR / --cache-dir, and disabled by --no-cache.
// =============================================================================

#include "dialect_convert.hpp"
#include "source_span.hpp"
#include "../ir/module_ir.hpp"
#include "../lexer/lexer.hpp"
#include "../parser/ast.hpp"
#include "../parser/parser.hpp"
#include "../peg_frontend/peg_engine.hpp"
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace xell
{

    struct CompileOptions
    {
        std::string filePath;
        std::string grammarPath;
        bool useLegacy = false; // hand-written Lexer + Parser instead of PEG (no @grammar)
        int startLine = 1;
        SourceMapTable *sourceMap = nullptr;
        bool useCache = true;
    };

    class FrontendCompiler
    {
    public:
        static bool &globalUseLegacy()
        {
            static bool flag = false;
            return flag;
        }

        /// PEG unless legacy was asked for; a dialect (@grammar / grammarPath) always needs PEG.
        static bool routesToPeg(bool hasDialect, const CompileOptions &opts)
        {
            return hasDialect || !(opts.useLegacy || globalUseLegacy());
        }
        static std::string &globalCacheDir()
        {
            static std::string dir;
            return dir;
        }
        static bool &globalNoCache()
        {
            static bool flag = false;
            return flag;
        }

        static std::shared_ptr<ir::ModuleIR> compileIR(const std::string &source,
                                                       const CompileOptions &opts = {})
        {
            auto directive = dialect::parseGrammarDirective(source);
            bool routeToPeg = routesToPeg(directive.found || !opts.grammarPath.empty(), opts);

            dialect::XesyConfig xesyCfg;
            std::string grammarId = "default";
            std::string grammarHash = "default";

            if (routeToPeg && (directive.found || !opts.grammarPath.empty()))
            {
                std::string xesyReq = !opts.grammarPath.empty() ? opts.grammarPath : directive.xesyPath;
                std::string resolvedXesy = dialect::resolveXesyPath(opts.filePath, xesyReq);
                if (resolvedXesy.empty() || !std::filesystem::exists(resolvedXesy))
                {
                    throw ModuleError(
                        "Cannot find .xesy grammar file '" + xesyReq + "' for '" + opts.filePath + "'",
                        directive.found ? (directive.lineIndex + 1) : 1);
                }
                xesyCfg = dialect::resolveXesyChain(resolvedXesy);
                grammarId = xesyCfg.filePath;
                grammarHash = xesyCfg.contentHash;
            }
            else if (routeToPeg)
            {
                // The grammar text itself, so editing it invalidates cached IR.
                grammarHash = "default-peg:" + hash::sha256_string(peg_frontend::defaultGrammarBody());
            }

            uint32_t fileId = 0;
            const std::string path = opts.filePath.empty() ? std::string("<unknown>") : opts.filePath;
            if (opts.sourceMap)
            {
                fileId = opts.sourceMap->registerFile(path, grammarId);
            }

            std::string contentHash = ir::ModuleIRCache::computeContentHash(source, grammarHash);
            bool cacheActive = opts.useCache && !globalNoCache() && !opts.filePath.empty() && opts.filePath[0] != '<';
            std::string cacheDir = cacheActive ? ir::ModuleIRCache::resolveCacheDir(globalCacheDir()) : "";

            if (cacheActive)
            {
                if (auto cached = ir::ModuleIRCache::load(cacheDir, contentHash, fileId))
                {
                    cached->moduleId = path;
                    cached->filePath = path;
                    cached->grammarId = grammarId;
                    return cached;
                }
            }

            std::shared_ptr<Program> prog;
            if (routeToPeg)
            {
                // A snippet that starts at line N (runtime interpolation): pad with
                // newlines so error and AST line numbers match the enclosing file.
                const std::string &text = directive.strippedSource;
                prog = opts.startLine > 1
                           ? peg_frontend::XellPegEngine::parse(std::string(static_cast<size_t>(opts.startLine - 1), '\n') + text,
                                                                xesyCfg, fileId, opts.filePath)
                           : peg_frontend::XellPegEngine::parse(text, xesyCfg, fileId, opts.filePath);
            }
            else
            {
                Lexer lexer(source, opts.startLine);
                auto tokens = lexer.tokenize();
                Parser parser(tokens, fileId);
                prog = std::make_shared<Program>(parser.parse());
            }

            auto moduleIR = std::make_shared<ir::ModuleIR>();
            moduleIR->moduleId = path;
            moduleIR->filePath = path;
            moduleIR->grammarId = grammarId;
            moduleIR->contentHash = contentHash;
            moduleIR->program = std::move(prog);
            ir::ModuleIRCache::extractMetadata(*moduleIR->program, moduleIR->exports, moduleIR->imports);

            if (cacheActive)
            {
                ir::ModuleIRCache::save(*moduleIR, cacheDir);
            }

            return moduleIR;
        }

        static std::shared_ptr<Program> parse(const std::string &source,
                                              const CompileOptions &opts = {})
        {
            return compileIR(source, opts)->program;
        }

        static std::shared_ptr<Program> parseLint(const std::string &source,
                                                  std::vector<CollectedParseError> &errors,
                                                  const CompileOptions &opts = {})
        {
            auto directive = dialect::parseGrammarDirective(source);
            if (routesToPeg(directive.found || !opts.grammarPath.empty(), opts))
            {
                try
                {
                    CompileOptions noCacheOpts = opts;
                    noCacheOpts.useCache = false;
                    return parse(source, noCacheOpts);
                }
                catch (const XellError &e)
                {
                    errors.push_back({e.line(), e.detail()});
                    return std::make_shared<Program>();
                }
            }

            uint32_t fileId = 0;
            if (opts.sourceMap)
            {
                const std::string &path = opts.filePath.empty() ? std::string("<unknown>") : opts.filePath;
                fileId = opts.sourceMap->registerFile(path, "default");
            }

            Lexer lexer(source, opts.startLine);
            auto tokens = lexer.tokenize();
            Parser parser(tokens, fileId);
            return std::make_shared<Program>(parser.parseLint(errors));
        }
    };

} // namespace xell
