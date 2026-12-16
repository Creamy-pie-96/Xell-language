// =============================================================================
// Xell — main entry point
// =============================================================================
//
// Usage:
//   xell                  Start the interactive REPL
//   xell <file.xel>       Execute a Xell script
//   xell --check [file]   Lint: shallow parse-only check (file or stdin)
//   xell --lint [file]    Alias for --check
//   xell --check-string <code>  Lint raw source string (no file I/O)
//   xell --dump-lang-meta [file]       Dump canonical or file-resolved language metadata as JSON
//   xell --gen_xesy [output.xesy]      Generate template mapping file
//   xell --terminal       Launch the Xell Terminal (SDL2 GUI)
//   xell --ide [path]     Launch the Xell IDE directly (SDL2 GUI)
//   xell --customize      Launch the color customizer web app
//   xell --kernel          Run as a JSON kernel for notebook integration
//   xell --version        Print version information
//   xell --help           Print usage help
//
// =============================================================================

#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <cstdlib>
#include <vector>
#include <map>
#include <set>
#include <regex>
#include <algorithm>
#include <filesystem>

#include "common/frontend_compiler.hpp"
#include "interpreter/interpreter.hpp"
#include "interpreter/debug_ipc.hpp"
#include "analyzer/static_analyzer.hpp"
#include "analyzer/symbol_collector.hpp"
#include "lib/errors/error.hpp"
#include "repl/repl.hpp"
#include "hash/hash_algorithm.hpp"
#include "common/dialect_convert.hpp"
#include "builtins/register_all.hpp"
#include "os/os.hpp"

// ---- Helpers ----------------------------------------------------------------

static std::string readFile(const std::string &path)
{
    std::ifstream f(path);
    if (!f.is_open())
    {
        std::cerr << "Error: Cannot open file '" << path << "'\n";
        std::exit(1);
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static void printVersion()
{
    std::cout << "Xell Language v0.1.0\n";
    std::cout << "A modern scripting language with crystal-clear syntax.\n";
}

static void printHelp()
{
    std::cout << "Usage:\n";
    std::cout << "  xell                  Start interactive REPL\n";
    std::cout << "  xell <file.xel>       Execute a Xell script\n";
    std::cout << "  xell -e \"<code>\"      Execute a Xell source string directly\n";
    std::cout << "  xell --check [file]   Lint: parse-only check (file or stdin)\n";
    std::cout << "  xell --lint [file]    Alias for --check\n";
    std::cout << "  xell --check-string <code>  Lint raw source string (no file I/O)\n";
    std::cout << "  xell --gen_xesy [output.xesy]\n";
    std::cout << "                        Generate a sectioned .xesy grammar template\n";
    std::cout << "  xell --legacy <file.xel>\n";
    std::cout << "                        Parse with the old hand-written parser instead of the\n";
    std::cout << "                        PEG grammar (files with @grammar always use PEG)\n";
    std::cout << "  xell --convert <file> [map.xesy]\n";
    std::cout << "                        Dialect file -> canonical Xell in place (keywords, operators,\n";
    std::cout << "                        block layout); drops the @grammar line\n";
    std::cout << "  xell --revert <file> <map.xesy>\n";
    std::cout << "                        Canonical (or other dialect) file -> the map's dialect in place;\n";
    std::cout << "                        adds @grammar \"map.xesy\"\n";
    std::cout << "  xell --cache-dir <dir> Override ModuleIR cache directory\n";
    std::cout << "  xell --no-cache       Disable ModuleIR disk caching\n";
    std::cout << "  xell --make_module <path> ...\n";
    std::cout << "                        Register modules & build .xell_meta + cache\n";
    std::cout << "  xell --make_module --update <path> ...\n";
    std::cout << "                        Update changed modules from hash & build .xell_meta + cache\n";
    std::cout << "  xell --terminal       Launch Xell Terminal (SDL2 GUI)\n";
    std::cout << "  xell --ide [path]     Launch Xell IDE directly (SDL2 GUI)\n";
    std::cout << "  xell --customize      Launch color customizer\n";
    std::cout << "  xell --kernel         Run as notebook kernel\n";
    std::cout << "  xell --version        Show version\n";
    std::cout << "  xell --help           Show this help\n";
}

// ---- xell --gen_xesy: generate sectioned .xesy grammar template -------------

static int genXesy(const std::string &outputPath = "")
{
    namespace fs = std::filesystem;

    std::string outFile = outputPath.empty() ? "dialect.xesy" : outputPath;

    // Add .xesy extension if not present
    if (fs::path(outFile).extension() != ".xesy")
        outFile += ".xesy";

    // Collect all canonical keyword names dynamically from the PEG grammar's keyword table.
    std::vector<std::string> keywords;
    for (const auto &kv : xell::peg_frontend::keywordRuleNames())
        keywords.push_back(kv.first);

    // Common builtins
    std::vector<std::string> builtins = {
        "print", "input", "exit", "len", "type", "str", "num",
        "typeof", "to_int", "to_float", "to_str",
        "push", "pop", "keys", "values", "range", "set", "has",
        "assert", "sort", "reverse", "slice", "join", "split",
        "map", "filter", "reduce", "contains", "index_of",
        "mkdir", "rm", "cp", "mv", "exists", "is_file", "is_dir",
        "ls", "read", "write", "append", "file_size",
        "cwd", "cd", "abspath", "basename", "dirname", "ext",
        "env_get", "env_set", "env_unset", "env_has",
        "run", "run_capture", "pid", "sleep",
        "floor", "ceil", "round", "abs", "mod", "sqrt", "pow",
        "sin", "cos", "tan", "log", "log10", "max", "min",
        "random", "random_int",
        "upper", "lower", "trim", "starts_with", "ends_with",
        "replace", "substr", "char_at"};

    std::ofstream out(outFile);
    if (!out.is_open())
    {
        std::cerr << "Error: Cannot create '" << outFile << "'\n";
        return 1;
    }

    out << "[Meta]\n";
    out << "dialect_name = \"My Custom Xell Dialect\"\n";
    out << "author = \"\"\n";
    out << "xell_version = \"0.1.0\"\n";
    out << "inherits = \"default\"\n";
    out << "layout = \"xell\"\n";
    out << "# block_start = \"begin\"   # xell layout only: words / symbols used\n";
    out << "# block_end = \"end\"       # in place of ':' and ';' (set both)\n";
    out << "version = \"1\"\n\n";

    out << "[KeyWords]\n";
    out << "# Uncomment and customize any canonical keyword below (word-boundary safe):\n";
    for (size_t i = 0; i < keywords.size(); i++)
    {
        out << "# " << keywords[i] << " = \"\"\n";
    }

    out << "\n[Operators]\n";
    out << "# Canonical operator symbol = dialect spelling (quote both sides), e.g. \"==\" = \"equals\"\n";
    for (const auto &kv : xell::peg_frontend::operatorRuleNames())
        out << "# \"" << kv.first << "\" = \"\"\n";

    out << "\n[PEG]\n";
    out << "# Add or override PEG rules using cpp-peglib syntax with { ast_name: CanonicalNode }\n";
    out << "# and semantic slot tags (e.g. slot_cond, slot_body, slot_else_body).\n";
    out << "# Example:\n";
    out << "# IfStmt <- SlotBody 'only if' SlotCond (KW_ELSE ':' SlotElseBody)? ';' { ast_name: IfStmt }\n";
    out.close();

    std::cout << "✓ Generated sectioned grammar template: " << outFile << "\n";
    std::cout << "  Customize [KeyWords] / [Operators] / [PEG], then add at the top of your .xel file:\n";
    std::cout << "    @grammar \"" << outFile << "\"\n";
    return 0;
}

// ---- xell --convert / --revert: source-to-source dialect conversion ----------
// Both rewrite the file in place through XellPegEngine::convertDialect, which
// changes keywords, operators and block layout only (comments, blank lines and
// strings are kept) and re-parses the result before anything is written.

static int convertDialectFile(const std::string &filePath, const std::string &mapArg, bool toCanonical)
{
    namespace fs = std::filesystem;
    std::ifstream in(filePath, std::ios::binary);
    if (!in.is_open())
    {
        std::cerr << "Error: Cannot open '" << filePath << "'\n";
        return 1;
    }
    std::string source((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();

    try
    {
        // Source dialect: the file's @grammar directive (if any), else canonical.
        auto directive = dialect::parseGrammarDirective(source);
        dialect::XesyConfig from;
        std::string body = source;
        if (directive.found)
        {
            std::string path = dialect::resolveXesyPath(filePath, directive.xesyPath);
            if (toCanonical && !mapArg.empty())
                path = mapArg;
            if (path.empty())
                throw xell::ModuleError("@grammar: no .xesy file found next to '" + filePath + "'", directive.lineIndex + 1);
            from = dialect::resolveXesyChain(path);
            // Drop the directive line itself (parseGrammarDirective blanked it).
            std::string stripped = directive.strippedSource;
            size_t ls = 0;
            for (int i = 0; i < directive.lineIndex && ls != std::string::npos; ++i)
            {
                ls = stripped.find('\n', ls);
                if (ls != std::string::npos)
                    ++ls;
            }
            if (ls != std::string::npos)
            {
                size_t le = stripped.find('\n', ls);
                stripped.erase(ls, le == std::string::npos ? std::string::npos : le - ls + 1);
            }
            body = stripped;
        }
        else if (toCanonical)
        {
            if (mapArg.empty())
            {
                std::cerr << "Error: '" << filePath << "' has no @grammar line; pass the dialect: xell --convert <file> <map.xesy>\n";
                return 1;
            }
            from = dialect::resolveXesyChain(mapArg);
        }

        dialect::XesyConfig to;
        if (!toCanonical)
        {
            if (mapArg.empty())
            {
                std::cerr << "Usage: xell --revert <file> <map.xesy>\n";
                return 1;
            }
            to = dialect::resolveXesyChain(mapArg);
        }

        std::string out = xell::peg_frontend::XellPegEngine::convertDialect(body, from, to, filePath);
        if (!toCanonical)
        {
            // Reference the map relative to the file, as @grammar resolves it.
            std::error_code ec;
            fs::path rel = fs::relative(fs::absolute(mapArg, ec), fs::absolute(filePath, ec).parent_path(), ec);
            std::string ref = (ec || rel.empty()) ? mapArg : rel.generic_string();
            out = "@grammar \"" + ref + "\"\n" + out;
        }

        std::ofstream o(filePath, std::ios::binary | std::ios::trunc);
        if (!o.is_open())
        {
            std::cerr << "Error: Cannot write '" << filePath << "'\n";
            return 1;
        }
        o << out;
        std::cout << (toCanonical ? "✓ Converted to canonical Xell: " : "✓ Converted to dialect: ") << filePath << "\n";
        return 0;
    }
    catch (const xell::XellError &e)
    {
        std::cerr << filePath << ": " << e.what() << "\n";
        return 1;
    }
}

// ---- Trace variables for a file (run with TraceCollector, output JSON) ------

static std::string resolveExecutionCwd(const std::string &path,
                                       const std::string &sourceDirOverride)
{
    std::error_code ec;
    if (!sourceDirOverride.empty())
    {
        auto p = std::filesystem::absolute(std::filesystem::path(sourceDirOverride), ec);
        if (!ec)
            return p.string();
        return sourceDirOverride;
    }

    auto absPath = std::filesystem::absolute(std::filesystem::path(path), ec);
    if (ec)
        return "";
    return absPath.parent_path().string();
}

struct ScopedWorkingDirectory
{
    std::filesystem::path oldPath;
    bool changed = false;

    explicit ScopedWorkingDirectory(const std::string &targetDir)
    {
        if (targetDir.empty())
            return;
        std::error_code ec;
        oldPath = std::filesystem::current_path(ec);
        if (ec)
            return;
        std::filesystem::current_path(std::filesystem::path(targetDir), ec);
        if (!ec)
            changed = true;
    }

    ~ScopedWorkingDirectory()
    {
        if (!changed)
            return;
        std::error_code ec;
        std::filesystem::current_path(oldPath, ec);
    }
};

static int traceFile(const std::string &path, const std::string &sourceDirOverride = "")
{
    std::string source = readFile(path);

    ScopedWorkingDirectory cwdGuard(resolveExecutionCwd(path, sourceDirOverride));

    xell::Interpreter interpreter;
    xell::TraceCollector tracer;
    tracer.enabled = true;
    interpreter.setTraceCollector(&tracer);

    try
    {
        auto program = xell::FrontendCompiler::parse(
            source, xell::CompileOptions{path, "", false, 1, &interpreter.sourceMap()});

        if (!sourceDirOverride.empty())
        {
            std::string syntheticPath = sourceDirOverride;
            if (syntheticPath.back() != '/')
                syntheticPath += '/';
            syntheticPath += std::filesystem::path(path).filename().string();
            interpreter.setSourceFile(syntheticPath);
        }
        else
        {
            interpreter.setSourceFile(path);
        }
        interpreter.setIsMainFile(true);
        interpreter.run(program);
    }
    catch (const xell::XellError &e)
    {
        std::cerr << e.what() << "\n";
        // Still output whatever trace we collected before the error
    }
    catch (const std::exception &e)
    {
        std::cerr << "Fatal error: " << e.what() << "\n";
    }

    // Output trace entries as JSON array to stdout
    const auto &entries = tracer.entries();
    std::cout << "[";
    for (size_t i = 0; i < entries.size(); i++)
    {
        if (i > 0)
            std::cout << ",";
        std::cout << entries[i].toJSON();
    }
    std::cout << "]\n";
    return 0;
}

// ---- Debug a file with IPC step-through -----------------------------------
// Starts a DebugServer (Unix socket), prints the socket path to stderr,
// then runs the file. The IDE connects to the socket for step/continue/etc.

static int debugFile_exec(const std::string &path, const std::string &sourceDirOverride = "")
{
    std::string source = readFile(path);

    ScopedWorkingDirectory cwdGuard(resolveExecutionCwd(path, sourceDirOverride));

    xell::Interpreter interpreter;
    interpreter.setStreamOutput(true);

    // Create tracer with debug IPC
    xell::TraceCollector tracer;
    tracer.enabled = true; // Start with tracing on for debug mode

    xell::DebugServer debugServer;
    std::string socketPath = debugServer.start(getpid());
    if (socketPath.empty())
    {
        std::cerr << "[debug] Failed to create debug socket\n";
        return 1;
    }

    // Print socket path for the IDE to connect to.
    // Format: XELL_DEBUG_SOCKET:<path>
    std::cerr << "XELL_DEBUG_SOCKET:" << socketPath << "\n";
    std::cerr.flush();

    // Wait for the IDE client to connect before proceeding.
    // This ensures the first statement pause can actually send state to the IDE.
    {
        int waitMs = 0;
        const int maxWaitMs = 30000; // 30 seconds max
        const int intervalMs = 50;
        while (!debugServer.acceptIfReady() && waitMs < maxWaitMs)
        {
            usleep(intervalMs * 1000);
            waitMs += intervalMs;
        }
        if (!debugServer.isConnected())
        {
            std::cerr << "[debug] No IDE client connected within " << maxWaitMs << "ms\n";
            debugServer.shutdown();
            return 1;
        }
    }

    tracer.debugIPC = &debugServer;
    interpreter.setTraceCollector(&tracer);

    // Start stepping immediately — the first statement will pause
    tracer.stepping = true;

    try
    {
        auto program = xell::FrontendCompiler::parse(
            source, xell::CompileOptions{path, "", false, 1, &interpreter.sourceMap()});

        if (!sourceDirOverride.empty())
        {
            std::string syntheticPath = sourceDirOverride;
            if (syntheticPath.back() != '/')
                syntheticPath += '/';
            syntheticPath += std::filesystem::path(path).filename().string();
            interpreter.setSourceFile(syntheticPath);
        }
        else
        {
            interpreter.setSourceFile(path);
        }
        interpreter.setIsMainFile(true);
        interpreter.run(program);

        // Send finished state to IDE
        if (debugServer.isConnected())
        {
            debugServer.send(xell::DebugIPC::buildStateJSON("finished", -1, tracer.currentSequence(), 0));
        }
    }
    catch (const xell::XellError &e)
    {
        std::cerr << e.what() << "\n";
        if (debugServer.isConnected())
        {
            debugServer.send(xell::DebugIPC::buildEventJSON("error", e.what()));
        }
    }
    catch (const std::exception &e)
    {
        std::cerr << "Fatal error: " << e.what() << "\n";
    }

    // Output trace as JSON to stdout (for IDE post-run analysis)
    const auto &entries = tracer.entries();
    std::cout << "[";
    for (size_t i = 0; i < entries.size(); i++)
    {
        if (i > 0)
            std::cout << ",";
        std::cout << entries[i].toJSON();
    }
    std::cout << "]\n";

    // Give the IDE a moment to read the "finished" message before closing the socket
    usleep(100000); // 100ms

    debugServer.shutdown();
    return 0;
}

// ---- Execute a file ---------------------------------------------------------

static int executeFile(const std::string &path, const std::vector<std::string> &cliArgs = {},
                       const std::string &sourceDirOverride = "")
{
    std::string source = readFile(path);

    ScopedWorkingDirectory cwdGuard(resolveExecutionCwd(path, sourceDirOverride));

    xell::Interpreter interpreter;
    // Enable streaming output: print() writes to stdout immediately
    // so output appears in real time, interleaved with input() prompts.
    interpreter.setStreamOutput(true);

    // Attach a TraceCollector so @debug/@breakpoint/@watch etc. can activate
    // (enabled defaults to false — @debug on in user code will flip it)
    xell::TraceCollector tracer;
    interpreter.setTraceCollector(&tracer);

    try
    {
        auto program = xell::FrontendCompiler::parse(
            source, xell::CompileOptions{path, "", false, 1, &interpreter.sourceMap()});

        // When running from a temp file (e.g. IDE's Ctrl+Enter / Ctrl+D),
        // use --source-dir to resolve modules from the original project
        // directory instead of /tmp/xell/.
        if (!sourceDirOverride.empty())
        {
            // Build a synthetic path in the original directory so that
            // module resolution finds sibling .xel files correctly.
            std::string syntheticPath = sourceDirOverride;
            if (syntheticPath.back() != '/')
                syntheticPath += '/';
            syntheticPath += std::filesystem::path(path).filename().string();
            interpreter.setSourceFile(syntheticPath);
        }
        else
        {
            interpreter.setSourceFile(path);
        }
        interpreter.setIsMainFile(true);
        interpreter.setCliArgs(cliArgs);
        interpreter.run(program);

        // print() already wrote to stdout in real time, no drain needed.

        return 0;
    }
    catch (const xell::ExitSignal &e)
    {
        return e.code;
    }
    catch (const xell::XellError &e)
    {
        // Print traceback if the call stack is non-empty
        std::string tb = interpreter.formatTraceback(e.line());
        if (!tb.empty())
            std::cerr << tb;
        std::cerr << e.what() << "\n";
        return 1;
    }
    catch (const std::exception &e)
    {
        std::cerr << "Fatal error: " << e.what() << "\n";
        return 2;
    }
}

// ---- Lint / check a file for errors (shallow: lex + parse only) -----------

static std::string readStdin()
{
    std::ostringstream ss;
    ss << std::cin.rdbuf();
    return ss.str();
}

static int lintSource(const std::string &source, const std::string &sourceDir = "",
                      bool emitSymbols = false, const std::string &filePath = "")
{
    // Shallow check: lex + parse (with recovery) + static analysis — no execution.
    // This is fast and safe for the LSP to call on every keystroke.
    int exitCode = 0;

    // --- Step 1 & 2: Lex & Parse with error recovery ---
    std::vector<xell::CollectedParseError> parseErrors;
    std::shared_ptr<xell::Program> program;
    try
    {
        xell::CompileOptions opts;
        opts.filePath = filePath;
        program = xell::FrontendCompiler::parseLint(source, parseErrors, opts);
    }
    catch (const xell::XellError &e)
    {
        std::cerr << e.what() << "\n";
        return 1;
    }

    // Emit parse errors
    for (auto &pe : parseErrors)
    {
        std::cerr << "[XELL ERROR] Line " << pe.line
                  << " \xe2\x80\x94 ParseError: " << pe.message << "\n";
        exitCode = 1;
    }

    // --- Step 3: Static analysis on the partial AST ---
    xell::StaticAnalyzer analyzer;
    if (!sourceDir.empty())
        analyzer.setSourceDir(sourceDir);
    auto diagnostics = analyzer.analyze(*program);

    for (auto &d : diagnostics)
    {
        std::string prefix;
        if (d.severity == "error")
        {
            prefix = "[XELL ERROR]";
            exitCode = 1;
        }
        else if (d.severity == "warning")
            prefix = "[XELL WARNING]";
        else
            prefix = "[XELL HINT]";

        std::cerr << prefix << " Line " << d.line
                  << " \xe2\x80\x94 " << d.message << "\n";
    }

    // --- Step 4 (optional): Emit symbols as JSON on stdout ---
    if (emitSymbols)
    {
        xell::SymbolCollector collector;
        auto symbols = collector.collect(*program);

        // Inject module exports discovered by the static analyzer
        // (these come from resolved imports, not the current file's AST)
        auto &modExports = analyzer.getModuleExports();
        auto &modFiles = analyzer.getModuleFileMap();
        for (auto &[modName, members] : modExports)
        {
            // Look up the source file for this module
            std::string srcFile;
            auto fIt = modFiles.find(modName);
            if (fIt != modFiles.end())
                srcFile = fIt->second;

            for (auto &member : members)
            {
                // Only add if not already present from the local AST
                bool found = false;
                for (auto &s : symbols)
                    if (s.name == member.name && s.parentScope == modName)
                    {
                        found = true;
                        break;
                    }
                if (!found)
                {
                    xell::SymbolInfo sym;
                    sym.name = member.name;
                    // Map kind string to SymbolKind
                    if (member.kind == "function")
                        sym.kind = xell::SymbolKind::Method;
                    else if (member.kind == "class")
                        sym.kind = xell::SymbolKind::Class;
                    else if (member.kind == "struct")
                        sym.kind = xell::SymbolKind::Struct;
                    else if (member.kind == "enum")
                        sym.kind = xell::SymbolKind::Enum;
                    else if (member.kind == "interface")
                        sym.kind = xell::SymbolKind::Interface;
                    else if (member.kind == "module")
                        sym.kind = xell::SymbolKind::Module;
                    else
                        sym.kind = xell::SymbolKind::Variable;
                    sym.line = member.line;
                    sym.detail = modName + "->" + member.name;
                    sym.parentScope = modName;
                    // Prefer per-export sourceFile (for nested modules), fall back to module-level
                    sym.sourceFile = !member.sourceFile.empty() ? member.sourceFile : srcFile;
                    symbols.push_back(sym);
                }
            }
        }

        std::cout << xell::SymbolCollector::toJSON(symbols) << "\n";
    }

    return exitCode;
}

static int dumpLangMeta(const std::string &targetPath)
{
    namespace fs = std::filesystem;

    if (!targetPath.empty())
    {
        try
        {
            std::string absTarget = fs::absolute(targetPath).string();
            dialect::XesyConfig cfg;
            std::string resolvedXesy;
            bool hasCustom = false;

            if (absTarget.size() >= 5 && absTarget.substr(absTarget.size() - 5) == ".xesy")
            {
                resolvedXesy = absTarget;
                cfg = dialect::resolveXesyChain(resolvedXesy);
                hasCustom = true;
            }
            else
            {
                std::string source = readFile(absTarget);
                auto gd = dialect::parseGrammarDirective(source);
                if (gd.found)
                {
                    resolvedXesy = dialect::resolveXesyPath(absTarget, gd.xesyPath);
                    if (!resolvedXesy.empty() && fs::exists(resolvedXesy))
                    {
                        cfg = dialect::resolveXesyChain(resolvedXesy);
                        hasCustom = true;
                    }
                    else
                    {
                        std::cerr << "Error: Cannot resolve .xesy grammar '" << gd.xesyPath
                                  << "' from '" << absTarget << "'\n";
                        return 1;
                    }
                }
            }

            std::cout << "{\n";
            std::cout << "  \"file\": " << xell::json::detail::escapeString(absTarget) << ",\n";
            std::cout << "  \"has_custom_grammar\": " << (hasCustom ? "true" : "false") << ",\n";
            std::cout << "  \"xesy_path\": " << xell::json::detail::escapeString(resolvedXesy) << ",\n";
            std::cout << "  \"meta\": {\n";
            std::cout << "    \"dialect_name\": " << xell::json::detail::escapeString(cfg.meta.dialectName) << ",\n";
            std::cout << "    \"inherits\": " << xell::json::detail::escapeString(cfg.meta.inherits) << ",\n";
            std::cout << "    \"layout\": " << xell::json::detail::escapeString(cfg.meta.layout.empty() ? "xell" : cfg.meta.layout) << ",\n";
            std::cout << "    \"content_hash\": " << xell::json::detail::escapeString(cfg.contentHash) << "\n";
            std::cout << "  },\n";
            std::cout << "  \"keywords\": {\n";
            bool first = true;
            for (const auto &[canon, custom] : cfg.keywords)
            {
                if (!first)
                    std::cout << ",\n";
                first = false;
                std::cout << "    " << xell::json::detail::escapeString(canon) << ": "
                          << xell::json::detail::escapeString(custom);
            }
            std::cout << "\n  },\n";
            std::cout << "  \"custom_to_canonical\": {\n";
            first = true;
            for (const auto &[canon, custom] : cfg.keywords)
            {
                if (custom.empty())
                    continue;
                if (!first)
                    std::cout << ",\n";
                first = false;
                std::cout << "    " << xell::json::detail::escapeString(custom) << ": "
                          << xell::json::detail::escapeString(canon);
            }
            std::cout << "\n  }\n";
            std::cout << "}\n";
            return 0;
        }
        catch (const xell::XellError &e)
        {
            std::cerr << e.what() << "\n";
            return 1;
        }
    }

    // Canonical metadata directly from C++ compiler & builtin tables
    xell::BuiltinTable activeBuiltins, allBuiltins;
    xell::ModuleRegistry registry;
    std::vector<std::string> dummyOut;
    xell::ShellState dummyShell;
    xell::registerBuiltinsWithModules(activeBuiltins, allBuiltins, registry, dummyOut, dummyShell);

    const auto &kwRules = xell::peg_frontend::keywordRuleNames();
    std::vector<std::string> operators = {
        "+", "-", "*", "/", "%", "**", "++", "--",
        "=", "+=", "-=", "*=", "/=", "%=",
        "==", "!=", "<", ">", "<=", ">=",
        "&&", "||", "|>", "->", "=>", "$", "@", "~"};

    std::cout << "{\n";
    std::cout << "  \"keywords\": {\n";
    {
        bool first = true;
        for (const auto &[kw, rule] : kwRules)
        {
            if (!first)
                std::cout << ",\n";
            first = false;
            std::cout << "    " << xell::json::detail::escapeString(kw) << ": { \"rule\": "
                      << xell::json::detail::escapeString(rule) << " }";
        }
    }
    std::cout << "\n  },\n";

    std::cout << "  \"builtins\": {\n";
    {
        auto modNames = registry.allModuleNames();
        bool firstMod = true;
        for (const auto &mod : modNames)
        {
            if (!firstMod)
                std::cout << ",\n";
            firstMod = false;
            auto fns = registry.moduleFunctions(mod);
            std::sort(fns.begin(), fns.end());
            std::cout << "    " << xell::json::detail::escapeString(mod) << ": {\n";
            std::cout << "      \"tier2\": " << (registry.isTier2(mod) ? "true" : "false") << ",\n";
            std::cout << "      \"functions\": [";
            for (size_t i = 0; i < fns.size(); ++i)
            {
                if (i > 0)
                    std::cout << ", ";
                std::cout << xell::json::detail::escapeString(fns[i]);
            }
            std::cout << "]\n    }";
        }
    }
    std::cout << "\n  },\n";

    std::cout << "  \"operators\": [";
    for (size_t i = 0; i < operators.size(); ++i)
    {
        if (i > 0)
            std::cout << ", ";
        std::cout << xell::json::detail::escapeString(operators[i]);
    }
    std::cout << "]\n";
    std::cout << "}\n";
    return 0;
}

static int checkFile(const std::string &path, bool emitSymbols = false)
{
    std::string source = readFile(path);
    // Always resolve to absolute path first so parent_path is never empty
    std::string absPath = std::filesystem::absolute(path).string();
    std::string dir = std::filesystem::path(absPath).parent_path().string();
    return lintSource(source, dir, emitSymbols, absPath);
}

static int checkStdin(bool emitSymbols = false)
{
    // For stdin, try to use CWD as source dir for import resolution
    std::error_code cwdEc;
    std::string dir = std::filesystem::current_path(cwdEc).string();
    return lintSource(readStdin(), dir, emitSymbols);
}

// ---- Launch the color customizer -------------------------------------------

static int launchCustomizer()
{
    std::vector<std::string> searchPaths = {
        // Relative to CWD (dev mode)
        "Extensions/xell-vscode/color_customizer/customizer_server.py",
        "../Extensions/xell-vscode/color_customizer/customizer_server.py",
        "../../Extensions/xell-vscode/color_customizer/customizer_server.py",
        // System-wide install locations
        "/usr/local/share/xell/color_customizer/customizer_server.py",
        "/usr/share/xell/color_customizer/customizer_server.py",
    };

    // Also check ~/.local/share/xell and XELL_HOME
    const char *home = std::getenv("HOME");
    if (home)
    {
        searchPaths.insert(searchPaths.begin(),
                           std::string(home) + "/.local/share/xell/color_customizer/customizer_server.py");
    }

    // Also check XELL_HOME environment variable
    const char *xellHome = std::getenv("XELL_HOME");
    if (xellHome)
    {
        searchPaths.insert(searchPaths.begin(),
                           std::string(xellHome) + "/Extensions/xell-vscode/color_customizer/customizer_server.py");
    }

    std::string serverPath;
    for (auto &p : searchPaths)
    {
        std::ifstream f(p);
        if (f.good())
        {
            serverPath = p;
            break;
        }
    }

    if (serverPath.empty())
    {
        std::cerr << "Error: Cannot find customizer_server.py\n";
        std::cerr << "Set XELL_HOME to your Xell project root, or run from the project directory.\n";
        return 1;
    }

    std::cout << "🎨 Launching Xell Color Customizer...\n";
    std::cout << "   Server: " << serverPath << "\n";

    // Launch Python server
    std::string cmd = "python3 \"" + serverPath + "\"";
    return std::system(cmd.c_str());
}

// ---- Launch the Xell Terminal / IDE (SDL2 GUI) -----------------------------

static int launchTerminal(bool ideMode = false, const std::string &targetPath = "")
{
    // Search for the xell-terminal binary in known locations
    std::vector<std::string> searchPaths;
#ifdef _WIN32
    const std::string exeName = "xell-terminal.exe";
#else
    const std::string exeName = "xell-terminal";
#endif

    // Next to the running xell binary (installed setups keep them together),
    // and the dev tree layout relative to it (build/xell -> xell-terminal/build).
    {
        std::filesystem::path self = xell::os::executable_path();
        if (!self.empty())
        {
            auto dir = self.parent_path();
            searchPaths.push_back((dir / exeName).string());
            searchPaths.push_back((dir.parent_path() / "xell-terminal" / "build" / exeName).string());
            searchPaths.push_back((dir.parent_path() / "xell-terminal" / "build" / "Release" / exeName).string());
        }
    }

    const char *xellHome = std::getenv("XELL_HOME");
    if (xellHome)
    {
        searchPaths.push_back(std::string(xellHome) + "/xell-terminal/build/xell-terminal");
        searchPaths.push_back(std::string(xellHome) + "/xell-terminal/build_release/xell-terminal");
    }

    const char *home = std::getenv("HOME");

    // Check $HOME/.local/bin (local install)
    if (home)
        searchPaths.push_back(std::string(home) + "/.local/bin/xell-terminal");

    // System install locations
    searchPaths.push_back("/usr/local/bin/xell-terminal");
    searchPaths.push_back("/usr/bin/xell-terminal");

    // Development mode — relative to CWD
    searchPaths.push_back("xell-terminal/build/xell-terminal");
    searchPaths.push_back("xell-terminal/build_release/xell-terminal");
    searchPaths.push_back("../xell-terminal/build/xell-terminal");

    std::string terminalPath;
    for (auto &p : searchPaths)
    {
        std::ifstream f(p);
        if (f.good())
        {
            terminalPath = p;
            break;
        }
    }

    if (terminalPath.empty())
    {
        std::cerr << "Error: Cannot find xell-terminal binary.\n";
        std::cerr << "Install it with: ./install.sh\n";
        std::cerr << "Or build it manually: cd xell-terminal && mkdir -p build && cd build && cmake .. && make\n";
        std::cerr << "Requires SDL2: sudo apt install libsdl2-dev libsdl2-ttf-dev\n";
        return 1;
    }

    std::cout << (ideMode ? "🖥️  Launching Xell IDE...\n" : "🖥️  Launching Xell Terminal...\n");
    std::cout << "   Binary: " << terminalPath << "\n";

    // Started directly (no shell), so paths need no quoting on any OS.
    std::vector<std::string> argv = {terminalPath};
    if (ideMode)
    {
        argv.push_back("--ide");
        if (!targetPath.empty())
            argv.push_back(targetPath);
    }
    return xell::os::run_argv(argv);
}

// ---- JSON Kernel mode (for notebook integration) ---------------------------

static int runKernel()
{
    // Disable stdout buffering so each line is flushed immediately
    std::cout << std::unitbuf;

    // Signal that the kernel is ready
    std::cout << "{\"status\":\"kernel_ready\",\"version\":\"0.1.0\"}" << std::endl;

    xell::Interpreter interpreter;
    int executionCount = 0;

    std::string line;
    while (std::getline(std::cin, line))
    {
        if (line.empty())
            continue;

        xell::json::Value req;
        try
        {
            req = xell::json::parse(line);
        }
        catch (const xell::json::ParseError &e)
        {
            xell::json::Object errResp;
            errResp["status"] = "error";
            errResp["stderr"] = std::string("JSON parse error: ") + e.what();
            std::cout << xell::json::stringify(errResp) << std::endl;
            continue;
        }

        std::string action = req.getString("action");

        if (action == "shutdown")
        {
            xell::json::Object resp;
            resp["status"] = "shutdown";
            std::cout << xell::json::stringify(resp) << std::endl;
            break;
        }

        if (action == "reset")
        {
            interpreter.reset();
            executionCount = 0;
            xell::json::Object resp;
            resp["message"] = "Kernel reset";
            resp["status"] = "ok";
            std::cout << xell::json::stringify(resp) << std::endl;
            continue;
        }

        if (action == "execute")
        {
            std::string cellId = req.getString("cell_id");
            std::string code = req.getString("code");
            executionCount++;

            std::string stdoutStr;
            std::string stderrStr;
            std::string resultStr;
            std::string status = "ok";

            try
            {
                interpreter.setInputHook([&cellId](const std::string &prompt) -> std::string
                                         {
                    xell::json::Object reqMsg;
                    reqMsg["status"] = "input_request";
                    reqMsg["cell_id"] = cellId;
                    reqMsg["prompt"] = prompt;
                    std::cout << xell::json::stringify(reqMsg) << std::endl;

                    std::string replyLine;
                    while (std::getline(std::cin, replyLine))
                    {
                        if (replyLine.empty())
                            continue;
                        try
                        {
                            auto reply = xell::json::parse(replyLine);
                            std::string act = reply.getString("action");
                            if (act == "input_reply")
                                return reply.getString("text");
                            if (act == "shutdown")
                                std::exit(0);
                        }
                        catch (...)
                        {
                            return replyLine;
                        }
                    }
                    return ""; });

                auto program = xell::FrontendCompiler::parse(
                    code, xell::CompileOptions{"<kernel>", "", false, 1, &interpreter.sourceMap()});

                interpreter.run(program);
                interpreter.setInputHook(nullptr);

                // Collect output from print() calls
                const auto &output = interpreter.output();
                for (const auto &ln : output)
                {
                    if (!stdoutStr.empty())
                        stdoutStr += "\n";
                    stdoutStr += ln;
                }
                interpreter.clearOutput();
            }
            catch (const xell::XellError &e)
            {
                interpreter.setInputHook(nullptr);
                stderrStr = e.what();
                status = "error";
                interpreter.clearOutput();
            }
            catch (const std::exception &e)
            {
                interpreter.setInputHook(nullptr);
                stderrStr = std::string("Fatal: ") + e.what();
                status = "error";
                interpreter.clearOutput();
            }

            xell::json::Object resp;
            resp["cell_id"] = cellId;
            resp["execution_count"] = executionCount;
            resp["result"] = resultStr;
            resp["status"] = status;
            resp["stderr"] = stderrStr;
            resp["stdout"] = stdoutStr;
            std::cout << xell::json::stringify(resp) << std::endl;
            continue;
        }

        // Unknown action
        xell::json::Object resp;
        resp["status"] = "error";
        resp["stderr"] = "Unknown action: " + action;
        std::cout << xell::json::stringify(resp) << std::endl;
    }

    return 0;
}

// ---- xell --make_module: register modules and build metadata ----------------

// Collect all module definitions from a parsed AST
// Module info with full hierarchy for .xell_meta
struct ModuleInfo
{
    std::string name;
    std::vector<std::string> exports;
    std::vector<ModuleInfo> submodules;
};

static void collectModuleDefs(const xell::Stmt *stmt,
                              std::vector<ModuleInfo> &modules)
{
    if (auto *mod = dynamic_cast<const xell::ModuleDef *>(stmt))
    {
        ModuleInfo info;
        info.name = mod->name;

        for (const auto &s : mod->body)
        {
            if (auto *ed = dynamic_cast<const xell::ExportDecl *>(s.get()))
            {
                if (auto *fn = dynamic_cast<const xell::FnDef *>(ed->declaration.get()))
                    info.exports.push_back(fn->name);
                else if (auto *st = dynamic_cast<const xell::StructDef *>(ed->declaration.get()))
                    info.exports.push_back(st->name);
                else if (auto *cls = dynamic_cast<const xell::ClassDef *>(ed->declaration.get()))
                    info.exports.push_back(cls->name);
                else if (auto *a = dynamic_cast<const xell::Assignment *>(ed->declaration.get()))
                    info.exports.push_back(a->name);
                else if (auto *im = dynamic_cast<const xell::ImmutableBinding *>(ed->declaration.get()))
                    info.exports.push_back(im->name);
                else if (auto *nm = dynamic_cast<const xell::ModuleDef *>(ed->declaration.get()))
                {
                    info.exports.push_back(nm->name);
                    // Also collect as submodule
                    std::vector<ModuleInfo> nested;
                    collectModuleDefs(nm, nested);
                    if (!nested.empty())
                        info.submodules.push_back(nested[0]);
                }
            }
            else
            {
                // Check for non-exported nested modules too
                std::vector<ModuleInfo> nested;
                collectModuleDefs(s.get(), nested);
                for (auto &n : nested)
                    info.submodules.push_back(std::move(n));
            }
        }
        modules.push_back(std::move(info));
    }
}

// Helper to write ModuleInfo as JSON with proper submodule hierarchy
static void writeModuleJson(std::ostream &out, const ModuleInfo &mod,
                            const std::string &fileName, const std::string &hash,
                            const std::string &convertXesy,
                            int indent)
{
    using xell::json::detail::escapeString;
    std::string pad(indent, ' ');
    out << pad << escapeString(mod.name) << ": {\n";
    out << pad << "  \"file\": " << escapeString(fileName) << ",\n";
    out << pad << "  \"hash\": " << escapeString(hash) << ",\n";
    if (!convertXesy.empty())
        out << pad << "  \"convert\": " << escapeString(convertXesy) << ",\n";
    out << pad << "  \"exports\": [";
    for (size_t i = 0; i < mod.exports.size(); i++)
    {
        if (i)
            out << ", ";
        out << escapeString(mod.exports[i]);
    }
    out << "],\n";
    out << pad << "  \"submodules\": {";
    if (mod.submodules.empty())
    {
        out << "}";
    }
    else
    {
        out << "\n";
        for (size_t i = 0; i < mod.submodules.size(); i++)
        {
            if (i)
                out << ",\n";
            // Submodules share the same file and hash
            writeModuleJson(out, mod.submodules[i], fileName, hash, convertXesy, indent + 4);
        }
        out << "\n"
            << pad << "  }";
    }
    out << "\n"
        << pad << "}";
}

static int makeModule(int argc, char *argv[])
{
    namespace fs = std::filesystem;

    bool updateMode = false;
    std::vector<std::string> targets;

    for (int i = 2; i < argc; i++)
    {
        std::string arg = argv[i];
        if (arg == "--update")
            updateMode = true;
        else
            targets.push_back(arg);
    }

    if (targets.empty())
    {
        std::cerr << "Usage: xell --make_module [--update] <file.xel|directory> ...\n";
        return 1;
    }

    // Expand targets: directories → all .xel/.xell files in them
    std::vector<std::string> files;
    for (const auto &t : targets)
    {
        fs::path p(t);
        if (fs::is_directory(p))
        {
            for (auto &entry : fs::recursive_directory_iterator(p))
            {
                if (entry.is_regular_file())
                {
                    auto ext = entry.path().extension().string();
                    if (ext == ".xel" || ext == ".xell")
                        files.push_back(entry.path().string());
                }
            }
        }
        else if (fs::exists(p))
        {
            files.push_back(p.string());
        }
        else
        {
            std::cerr << "Warning: '" << t << "' not found, skipping.\n";
        }
    }

    if (files.empty())
    {
        std::cerr << "No .xel or .xell files found.\n";
        return 1;
    }

    // Group files by directory for .xell_meta generation
    std::map<std::string, std::vector<std::string>> dirFiles;
    for (const auto &f : files)
    {
        fs::path dir = fs::path(f).parent_path();
        if (dir.empty())
            dir = ".";
        dirFiles[dir.string()].push_back(f);
    }

    int totalModules = 0;

    for (auto &[dir, dirFileList] : dirFiles)
    {
        // In update mode, load existing .xell_meta to preserve unchanged entries
        std::map<std::string, xell::json::Value> preservedModules;
        std::set<std::string> skippedFiles;
        std::set<std::string> changedFiles;

        if (updateMode)
        {
            fs::path metaPath = fs::path(dir) / ".xell_meta";
            if (fs::exists(metaPath))
            {
                std::ifstream mf(metaPath);
                std::string existingMeta((std::istreambuf_iterator<char>(mf)),
                                         std::istreambuf_iterator<char>());

                try
                {
                    auto root = xell::json::parse(existingMeta);
                    if (root.isObject() && root.has("modules") && root["modules"].isObject())
                    {
                        for (const auto &pair : root["modules"].asObject())
                        {
                            preservedModules[pair.first] = pair.second;
                        }
                    }
                }
                catch (const xell::json::ParseError &)
                {
                }
            }
        }

        // Track newly processed modules
        struct ProcessedModule
        {
            std::string jsonFragment;
            std::string name;
        };
        std::vector<ProcessedModule> newModules;

        for (const auto &filePath : dirFileList)
        {
            // Read source
            std::string source = readFile(filePath);
            std::string relFile = fs::path(filePath).filename().string();

            // Detect & record @grammar directive info
            auto gramDir = dialect::parseGrammarDirective(source);
            std::string convertXesy;
            std::string hashInput = source;
            if (gramDir.found)
            {
                std::string resolvedXesy = dialect::resolveXesyPath(filePath, gramDir.xesyPath);
                if (!resolvedXesy.empty() && fs::exists(resolvedXesy))
                {
                    convertXesy = fs::path(resolvedXesy).filename().string();
                    hashInput += "\n---xesy---\n" + readFile(resolvedXesy);
                }
            }
            std::string hash = xell::hash::sha256_string(hashInput);

            // Check update mode — skip if .xell_meta already has matching combined hash
            if (updateMode)
            {
                bool matched = false;
                for (const auto &[modName, modVal] : preservedModules)
                {
                    (void)modName;
                    if (modVal.getString("file") == relFile && modVal.getString("hash") == hash)
                    {
                        matched = true;
                        break;
                    }
                }
                if (matched)
                {
                    std::cout << "  ⏭  " << filePath << " (unchanged)\n";
                    skippedFiles.insert(relFile);
                    continue;
                }
            }

            changedFiles.insert(relFile);

            // Parse
            try
            {
                auto program = xell::FrontendCompiler::parse(
                    source, xell::CompileOptions{filePath});

                // Collect module definitions with hierarchy
                std::vector<ModuleInfo> modules;
                for (const auto &stmt : program->statements)
                    collectModuleDefs(stmt.get(), modules);

                for (const auto &mod : modules)
                {
                    std::ostringstream fragment;
                    writeModuleJson(fragment, mod, relFile, hash, convertXesy, 4);
                    newModules.push_back({fragment.str(), mod.name});

                    totalModules++;
                    std::cout << "  \xe2\x9c\x93 " << mod.name << " (from " << relFile << ")\n";
                }
            }
            catch (const xell::XellError &e)
            {
                std::cerr << "  ✗ Error in " << filePath << ": " << e.what() << "\n";
            }
        }

        // Build .xell_meta — merge preserved entries with new entries
        std::ostringstream meta;
        meta << "{\n";
        meta << "  \"xell_meta_version\": 1,\n";
        meta << "  \"directory\": " << xell::json::detail::escapeString(dir) << ",\n";
        meta << "  \"modules\": {\n";

        bool firstModule = true;

        // First: add preserved entries from unchanged files
        // (skip any module whose file was changed — those get fresh entries)
        if (updateMode && !skippedFiles.empty())
        {
            for (auto &[modName, modVal] : preservedModules)
            {
                // Check if this module came from a changed file
                std::string modFile = modVal.getString("file");
                if (changedFiles.count(modFile) > 0)
                    continue;

                if (!firstModule)
                    meta << ",\n";
                firstModule = false;
                meta << "    \"" << modName << "\": " << xell::json::stringify(modVal, 4);
            }
        }

        // Then: add newly processed modules
        for (auto &mod : newModules)
        {
            if (!firstModule)
                meta << ",\n";
            firstModule = false;
            meta << mod.jsonFragment;
        }

        meta << "\n  }\n}\n";

        // Write .xell_meta
        std::string metaPath = (fs::path(dir) / ".xell_meta").string();
        std::ofstream metaFile(metaPath);
        metaFile << meta.str();
        std::cout << "  📝 Wrote " << metaPath << "\n";
    }

    std::cout << "\n✅ Registered " << totalModules << " module(s) from " << files.size() << " file(s).\n";
    return 0;
}

// ---- Main -------------------------------------------------------------------

int main(int argc, char *argv[])
{
    std::vector<char *> filteredArgv;
    filteredArgv.push_back(argv[0]);
    for (int i = 1; i < argc; ++i)
    {
        std::string a = argv[i];
        if (a == "--legacy")
        {
            xell::FrontendCompiler::globalUseLegacy() = true;
        }
        else if (a == "--no-cache")
        {
            xell::FrontendCompiler::globalNoCache() = true;
        }
        else if (a == "--cache-dir")
        {
            if (i + 1 >= argc)
            {
                std::cerr << "Error: --cache-dir requires a directory argument\n";
                return 1;
            }
            xell::FrontendCompiler::globalCacheDir() = argv[++i];
        }
        else
        {
            // Stop parsing global flags at the first non-global-flag argument
            // so script flags (e.g. `xell script.xel --legacy`) reach __args__.
            for (int j = i; j < argc; ++j)
                filteredArgv.push_back(argv[j]);
            break;
        }
    }
    argc = static_cast<int>(filteredArgv.size());
    argv = filteredArgv.data();

    if (argc == 1)
    {
        // No arguments — start REPL
        try
        {
            xell::Repl repl;
            repl.run();
            return 0;
        }
        catch (const xell::ExitSignal &e)
        {
            return e.code;
        }
    }

    std::string arg1 = argv[1];

    if (arg1 == "--version" || arg1 == "-v")
    {
        printVersion();
        return 0;
    }

    if (arg1 == "--help" || arg1 == "-h")
    {
        printHelp();
        return 0;
    }

    if (arg1 == "--check" || arg1 == "--lint")
    {
        if (argc >= 3)
            return checkFile(argv[2]);
        // No file argument → read from stdin
        return checkStdin();
    }

    // --trace-vars — run file with tracing, output variable lifecycle as JSON
    // Used by the IDE LIFECYCLE tab for lazy variable lifecycle inspection
    if (arg1 == "--trace-vars")
    {
        if (argc < 3)
        {
            std::cerr << "Usage: xell --trace-vars <file.xel> [--source-dir <dir>]\n";
            return 1;
        }
        std::string traceSourceDir;
        for (int i = 3; i < argc; ++i)
        {
            if (std::string(argv[i]) == "--source-dir" && i + 1 < argc)
                traceSourceDir = argv[++i];
        }
        return traceFile(argv[2], traceSourceDir);
    }

    // --check-symbols — lint + output symbol map as JSON on stdout
    // Used by the IDE to get diagnostics AND autocomplete symbols in one call
    if (arg1 == "--check-symbols")
    {
        if (argc >= 3)
            return checkFile(argv[2], true);
        // No file argument → read from stdin
        return checkStdin(true);
    }

    if (arg1 == "--dump-lang-meta")
    {
        std::string target = (argc >= 3) ? argv[2] : "";
        return dumpLangMeta(target);
    }

    // --check-string "raw code" — lint code passed directly as a string
    // (no file I/O, used by the IDE for live linting on buffer changes)
    if (arg1 == "--check-string")
    {
        if (argc >= 3)
            return lintSource(std::string(argv[2]));
        std::cerr << "[XELL ERROR] --check-string requires a code string argument\n";
        return 1;
    }

    if (arg1 == "--customize")
    {
        return launchCustomizer();
    }

    if (arg1 == "--terminal" || arg1 == "-t")
    {
        return launchTerminal(false);
    }

    if (arg1 == "--ide")
    {
        std::string target = (argc >= 3) ? argv[2] : "";
        return launchTerminal(true, target);
    }

    if (arg1 == "--kernel")
    {
        return runKernel();
    }

    if (arg1 == "--make_module")
    {
        return makeModule(argc, argv);
    }

    if (arg1 == "--convert" || arg1 == "--revert")
    {
        if (argc < 3)
        {
            std::cerr << "Usage: xell " << arg1 << " <file> " << (arg1 == "--convert" ? "[map.xesy]" : "<map.xesy>") << "\n";
            return 1;
        }
        return convertDialectFile(argv[2], argc >= 4 ? argv[3] : "", arg1 == "--convert");
    }

    if (arg1 == "--gen_xesy")
    {
        std::string output = (argc >= 3) ? argv[2] : "";
        return genXesy(output);
    }

    // -e / --eval "code" — execute a Xell source string directly (no file)
    if (arg1 == "-e" || arg1 == "--eval")
    {
        if (argc < 3)
        {
            std::cerr << "Usage: xell -e \"<code>\"\n";
            return 1;
        }
        std::string code = argv[2];
        xell::Interpreter interpreter;
        interpreter.setStreamOutput(true);
        try
        {
            auto program = xell::FrontendCompiler::parse(
                code, xell::CompileOptions{"<eval>", "", false, 1, &interpreter.sourceMap()});
            interpreter.run(program);
            return 0;
        }
        catch (const xell::ExitSignal &e)
        {
            return e.code;
        }
        catch (const xell::XellError &e)
        {
            std::string tb = interpreter.formatTraceback(e.line());
            if (!tb.empty())
                std::cerr << tb;
            std::cerr << e.what() << "\n";
            return 1;
        }
        catch (const std::exception &e)
        {
            std::cerr << "Fatal error: " << e.what() << "\n";
            return 2;
        }
    }

    // --debug — run file with debug IPC server for step-through debugging
    // The IDE connects to the Unix socket for live stepping.
    if (arg1 == "--debug")
    {
        if (argc < 3)
        {
            std::cerr << "Usage: xell --debug <file.xel> [--source-dir <dir>]\n";
            return 1;
        }
        std::string debugFile = argv[2];
        std::string debugSourceDir;
        for (int i = 3; i < argc; ++i)
        {
            if (std::string(argv[i]) == "--source-dir" && i + 1 < argc)
                debugSourceDir = argv[++i];
        }
        return debugFile_exec(debugFile, debugSourceDir);
    }

    // Default: treat as file to execute
    // Any remaining args after the filename are passed as __args__
    // Special flag: --source-dir <dir> overrides the directory used for
    // module resolution (used by IDE when running from a temp file).
    std::vector<std::string> cliArgs;
    std::string sourceDirOverride;
    for (int i = 2; i < argc; ++i)
    {
        std::string arg = argv[i];
        if (arg == "--source-dir" && i + 1 < argc)
        {
            sourceDirOverride = argv[++i];
        }
        else
        {
            cliArgs.push_back(arg);
        }
    }
    return executeFile(arg1, cliArgs, sourceDirOverride);
}
