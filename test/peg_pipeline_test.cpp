// =============================================================================
// Xell Modular Custom-Syntax PEG Pipeline Tests (Phases 1–4)
// =============================================================================

#include "../src/common/dialect_convert.hpp"
#include "../src/common/frontend_compiler.hpp"
#include "../src/common/source_span.hpp"
#include "../src/interpreter/interpreter.hpp"
#include "../src/ir/module_ir.hpp"
#include "../src/module/module_linker.hpp"
#include "../src/peg_frontend/ast_lowerer.hpp"
#include "../src/peg_frontend/default_grammar.hpp"
#include "../src/peg_frontend/grammar_validator.hpp"
#include "../src/peg_frontend/layout_preprocessor.hpp"
#include "../src/peg_frontend/peg_engine.hpp"
#include "../src/shell/shell_runner.hpp"
#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

// Run a command line with the POSIX shell on every OS (std::system would use
// cmd.exe on Windows). Returns the exit code.
static int shRun(const std::string &cmd)
{
    xell::ProcessOptions o;
    o.captureStdout = false;
    o.captureStderr = false;
    o.stdinMode = "closed";
    try
    {
        return xell::ShellRunner::run({"/bin/sh", "-c", cmd}, o).exitCode;
    }
    catch (...)
    {
        return -1;
    }
}
using namespace xell;

static int g_passed = 0;
static int g_failed = 0;

#define TEST_ASSERT(cond, msg)                                                      \
    do                                                                              \
    {                                                                               \
        if (!(cond))                                                                \
        {                                                                           \
            std::cerr << "  FAIL: " << (msg) << " (" << __FILE__ << ":" << __LINE__ \
                      << ")\n";                                                     \
            g_failed++;                                                             \
            return;                                                                 \
        }                                                                           \
    } while (0)

#define TEST_PASS(name)                         \
    do                                          \
    {                                           \
        std::cout << "  ✓ " << (name) << "\n";  \
        g_passed++;                             \
    } while (0)

static void writeTextFile(const std::string &path, const std::string &content)
{
    fs::create_directories(fs::path(path).parent_path());
    std::ofstream f(path, std::ios::trunc);
    f << content;
}

static void testSectionedXesyAndInheritance(const std::string &tmpDir)
{
    // 1. Legacy JSON .xesy must be rejected
    std::string legacyPath = tmpDir + "/legacy.xesy";
    writeTextFile(legacyPath, R"({ "fn": "def" })");
    bool threwLegacy = false;
    try
    {
        dialect::parseXesyFile(legacyPath);
    }
    catch (const ParseError &)
    {
        threwLegacy = true;
    }
    TEST_ASSERT(threwLegacy, "legacy JSON .xesy should throw ParseError");

    // 2. Cyclic inheritance detection
    std::string cycA = tmpDir + "/cyc_a.xesy";
    std::string cycB = tmpDir + "/cyc_b.xesy";
    writeTextFile(cycA, "[Meta]\ninherits = \"cyc_b.xesy\"\n[KeyWords]\n[PEG]\n");
    writeTextFile(cycB, "[Meta]\ninherits = \"cyc_a.xesy\"\n[KeyWords]\n[PEG]\n");
    bool threwCycle = false;
    try
    {
        dialect::resolveXesyChain(cycA);
    }
    catch (const ModuleError &)
    {
        threwCycle = true;
    }
    TEST_ASSERT(threwCycle, "cyclic .xesy inheritance should throw ModuleError");

    // 3. Valid inheritance chain + deterministic hash
    std::string base = tmpDir + "/base.xesy";
    std::string child = tmpDir + "/child.xesy";
    writeTextFile(base, "[Meta]\ninherits = \"default\"\n[KeyWords]\nfn = \"func\"\n[PEG]\n");
    writeTextFile(child, "[Meta]\ninherits = \"base.xesy\"\n[KeyWords]\ngive = \"ret\"\n[PEG]\n");
    auto resolved = dialect::resolveXesyChain(child);
    TEST_ASSERT(resolved.keywords["fn"] == "func", "inherited keyword fn=func");
    TEST_ASSERT(resolved.keywords["give"] == "ret", "child keyword give=ret");
    TEST_ASSERT(!resolved.contentHash.empty(), "combined SHA-256 hash is populated");

    TEST_PASS("Phase 1: sectioned .xesy, legacy rejection, inheritance & hashing");
}

static void testGrammarValidator(const std::string &tmpDir)
{
    // 1. Unknown ast_name
    {
        std::string p = tmpDir + "/bad_ast.xesy";
        writeTextFile(p, "[Meta]\ninherits = \"default\"\n[PEG]\nBadRule <- 'foo' { ast_name: NonExistentNode }\n");
        auto cfg = dialect::resolveXesyChain(p);
        bool threw = false;
        try
        {
            peg_frontend::GrammarValidator::validate(cfg, true);
        }
        catch (const ModuleError &)
        {
            threw = true;
        }
        TEST_ASSERT(threw, "unknown ast_name must fail GrammarValidator");
    }

    // 2. Missing required semantic slot (IfStmt without slot_cond)
    {
        std::string p = tmpDir + "/missing_slot.xesy";
        writeTextFile(p, "[Meta]\ninherits = \"default\"\n[PEG]\nIfStmt <- 'when' SlotBody ';' { ast_name: IfStmt }\n");
        auto cfg = dialect::resolveXesyChain(p);
        bool threw = false;
        try
        {
            peg_frontend::GrammarValidator::validate(cfg, true);
        }
        catch (const ModuleError &)
        {
            threw = true;
        }
        TEST_ASSERT(threw, "IfStmt missing slot_cond must fail GrammarValidator");
    }

    // 3. Unknown keyword in [KeyWords]
    {
        std::string p = tmpDir + "/bad_kw.xesy";
        writeTextFile(p, "[Meta]\ninherits = \"default\"\n[KeyWords]\nnot_a_real_kw = \"x\"\n[PEG]\n");
        auto cfg = dialect::resolveXesyChain(p);
        bool threw = false;
        try
        {
            peg_frontend::GrammarValidator::validate(cfg, true);
        }
        catch (const ModuleError &)
        {
            threw = true;
        }
        TEST_ASSERT(threw, "unknown keyword in [KeyWords] must fail GrammarValidator");
    }

    TEST_PASS("Phase 2: GrammarValidator (ast_name, required slots, keywords)");
}

static void testPegShellBlocks()
{
    Interpreter interp;
    CompileOptions opts;
    opts.filePath = "<peg_shell>";
    opts.useCache = false;
    opts.sourceMap = &interp.sourceMap();

    // shell(name), ->capture with options (incl. the `shell:` keyword name),
    // nested braces in the body, options that mention "capture".
    const std::string code = R"XEL(
r = shell->capture(sh) { echo {a{b{c}}} }
print(r["stdout"])
r = shell->capture(shell: "sh", stderr: "merge") { echo o; echo e 1>&2 }
print(r["stdout"])
code = shell(sh, stderr: "null") { exit 0 }
print(code)
)XEL";
    auto prog = FrontendCompiler::parse(code, opts);
    interp.run(prog);
    const auto &out = interp.output();
    TEST_ASSERT(out.size() == 3, "PEG shell blocks: 3 output lines");
    TEST_ASSERT(out.size() == 3 && out[0].find("{a{b{c}}}") != std::string::npos, "PEG shell body keeps nested braces");
    TEST_ASSERT(out.size() == 3 && out[1].find("o") != std::string::npos && out[1].find("e") != std::string::npos,
                "PEG shell->capture options apply (stderr merge)");
    TEST_ASSERT(out.size() == 3 && out[2] == "0", "PEG plain shell(sh, opts) returns exit code");
    TEST_PASS("PEG shell blocks: shell(name), options, nested braces");
}

static void testPegPrecedenceAndDefaultParity()
{
    Interpreter interp;
    CompileOptions opts;
    opts.filePath = "<peg_parity>";
    opts.useCache = false;
    opts.sourceMap = &interp.sourceMap();

    const std::string code = R"XEL(
print(1 - 2 - 3)
print(8 / 4 / 2)
print(2 ** 3 ** 2)
print(1 + 2 * 3)

fn fact(n):
    if n <= 1:
        give 1
    ;
    give n * fact(n - 1)
;
print(fact(5))

x = 10
y = "big" if x > 5 else "small"
print(y)

xs = [1, 2, 3]
print(xs[1])
)XEL";

    auto prog = FrontendCompiler::parse(code, opts);
    interp.run(prog);

    const auto &out = interp.output();
    TEST_ASSERT(out.size() == 7, "expected 7 output lines");
    TEST_ASSERT(out[0] == "-4", "1 - 2 - 3 == -4");
    TEST_ASSERT(out[1] == "1", "8 / 4 / 2 == 1");
    TEST_ASSERT(out[2] == "512", "2 ** 3 ** 2 == 512");
    TEST_ASSERT(out[3] == "7", "1 + 2 * 3 == 7");
    TEST_ASSERT(out[4] == "120", "fact(5) == 120");
    TEST_ASSERT(out[5] == "big", "ternary == big");
    TEST_ASSERT(out[6] == "2", "xs[1] == 2");

    TEST_PASS("Phase 2: PEG left-recursion, precedence & default grammar parity");
}

static void testOrderIndependentSlotsAndKeywordBoundary(const std::string &tmpDir)
{
    std::string xesyPath = tmpDir + "/english.xesy";
    writeTextFile(xesyPath, R"XESY(
[Meta]
dialect_name = "English-Like"
inherits = "default"
layout = "xell"

[KeyWords]
if = "when"
else = "otherwise"
give = "return"

[PEG]
IfBodyStmt <- (GiveStmt / Assignment / ExprStmt) { ast_name: slot_body }
IfStmt <- IfBodyStmt 'only' 'if' SlotCond (KW_ELSE ':' SlotElseBody)? ';' { ast_name: IfStmt }
)XESY");

    std::string srcPath = tmpDir + "/english_test.xel";
    std::string code = R"XEL(
@grammar "english.xesy"
diff = 42
iffy = "if"
fn check(n):
    return "yes" only if n > 10 otherwise : return "no" ;
;
print(diff)
print(iffy)
print(check(15))
print(check(3))
)XEL";
    writeTextFile(srcPath, code);

    Interpreter interp;
    interp.setSourceFile(srcPath);
    CompileOptions opts;
    opts.filePath = srcPath;
    opts.useCache = false;
    opts.sourceMap = &interp.sourceMap();

    auto prog = FrontendCompiler::parse(code, opts);
    interp.run(prog);

    const auto &out = interp.output();
    TEST_ASSERT(out.size() == 4, "expected 4 output lines");
    TEST_ASSERT(out[0] == "42", "word-boundary: diff identifier untouched");
    TEST_ASSERT(out[1] == "if", "word-boundary: iffy and string literal untouched");
    TEST_ASSERT(out[2] == "yes", "reordered IfStmt true branch");
    TEST_ASSERT(out[3] == "no", std::string("reordered IfStmt else branch, got: ") + out[3]);

    TEST_PASS("Phase 2: order-independent named slots & word-boundary [KeyWords]");
}

static void testIndentLayout(const std::string &tmpDir)
{
    std::string xesyPath = tmpDir + "/py_like.xesy";
    writeTextFile(xesyPath, R"XESY(
[Meta]
dialect_name = "Python-Like"
inherits = "default"
layout = "indent"

[KeyWords]
fn = "def"
give = "return"

[PEG]
)XESY");

    std::string srcPath = tmpDir + "/py_mod.xel";
    std::string code =
        "@grammar \"py_like.xesy\"\n"
        "def classify(n):\n"
        "    if n > 0:\n"
        "        return \"pos\"\n"
        "    return \"nonpos\"\n"
        "print(classify(5))\n"
        "print(classify(-2))\n";
    writeTextFile(srcPath, code);

    Interpreter interp;
    interp.setSourceFile(srcPath);
    CompileOptions opts;
    opts.filePath = srcPath;
    opts.useCache = false;
    opts.sourceMap = &interp.sourceMap();

    auto prog = FrontendCompiler::parse(code, opts);
    interp.run(prog);

    const auto &out = interp.output();
    TEST_ASSERT(out.size() == 2, "expected 2 lines from indent layout");
    TEST_ASSERT(out[0] == "pos", "classify(5) == pos");
    TEST_ASSERT(out[1] == "nonpos", "classify(-2) == nonpos");

    TEST_PASS("Phase 2.5: LayoutPreprocessor (layout = \"indent\")");
}

static void testModuleIRDiskCache(const std::string &tmpDir)
{
    std::string cacheDir = tmpDir + "/cache";
    FrontendCompiler::globalCacheDir() = cacheDir;
    FrontendCompiler::globalNoCache() = false;

    std::string srcPath = tmpDir + "/cached_mod.xel";
    std::string code = "fn square(x): give x * x ;\nprint(square(9))\n";
    writeTextFile(srcPath, code);

    SourceMapTable sm;
    CompileOptions opts;
    opts.filePath = srcPath;
    opts.useCache = true;
    opts.sourceMap = &sm;

    // 1. Cache miss -> compiles & writes .xelir
    auto ir1 = FrontendCompiler::compileIR(code, opts);
    TEST_ASSERT(!ir1->loadedFromCache, "first compile should be cache miss");
    std::string xelirFile = ir::ModuleIRCache::cacheFilePath(cacheDir, ir1->contentHash);
    TEST_ASSERT(fs::exists(xelirFile), ".xelir file must exist in central cache dir");

    // 2. Cache hit -> loads from .xelir
    auto ir2 = FrontendCompiler::compileIR(code, opts);
    TEST_ASSERT(ir2->loadedFromCache, "second compile should load from .xelir cache");

    // Execute cached IR
    Interpreter interp;
    interp.run(ir2->program);
    TEST_ASSERT(interp.output().size() == 1 && interp.output()[0] == "81", "cached IR executes identically");

    // 3. Corrupt .xelir -> transparent invalidation & recompile
    writeTextFile(xelirFile, "CORRUPT_DATA");
    auto ir3 = FrontendCompiler::compileIR(code, opts);
    TEST_ASSERT(!ir3->loadedFromCache, "corrupt .xelir must transparently recompile");

    // 4. --no-cache disables disk cache
    FrontendCompiler::globalNoCache() = true;
    auto ir4 = FrontendCompiler::compileIR(code, opts);
    TEST_ASSERT(!ir4->loadedFromCache, "--no-cache must bypass .xelir cache");
    FrontendCompiler::globalNoCache() = false;
    FrontendCompiler::globalCacheDir().clear();

    TEST_PASS("Phase 3: ModuleIR & central hash-based .xelir disk cache");
}

static void testMultiGrammarLinkingAndTraceback(const std::string &tmpDir)
{
    std::string projDir = tmpDir + "/multi_grammar";
    std::string cacheDir = tmpDir + "/multi_cache";
    FrontendCompiler::globalCacheDir() = cacheDir;

    // 1. English-like grammar for main
    writeTextFile(projDir + "/english.xesy", R"XESY(
[Meta]
dialect_name = "English"
inherits = "default"
layout = "xell"

[KeyWords]
bring = "import"
from = "using"
give = "return"

[PEG]
)XESY");

    // 2. Python-like indent grammar for math_py
    writeTextFile(projDir + "/python.xesy", R"XESY(
[Meta]
dialect_name = "Python"
inherits = "default"
layout = "indent"

[KeyWords]
fn = "def"
give = "return"
bring = "import"
from = "using"

[PEG]
)XESY");

    // 3. C-style brace grammar for physics_c
    writeTextFile(projDir + "/cstyle.xesy", R"XESY(
[Meta]
dialect_name = "C-Style"
inherits = "default"
layout = "brace"

[KeyWords]
fn = "func"
give = "ret"

[PEG]
)XESY");

    // physics_c.xel (C-style braces)
    writeTextFile(projDir + "/physics_c.xel", R"XEL(
@grammar "cstyle.xesy"
func force(m, a) {
    ret m * a
}
func divide_check(x, y) {
    ret x / y
}
)XEL");

    // math_py.xel (Python-style indentation, imports physics_c)
    writeTextFile(projDir + "/math_py.xel",
        "@grammar \"python.xesy\"\n"
        "import force, divide_check using \"physics_c.xel\"\n"
        "def compute_energy(m, a, d):\n"
        "    f = force(m, a)\n"
        "    return f * d\n"
        "def trigger_div(x):\n"
        "    return divide_check(x, 0)\n");

    // main.xel (English-like, imports math_py & physics_c)
    std::string mainPath = projDir + "/main.xel";
    std::string mainCode = R"XEL(
@grammar "english.xesy"
import compute_energy, trigger_div using "math_py.xel"
import force using "physics_c.xel"

print(compute_energy(2, 5, 10))
print(force(3, 4))
)XEL";
    writeTextFile(mainPath, mainCode);

    Interpreter interp;
    interp.setSourceFile(mainPath);
    auto mainIR = FrontendCompiler::compileIR(
        mainCode, CompileOptions{mainPath, "", false, 1, &interp.sourceMap()});
    interp.run(mainIR->program);

    const auto &out = interp.output();
    TEST_ASSERT(out.size() == 2, "expected 2 cross-syntax output lines");
    TEST_ASSERT(out[0] == "100", "English main -> Python math -> C physics == 100");
    TEST_ASSERT(out[1] == "12", "English main -> C physics force(3, 4) == 12");

    // Verify cross-module traceback points to exact files!
    std::string errCode = R"XEL(
@grammar "english.xesy"
import trigger_div using "math_py.xel"
trigger_div(10)
)XEL";
    std::string errMainPath = projDir + "/main_err.xel";
    writeTextFile(errMainPath, errCode);

    Interpreter errInterp;
    errInterp.setSourceFile(errMainPath);
    bool caughtDivZero = false;
    try
    {
        auto errIR = FrontendCompiler::compileIR(
            errCode, CompileOptions{errMainPath, "", false, 1, &errInterp.sourceMap()});
        errInterp.run(errIR->program);
    }
    catch (const DivisionByZeroError &e)
    {
        caughtDivZero = true;
        std::string tb = errInterp.formatTraceback(e.line());
        TEST_ASSERT(tb.find("main_err.xel") != std::string::npos, "traceback includes main_err.xel");
        TEST_ASSERT(tb.find("math_py.xel") != std::string::npos, "traceback includes math_py.xel");
    }
    TEST_ASSERT(caughtDivZero, "cross-module DivisionByZeroError should propagate with traceback");

    FrontendCompiler::globalCacheDir().clear();
    TEST_PASS("Phase 4: Multi-grammar linking (English + Python + C) & cross-module tracebacks");
}

static void testReviewGrammarAndLowererFixes(const std::string &tmpDir)
{
    // 1. MemberAssignment, IndexAssignment, GiveStmt newline safety, ParamItem default list,
    //    ChainedComparisonExpr, Comprehensions, IfExpr, TryCatch, Enum, Struct, Class, FString
    Interpreter interp;
    CompileOptions opts;
    opts.filePath = "<review_peg>";
    opts.useCache = false;
    opts.sourceMap = &interp.sourceMap();

    const std::string code = R"XEL(
fn bare_give():
    give
;
x_after = 42
print(bare_give())
print(x_after)

fn def_list(a = [1, 2], b = 3):
    give len(a) + b
;
print(def_list())

arr = [10, 20, 30]
arr[0] = 99
arr[1] += 5
print(arr[0])
print(arr[1])

struct Box:
    val = 1
;
b = Box()
b->val = 7
b->val += 3
print(b->val)

print(1 < 2 < 3)
print(1 < 5 < 3)

squares = [i * i for i in [1, 2, 3] if i > 1]
print(len(squares))

msg = f"sum={10 + 20}"
print(msg)

try:
    z = 1 / 0
catch err:
    print("caught")
;
)XEL";

    auto prog = FrontendCompiler::parse(code, opts);
    interp.run(prog);
    const auto &out = interp.output();
    TEST_ASSERT(out.size() == 11, "expected 11 output lines");
    TEST_ASSERT(out[0] == "none", "bare give returns none");
    TEST_ASSERT(out[1] == "42", "bare give did not steal next line");
    TEST_ASSERT(out[2] == "5", "ParamItem default list [1, 2]");
    TEST_ASSERT(out[3] == "99", "IndexAssignment");
    TEST_ASSERT(out[4] == "25", "Augmented IndexAssignment");
    TEST_ASSERT(out[5] == "10", "MemberAssignment + augmented");
    TEST_ASSERT(out[6] == "true", "ChainedComparisonExpr true");
    TEST_ASSERT(out[7] == "false", "ChainedComparisonExpr false");
    TEST_ASSERT(out[8] == "2", "ListComprehension");
    TEST_ASSERT(out[9] == "sum=30", "FStringExpr via PEG");
    TEST_ASSERT(out[10] == "caught", "TryCatchStmt");

    // 2. If/Elif/Else in brace and indent layouts + comment before indent + block comment
    writeTextFile(tmpDir + "/brace_if.xesy", "[Meta]\ninherits = \"default\"\nlayout = \"brace\"\n[PEG]\n");
    writeTextFile(tmpDir + "/brace_if.xel", R"XEL(
@grammar "brace_if.xesy"
fn grade(x) {
    if x >= 90 {
        give "A"
    } elif x >= 70 {
        give "B"
    } else {
        give "C"
    }
}
print(grade(95))
print(grade(75))
print(grade(50))
)XEL");
    {
        std::ifstream f(tmpDir + "/brace_if.xel");
        std::string src((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        Interpreter bi;
        bi.setSourceFile(tmpDir + "/brace_if.xel");
        auto p = FrontendCompiler::parse(src, CompileOptions{tmpDir + "/brace_if.xel", "", false, 1, &bi.sourceMap(), false});
        bi.run(p);
        TEST_ASSERT(bi.output().size() == 3 && bi.output()[0] == "A" && bi.output()[1] == "B" && bi.output()[2] == "C",
                    "brace layout if/elif/else");
    }

    writeTextFile(tmpDir + "/indent_if.xesy", "[Meta]\ninherits = \"default\"\nlayout = \"indent\"\n[PEG]\n");
    writeTextFile(tmpDir + "/indent_if.xel",
        "@grammar \"indent_if.xesy\"\n"
        "-->\n"
        "  { [ ( unmatched inside block comment\n"
        "<--\n"
        "s = \"hello\\\\\"\n"
        "fn grade(x): # trailing comment\n"
        "    # comment line before indent\n"
        "    if x >= 90:\n"
        "        give \"A\"\n"
        "    elif x >= 70:\n"
        "        give \"B\"\n"
        "    else:\n"
        "        give \"C\"\n"
        "print(grade(95))\n"
        "print(grade(75))\n"
        "print(grade(50))\n");
    {
        std::ifstream f(tmpDir + "/indent_if.xel");
        std::string src((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        Interpreter ii;
        ii.setSourceFile(tmpDir + "/indent_if.xel");
        auto p = FrontendCompiler::parse(src, CompileOptions{tmpDir + "/indent_if.xel", "", false, 1, &ii.sourceMap(), false});
        ii.run(p);
        TEST_ASSERT(ii.output().size() == 3 && ii.output()[0] == "A" && ii.output()[1] == "B" && ii.output()[2] == "C",
                    "indent layout if/elif/else + comments + escaped backslash");
    }

    // 3. Inheriting .xesy preserves parent layout = "brace"
    writeTextFile(tmpDir + "/parent_brace.xesy", "[Meta]\ninherits = \"default\"\nlayout = \"brace\"\n[PEG]\n");
    writeTextFile(tmpDir + "/child_inherit.xesy", "[Meta]\ninherits = \"parent_brace.xesy\"\n[KeyWords]\nfn = \"func\"\n[PEG]\n");
    auto inherited = dialect::resolveXesyChain(tmpDir + "/child_inherit.xesy");
    TEST_ASSERT(inherited.meta.layout == "brace", "child .xesy must inherit parent layout=brace");

    TEST_PASS("Review Fixes: PEG grammar, lowerer, layouts, and .xesy inheritance");
}

static void testReviewCacheSecurityAndModuleFixes(const std::string &tmpDir)
{
    // 1. OOM-safe corrupt .xelir handling & auto-removal
    std::string cacheDir = tmpDir + "/oom_cache";
    fs::create_directories(cacheDir);
    std::string fakeHash = "deadbeef0123456789abcdef0123456789abcdef0123456789abcdef01234567";
    std::string corruptPath = ir::ModuleIRCache::cacheFilePath(cacheDir, fakeHash);
    {
        std::ofstream out(corruptPath, std::ios::binary | std::ios::trunc);
        out.write("XELIR001", 8);
        uint32_t ver = ir::XELIR_SCHEMA_VERSION;
        out.write(reinterpret_cast<const char *>(&ver), 4);
        uint32_t hugeLen = 0xFFFFFFFFu;
        out.write(reinterpret_cast<const char *>(&hugeLen), 4);
    }
    auto loaded = ir::ModuleIRCache::load(cacheDir, fakeHash, 0);
    TEST_ASSERT(loaded == nullptr, "corrupt .xelir with huge length must safely return nullptr");
    TEST_ASSERT(!fs::exists(corruptPath), "corrupt .xelir file must be deleted on load failure");

    // 2. Full AST .xelir roundtrip (ForStmt, StructDef, TryCatchStmt, FStringExpr) + identity overwrite
    FrontendCompiler::globalCacheDir() = cacheDir;
    FrontendCompiler::globalNoCache() = false;
    std::string srcA = tmpDir + "/mod_a.xel";
    std::string srcB = tmpDir + "/mod_b.xel";
    std::string modCode = R"XEL(
struct Pt: x = 0 ;
total = 0
for i in [1, 2, 3]:
    total = total + i
;
print(f"total={total}")
)XEL";
    writeTextFile(srcA, modCode);
    writeTextFile(srcB, modCode);

    SourceMapTable sm;
    auto irA = FrontendCompiler::compileIR(modCode, CompileOptions{srcA, "", true, 1, &sm, true});
    TEST_ASSERT(!irA->loadedFromCache, "first compile is cache miss");
    auto irB = FrontendCompiler::compileIR(modCode, CompileOptions{srcB, "", true, 1, &sm, true});
    TEST_ASSERT(irB->loadedFromCache, "second compile with full AST hits .xelir cache");
    TEST_ASSERT(irB->moduleId == srcB && irB->filePath == srcB, "cache hit overwrites moduleId/filePath");
    FrontendCompiler::globalCacheDir().clear();

    // 3. ModuleLinker cycle check doesn't mutate on failure & registerModule preserves edges
    module::ModuleLinker linker;
    linker.addDependency("A", "B");
    bool threwCycle = false;
    try
    {
        linker.addDependency("B", "A");
    }
    catch (const BringError &)
    {
        threwCycle = true;
    }
    TEST_ASSERT(threwCycle, "ModuleLinker::addDependency detects cycle");
    // Ensure B->A was NOT mutated into dependencies_, so B->C still works cleanly
    linker.addDependency("B", "C");
    auto irBMod = std::make_shared<ir::ModuleIR>();
    irBMod->moduleId = "B";
    linker.registerModule(irBMod);
    // If registerModule wiped B->C, then C->B would not throw cycle!
    bool threwAfterReg = false;
    try
    {
        linker.addDependency("C", "B");
    }
    catch (const BringError &)
    {
        threwAfterReg = true;
    }
    TEST_ASSERT(threwAfterReg, "registerModule must preserve existing dependency edges");

    // 4. ModuleResolver::slowPathScan discovers modules in @grammar custom-syntax files
    std::string scanDir = tmpDir + "/scan_custom";
    writeTextFile(scanDir + "/brace.xesy", "[Meta]\ninherits = \"default\"\nlayout = \"brace\"\n[KeyWords]\nmodule = \"pkg\"\n[PEG]\n");
    writeTextFile(scanDir + "/custom_mod.xel", "@grammar \"brace.xesy\"\npkg CustomMod {\n    export x = 10\n}\n");
    auto scanned = ModuleResolver::slowPathScan(scanDir);
    TEST_ASSERT(scanned.count("CustomMod") == 1, "slowPathScan discovers @grammar custom-syntax module");

    // 5. Imported module has PI/Error globals + bringFromFile reuses cached env (no double exec)
    std::string modSideDir = tmpDir + "/side_fx";
    writeTextFile(modSideDir + "/helper.xel", R"XEL(
print("helper_init")
fn get_pi():
    give PI
;
)XEL");
    std::string mainSide = modSideDir + "/main.xel";
    std::string mainSideCode = R"XEL(
bring get_pi from "helper.xel"
bring get_pi from "helper.xel" as get_pi2
print(get_pi() > 3.14)
)XEL";
    writeTextFile(mainSide, mainSideCode);
    {
        Interpreter si;
        si.setSourceFile(mainSide);
        auto p = FrontendCompiler::parse(mainSideCode, CompileOptions{mainSide, "", false, 1, &si.sourceMap(), false});
        si.run(p);
        TEST_ASSERT(si.output().size() == 2, "cached importedFileEnvs_ prevents double execution");
        TEST_ASSERT(si.output()[0] == "helper_init", "helper executed once");
        TEST_ASSERT(si.output()[1] == "true", "imported module has seeded PI global");
    }

    TEST_PASS("Review Fixes: .xelir OOM/atomic/full-AST, Linker, slowPathScan, module env reuse");
}

// =============================================================================
// Final Hardening & Bug-Fix Verification (Section 9 Checklist)
// =============================================================================

static void testBringPreservesCallerAndRollback(const std::string &tmpDir)
{
    std::string dir = tmpDir + "/bring_scope";
    fs::create_directories(dir);

    std::string modPath = dir + "/mod1.xel";
    writeTextFile(modPath, R"(
export fn get_val() :
    give 42
;
export pi_ok = PI > 3.1
export err_ok = TypeError != none
)");

    std::string mainPath = dir + "/main.xel";
    std::string mainCode =
        "bring * from \"" + modPath + "\"\n"
        "print(get_val())\n"
        "print(__name__)\n"
        "print(__file__)\n"
        "print(PI > 3.1)\n"
        "print(E > 2.7)\n"
        "print(TypeError != none)\n"
        "print(pi_ok)\n"
        "print(err_ok)\n";
    writeTextFile(mainPath, mainCode);

    {
        Interpreter interp;
        interp.setSourceFile(mainPath);
        auto prog = FrontendCompiler::parse(mainCode, CompileOptions{mainPath});
        interp.run(prog);
        const auto &out = interp.output();
        TEST_ASSERT(out.size() == 8, "bring * output count");
        TEST_ASSERT(out[0] == "42", "bring * imported get_val()");
        TEST_ASSERT(out[1] == "__main__", "bring * preserves __name__");
        TEST_ASSERT(out[2] == mainPath, "bring * preserves __file__");
        TEST_ASSERT(out[3] == "true", "PI accessible via stdGlobalsEnv_");
        TEST_ASSERT(out[4] == "true", "E accessible via stdGlobalsEnv_");
        TEST_ASSERT(out[5] == "true", "TypeError accessible via stdGlobalsEnv_");
        TEST_ASSERT(out[6] == "true", "PI accessible inside module");
        TEST_ASSERT(out[7] == "true", "TypeError accessible inside module");
    }

    // Bug 1B: Failed import does not leave phantom dependency edges
    {
        std::string goodMod = dir + "/good_mod.xel";
        writeTextFile(goodMod, "export x_good = 99\n");

        Interpreter interp;
        interp.setSourceFile(mainPath);
        bool failedImport = false;
        try
        {
            auto pBad = FrontendCompiler::parse("bring x from \"" + dir + "/missing.xel\"\n",
                                                CompileOptions{mainPath});
            interp.run(pBad);
        }
        catch (const XellError &)
        {
            failedImport = true;
        }
        TEST_ASSERT(failedImport, "missing import throws XellError");

        auto pGood = FrontendCompiler::parse("bring x_good from \"" + goodMod + "\"\nprint(x_good)\n",
                                             CompileOptions{mainPath});
        interp.run(pGood);
        TEST_ASSERT(interp.output().size() == 1 && interp.output()[0] == "99",
                    "subsequent valid import succeeds after failed import");

        // Real circular import still throws
        std::string cycA = dir + "/cyc_a.xel";
        std::string cycB = dir + "/cyc_b.xel";
        writeTextFile(cycA, "bring b from \"" + cycB + "\"\nexport a = 1\n");
        writeTextFile(cycB, "bring a from \"" + cycA + "\"\nexport b = 2\n");
        bool threwCycle = false;
        try
        {
            auto pCyc = FrontendCompiler::parse("bring a from \"" + cycA + "\"\n",
                                                CompileOptions{mainPath});
            interp.run(pCyc);
        }
        catch (const XellError &)
        {
            threwCycle = true;
        }
        TEST_ASSERT(threwCycle, "real circular import still fails");
    }

    TEST_PASS("Hardening #1 & #2: bring * scope preservation & failed import rollback");
}

static void testCorruptIRAndDebugRoundTrip(const std::string &tmpDir)
{
    std::string irDir = tmpDir + "/ir_hardening";
    fs::create_directories(irDir);

    // 1. Corrupt .xelir with huge uint32_t stmt count
    {
        std::string fakeHash1(64, 'a');
        std::string badPath = irDir + "/" + fakeHash1 + "_0.xelir";
        std::ofstream out(badPath, std::ios::binary);
        const char magic[4] = {'X', 'E', 'L', 'I'};
        out.write(magic, 4);
        uint32_t ver = 1;
        out.write(reinterpret_cast<const char *>(&ver), 4);
        uint32_t hlen = 64;
        out.write(reinterpret_cast<const char *>(&hlen), 4);
        out.write(fakeHash1.data(), hlen);
        out.write(reinterpret_cast<const char *>(&hlen), 4);
        out.write(fakeHash1.data(), hlen);
        uint32_t zero = 0;
        out.write(reinterpret_cast<const char *>(&zero), 4); // srcMap files
        uint32_t huge = 0xFFFFFFFFu;
        out.write(reinterpret_cast<const char *>(&huge), 4); // stmt count = 4B
        out.close();

        TEST_ASSERT(ir::ModuleIRCache::load(irDir, fakeHash1, 0) == nullptr,
                    "corrupt .xelir with huge count returns nullptr safely");
    }

    // 2. Corrupt ST_DEC_CLASS wrapping non-ClassDef
    {
        std::string fakeHash2(64, 'b');
        std::string badDecPath = irDir + "/" + fakeHash2 + "_0.xelir";
        std::ofstream out(badDecPath, std::ios::binary);
        const char magic[4] = {'X', 'E', 'L', 'I'};
        out.write(magic, 4);
        uint32_t ver = 1;
        out.write(reinterpret_cast<const char *>(&ver), 4);
        uint32_t zero = 0;
        out.write(reinterpret_cast<const char *>(&zero), 4); // srcHash
        out.write(reinterpret_cast<const char *>(&zero), 4); // gramHash
        out.write(reinterpret_cast<const char *>(&zero), 4); // srcMap files
        uint32_t one = 1;
        out.write(reinterpret_cast<const char *>(&one), 4);  // 1 stmt
        uint8_t tag = 31; // ST_DEC_CLASS
        out.write(reinterpret_cast<const char *>(&tag), 1);
        uint32_t line = 1;
        out.write(reinterpret_cast<const char *>(&line), 4);
        out.write(reinterpret_cast<const char *>(&zero), 4); // 0 decorators
        uint8_t innerTag = 16; // ST_BREAK instead of ST_CLASS
        out.write(reinterpret_cast<const char *>(&innerTag), 1);
        out.write(reinterpret_cast<const char *>(&line), 4);
        out.close();

        TEST_ASSERT(ir::ModuleIRCache::load(irDir, fakeHash2, 0) == nullptr,
                    "corrupt ST_DEC_CLASS returns nullptr without leak");
    }

    // 3. Debug statements survive IR disk cache round-trip
    {
        std::string cacheDir = irDir + "/cache";
        fs::create_directories(cacheDir);
        FrontendCompiler::globalCacheDir() = cacheDir;
        FrontendCompiler::globalNoCache() = false;
        std::string dbgSrc = R"(
@debug on
x = 10
@track x
@log "hello"
@breakpoint("bp1")
)";
        SourceMapTable sm;
        CompileOptions opts{irDir + "/dbg_cache.xel", "", true, 1, &sm, true};

        auto ir1 = FrontendCompiler::compileIR(dbgSrc, opts);
        auto ir2 = FrontendCompiler::compileIR(dbgSrc, opts); // hits disk cache
        FrontendCompiler::globalCacheDir().clear();
        TEST_ASSERT(ir1 && ir2, "debug statements compile and reload from IR cache");
        TEST_ASSERT(!ir1->loadedFromCache && ir2->loadedFromCache, "second compile hits .xelir cache");
        TEST_ASSERT(ir1->program->statements.size() == ir2->program->statements.size(),
                    "IR cached debug statement count matches");
    }

    TEST_PASS("Hardening #3: corrupt .xelir bounds/leak safety & debug IR round-trip");
}

static void testPegAllConstructs(const std::string &tmpDir)
{
    bool prevLegacy = FrontendCompiler::globalUseLegacy();
    FrontendCompiler::globalUseLegacy() = false;

    std::string src = R"(
class Empty : ;

class Counter :
    val = 0
    fn __init__(self, start) :
        self->val = start
    ;
    fn add(self, n) :
        self->val = self->val + n
        give self->val
    ;
;

abstract Shape :
    fn area(self) :
        give 0
    ;
;

mixin Printable :
    fn tag(self) :
        give "ok"
    ;
;

fn my_dec(cls) :
    give cls
;

@my_dec
class Box :
    x = 1
;

c = Counter(10)
print(c->add(5))

err_caught = false
try :
    z = 1 - "bad"
catch e belong TypeError :
    err_caught = true
;
print(err_caught)

pi_approx = 3.14159
print("{pi_approx:.2f}")
a = 1
print("{ {\"k\": 7}[\"k\"]:d}")

@debug on
@track a
@log "peg_ok"
@breakpoint("peg_bp")
@debug off
)";

    Interpreter interp;
    CompileOptions opts;
    opts.filePath = tmpDir + "/peg_constructs.xel";
    opts.useCache = false;
    auto prog = FrontendCompiler::parse(src, opts);
    interp.run(prog);
    const auto &out = interp.output();

    TEST_ASSERT(out.size() == 4, "PEG constructs output count");
    TEST_ASSERT(out[0] == "15", "PEG method call binds self");
    TEST_ASSERT(out[1] == "true", "PEG catch e : TypeError works");
    TEST_ASSERT(out[2] == "3.14", "PEG f-string format spec {:.2f}");
    TEST_ASSERT(out[3] == "7", "PEG ternary f-string format spec {:d}");

    // Also verify ModuleDef requires ... of ... parses under PEG
    auto modProg = FrontendCompiler::parse(
        "module M :\n    requires foo, bar of dep->sub\n;\n", opts);
    TEST_ASSERT(modProg && modProg->statements.size() == 1, "PEG module requires ... of ... parses");

    FrontendCompiler::globalUseLegacy() = prevLegacy;
    TEST_PASS("Hardening #4: PEG method self-binding, class/catch/requires/f-string/debug/decorator");
}

static void testCustomXesySubExprValidatorAndLayout(const std::string &tmpDir)
{
    std::string dir = tmpDir + "/custom_subexpr";
    fs::create_directories(dir);

    // #9: single-quoted @grammar directive
    auto gd = dialect::parseGrammarDirective("@grammar 'lang.xesy'\nx = 1\n");
    TEST_ASSERT(gd.found && gd.xesyPath == "lang.xesy",
                "parseGrammarDirective supports single-quoted @grammar");

    // #5: custom .xesy with nested f-string & default parameter expression
    std::string xesyPath = dir + "/lang.xesy";
    writeTextFile(xesyPath,
                  "[Meta]\ninherits = \"default\"\n"
                  "[KeyWords]\nfn = \"def\"\ngive = \"ret\"\n"
                  "[PEG]\n");
    std::string scriptPath = dir + "/prog.xel";
    std::string scriptSrc =
        "@grammar 'lang.xesy'\n"
        "def calc(a = [1, 2]) :\n"
        "    ret \"val={a[0] + 10}\"\n"
        ";\n"
        "print(calc())\n";
    writeTextFile(scriptPath, scriptSrc);

    Interpreter interp;
    CompileOptions opts;
    opts.filePath = scriptPath;
    opts.useCache = false;
    auto prog = FrontendCompiler::parse(scriptSrc, opts);
    interp.run(prog);
    TEST_ASSERT(interp.output().size() == 1 && interp.output()[0] == "val=11",
                "custom .xesy nested f-string & default param parse with active grammar");

    // #6: GrammarValidator handles escaped quotes inside literals & detects missing slots
    {
        std::string escPath = dir + "/esc_quotes.xesy";
        writeTextFile(escPath,
                      "[Meta]\ninherits = \"default\"\n[PEG]\n"
                      "CustomStr <- '\\\"' < (!'\\\"' .)* > '\\\"'\n");
        auto cfgOk = dialect::resolveXesyChain(escPath);
        auto resOk = peg_frontend::GrammarValidator::validate(cfgOk, true);
        TEST_ASSERT(resOk.valid, "GrammarValidator accepts escaped quotes in literals");

        std::string missPath = dir + "/missing_slot.xesy";
        writeTextFile(missPath,
                      "[Meta]\ninherits = \"default\"\n[PEG]\n"
                      "IfStmt <- 'if' 'x' { ast_name: IfStmt }\n");
        auto cfgBad = dialect::resolveXesyChain(missPath);
        bool threwMissing = false;
        try
        {
            peg_frontend::GrammarValidator::validate(cfgBad, true);
        }
        catch (const ModuleError &)
        {
            threwMissing = true;
        }
        TEST_ASSERT(threwMissing, "GrammarValidator still detects missing required slots");
    }

    // #7: LayoutPreprocessor handles single-line --> comment <-- before indented block
    {
        std::string indSrc =
            "if true:\n"
            "    --> single-line block comment <--\n"
            "    x = 5\n";
        auto res = peg_frontend::LayoutPreprocessor::processIndentLayoutWithMap(indSrc);
        TEST_ASSERT(res.text.find(peg_frontend::LayoutPreprocessor::INDENT_CHAR) != std::string::npos,
                    "LayoutPreprocessor emits INDENT after single-line --> <-- comment");
    }

    TEST_PASS("Hardening #5, #6, #7, #9: custom subexpr, validator quotes, layout comment, single-quote @grammar");
}

static void testCliHardening(const std::string &tmpDir)
{
    std::string xellBin;
#ifdef XELL_BINARY_PATH
    xellBin = "'" + std::string(XELL_BINARY_PATH) + "'"; // set by CMake, quoted for sh
#else
    if (fs::exists("./xell"))
        xellBin = "./xell";
    else if (fs::exists("./build/xell"))
        xellBin = "./build/xell";
#endif
    TEST_ASSERT(!xellBin.empty(), "xell CLI binary found for CLI hardening tests");

    std::string cliDir = tmpDir + "/cli";
    std::string subDir = cliDir + "/sub";
    fs::create_directories(subDir);

    std::string xesyPath = subDir + "/lang.xesy";
    writeTextFile(xesyPath, "[Meta]\ninherits = \"default\"\n[KeyWords]\nfn = \"def\"\n[PEG]\n");
    std::string appPath = subDir + "/app.xel";
    writeTextFile(appPath, "@grammar \"lang.xesy\"\ndef greet() :\n    give 1\n;\n");

    // 1. xell --check resolves @grammar relative to file path
    {
        std::string cmd = xellBin + " --check \"" + appPath + "\" > /dev/null 2>&1";
        int rc = shRun(cmd);
        TEST_ASSERT(rc == 0, "xell --check resolves @grammar relative to file");
    }

    // 2. xell script.xel --legacy passes --legacy to __args__
    {
        std::string argsScript = cliDir + "/args_test.xel";
        std::string argsOut = cliDir + "/args_out.txt";
        writeTextFile(argsScript, "print(__args__[0])\n");
        std::string cmd = xellBin + " \"" + argsScript + "\" --legacy > \"" + argsOut + "\" 2>&1";
        int rc = shRun(cmd);
        TEST_ASSERT(rc == 0, "xell script.xel --legacy exits 0");
        std::ifstream in(argsOut);
        std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        TEST_ASSERT(content.find("--legacy") != std::string::npos, "script.xel --legacy forwards --legacy to __args__");
    }

    // 2b. PEG is the default frontend; --legacy selects the old parser.
    //     `none` as a class member parses only with PEG.
    {
        std::string script = cliDir + "/frontend_default.xel";
        writeTextFile(script, "class E:\n    none\n;\nprint(\"peg\")\n");
        std::string out1 = cliDir + "/frontend_default.txt", out2 = cliDir + "/frontend_legacy.txt";
        int rcDefault = shRun(xellBin + " --no-cache \"" + script + "\" > \"" + out1 + "\" 2>&1");
        int rcLegacy = shRun(xellBin + " --no-cache --legacy \"" + script + "\" > \"" + out2 + "\" 2>&1");
        TEST_ASSERT(rcDefault == 0, "xell file.xel parses with PEG by default");
        TEST_ASSERT(rcLegacy != 0, "xell --legacy file.xel uses the legacy parser");
    }

    // 3. xell --gen_xesy includes all keywordRuleNames()
    {
        std::string genPath = cliDir + "/generated.xesy";
        std::string cmd = xellBin + " --gen_xesy \"" + genPath + "\" > /dev/null 2>&1";
        int rc = shRun(cmd);
        TEST_ASSERT(rc == 0, "xell --gen_xesy exits 0");
        std::ifstream in(genPath);
        std::string genContent((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        for (const auto &kv : peg_frontend::keywordRuleNames())
        {
            TEST_ASSERT(genContent.find(kv.first + " = ") != std::string::npos,
                        "generated .xesy includes keyword: " + kv.first);
        }
    }

    // 4. xell --make_module creates .xell_meta without __xelcache__/ and detects .xesy edits on --update
    {
        std::string modDir = cliDir + "/modpkg";
        fs::create_directories(modDir);
        writeTextFile(modDir + "/lang.xesy",
                      "[Meta]\ninherits = \"default\"\n[KeyWords]\nfn = \"def\"\n[PEG]\n");
        writeTextFile(modDir + "/m.xel",
                      "@grammar \"lang.xesy\"\nmodule ModA :\n    export def hi() :\n        give 1\n    ;\n;\n");

        std::string cmd1 = xellBin + " --make_module \"" + modDir + "\" > /dev/null 2>&1";
        TEST_ASSERT(shRun(cmd1) == 0, "xell --make_module exits 0");
        TEST_ASSERT(fs::exists(modDir + "/.xell_meta"), ".xell_meta created");
        TEST_ASSERT(!fs::exists(modDir + "/__xelcache__"), "no __xelcache__/ directory created");

        std::string meta1;
        {
            std::ifstream in(modDir + "/.xell_meta");
            meta1.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        }

        // Modify .xesy and run --make_module --update (keeping m.xel unchanged)
        writeTextFile(modDir + "/lang.xesy",
                      "# edited xesy\n[Meta]\ninherits = \"default\"\n[KeyWords]\nfn = \"def\"\n[PEG]\n");

        std::string cmd2 = xellBin + " --make_module --update \"" + modDir + "\" > /dev/null 2>&1";
        TEST_ASSERT(shRun(cmd2) == 0, "xell --make_module --update exits 0");
        std::string meta2;
        {
            std::ifstream in(modDir + "/.xell_meta");
            meta2.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        }
        TEST_ASSERT(meta1 != meta2, "--make_module --update detects .xesy edit and updates .xell_meta");
    }

    TEST_PASS("Hardening #8: CLI --check, script --legacy args, default PEG, --gen_xesy, --make_module");
}


// Requirement 2: keyword spans are exact byte ranges of the original source, so
// convert/revert rewrites only keywords and keeps comments, blank lines and
// formatting byte for byte.
static void testKeywordSpanConversion()
{
    using namespace xell;
    std::cout << "\n--- Keyword span conversion (convert/revert) ---\n";
    dialect::XesyConfig xell;
    auto bn = dialect::parseXesyContent(
        "[Meta]\ndialect_name = bn\n[KeyWords]\nif = \"jodi\"\nelse = \"nahole\"\nand = \"ebong\"\nnot = \"na\"\n"
        "fn = \"kaj\"\ngive = \"ferot\"\nfor = \"protita\"\nin = \"modhye\"\n", "<bn>");

    const std::string src =
        "# leading comment: if and fn stay as written here\n"
        "fn  f(a, b):   # trailing comment\n"
        "    --> block\n  comment <--\n"
        "\n"
        "    if a and not b:\n"
        "        give \"if not\"   # string untouched\n"
        "    else:\n"
        "        give a\n"
        "    ;\n"
        ";\n"
        "for x in [1, 2]: print(f(x, false)) ;\n";

    auto spans = peg_frontend::XellPegEngine::collectKeywordSpans(src, xell);
    bool spansOk = !spans.empty();
    for (const auto &k : spans)
        spansOk = spansOk && src.compare(k.offset, k.length, k.canonical) == 0;
    TEST_ASSERT(spansOk, "every keyword span covers exactly the keyword text");
    TEST_ASSERT(spans.size() == 10, "ten keyword occurrences (fn if and not give else give for in false)");

    std::string bnSrc = peg_frontend::XellPegEngine::convertKeywords(src, xell, bn);
    TEST_ASSERT(bnSrc.find("kaj  f(a, b):   # trailing comment") != std::string::npos,
                "convert: keyword renamed, spacing and comment kept");
    TEST_ASSERT(bnSrc.find("# leading comment: if and fn stay as written here") != std::string::npos,
                "convert: comment text untouched");
    TEST_ASSERT(bnSrc.find("--> block\n  comment <--\n\n") != std::string::npos,
                "convert: block comment and blank line kept");
    TEST_ASSERT(bnSrc.find("jodi a ebong na b:") != std::string::npos, "convert: operator keywords renamed");
    TEST_ASSERT(bnSrc.find("ferot \"if not\"") != std::string::npos, "convert: string literal untouched");
    TEST_ASSERT(bnSrc.find("protita x modhye [1, 2]") != std::string::npos, "convert: for/in renamed");

    std::string back = peg_frontend::XellPegEngine::convertKeywords(bnSrc, bn, xell);
    TEST_ASSERT(back == src, "revert restores the original source byte for byte");
}

// Full dialect conversion: keywords + [Operators] + block layout, between the
// xell (`: ;`), brace and indent layouts. Checks byte-identical round trips,
// identical program output, and that only spelling / delimiters change.
static std::vector<std::string> runWithDialect(const std::string &src, const dialect::XesyConfig &cfg)
{
    using namespace xell;
    auto prog = peg_frontend::XellPegEngine::parse(src, cfg, 0, "<convert>");
    Interpreter interp;
    interp.run(*prog);
    return interp.output();
}

static void testFullDialectConversion()
{
    using namespace xell;
    std::cout << "\n--- Full dialect conversion (keywords, operators, layout) ---\n";
    dialect::XesyConfig xell;
    const std::string kwOps =
        "[KeyWords]\nif = \"jodi\"\nelse = \"nahole\"\nfn = \"kaj\"\ngive = \"ferot\"\nwhile = \"jotokhon\"\n"
        "and = \"ebong\"\nnot = \"na\"\n"
        "[Operators]\n\"==\" = \"soman\"\n\"->\" = \"::\"\n\"**\" = \"^^\"\n\"+\" = \"jog\"\n";
    auto brace = dialect::parseXesyContent("[Meta]\ndialect_name = b\nlayout = \"brace\"\n" + kwOps, "<bn-brace>");
    auto indent = dialect::parseXesyContent("[Meta]\ndialect_name = i\nlayout = \"indent\"\n" + kwOps, "<bn-indent>");
    TEST_ASSERT(brace.operators.size() == 4 && brace.operators["=="] == "soman", "[Operators] section parsed");

    const std::string src =
        "# header comment\n"
        "m = {\"a\": 1, \"b\": {\"c\": 2}}\n"
        "fn classify(n):   # trailing comment\n"
        "    if n < 0:\n"
        "        give \"neg\"\n"
        "    elif n == 0:\n"
        "        give \"zero\"\n"
        "    else:\n"
        "        give \"pos\"\n"
        "    ;\n"
        ";\n"
        "\n"
        "--> block\ncomment <--\n"
        "try:\n"
        "    x = 1 / 0\n"
        "catch e:\n"
        "    print(\"caught\")\n"
        "finally:\n"
        "    print(\"done\")\n"
        ";\n"
        "struct Pt:\n"
        "    x = 0\n"
        "    fn sq(self):\n"
        "        give self->x ** 2\n"
        "    ;\n"
        ";\n"
        "class Box:\n"
        "    private:\n"
        "        v = 3\n"
        "    public:\n"
        "        fn get_v(self):\n"
        "            give self->v\n"
        "        ;\n"
        ";\n"
        "k = 3\n"
        "incase k:\n"
        "    is 3:\n"
        "        print(\"three\")\n"
        "    ;\n"
        "    else:\n"
        "        print(\"other\")\n"
        "    ;\n"
        ";\n"
        "i = 0\n"
        "while i < 2:\n"
        "    i += 1\n"
        ";\n"
        "f = (a) => :\n"
        "    give a + 1\n"
        ";\n"
        "print(classify(0), Pt(4)->sq(), Box()->get_v(), f(1), not (1 == 2) and true)\n"
        "print(f\"{m[\"a\"] + 1} {\"{\"}\")\n";

    auto want = runWithDialect(src, xell);
    TEST_ASSERT(!want.empty(), "conversion sample runs in canonical Xell");

    std::string b = peg_frontend::XellPegEngine::convertDialect(src, xell, brace);
    TEST_ASSERT(b.find("kaj classify(n) {   # trailing comment") != std::string::npos, "brace: opener + keyword, comment kept");
    TEST_ASSERT(b.find("        ferot \"neg\"\n    }\n    elif n soman 0 {") != std::string::npos,
                "brace: every if/elif/else branch closes, operator renamed");
    TEST_ASSERT(b.find("m = {\"a\": 1, \"b\": {\"c\": 2}}") != std::string::npos, "brace: map literal braces untouched");
    TEST_ASSERT(b.find("--> block\ncomment <--\n") != std::string::npos, "brace: block comment kept");
    TEST_ASSERT(b.find("ferot self::x ^^ 2") != std::string::npos, "brace: -> and ** renamed");
    TEST_ASSERT(b.find("print(f\"{m[\"a\"] jog 1} {\"{\"}\")") != std::string::npos,
                "brace: f-string interpolation converted, string text untouched");
    TEST_ASSERT(runWithDialect(b, brace) == want, "brace dialect program prints the same");
    TEST_ASSERT(peg_frontend::XellPegEngine::convertDialect(b, brace, xell) == src, "brace -> xell restores the source byte for byte");

    std::string in = peg_frontend::XellPegEngine::convertDialect(src, xell, indent);
    TEST_ASSERT(in.find(";") == std::string::npos, "indent: no closers left");
    TEST_ASSERT(in.find("        ferot \"pos\"\n\n--> block") != std::string::npos, "indent: closer lines dropped, blank line kept");
    TEST_ASSERT(runWithDialect(in, indent) == want, "indent dialect program prints the same");
    TEST_ASSERT(peg_frontend::XellPegEngine::convertDialect(in, indent, xell) == src, "indent -> xell restores the source byte for byte");
    TEST_ASSERT(peg_frontend::XellPegEngine::convertDialect(b, brace, indent) == in, "brace -> indent equals xell -> indent");
    TEST_ASSERT(peg_frontend::XellPegEngine::convertDialect(in, indent, brace) == b, "indent -> brace equals xell -> brace");

    // One-line blocks: split for the indent layout; shared ';' of a chain.
    const std::string oneLine = "if 1 == 2: print(\"a\") else: print(\"b\") ;\nprint(\"c\")\n";
    std::string ol = peg_frontend::XellPegEngine::convertDialect(oneLine, xell, indent);
    TEST_ASSERT(ol == "jodi 1 soman 2:\n    print(\"a\")\nnahole:\n    print(\"b\")\nprint(\"c\")\n", "indent: one-line if/else split");
    std::string olb = peg_frontend::XellPegEngine::convertDialect(oneLine, xell, brace);
    TEST_ASSERT(olb == "jodi 1 soman 2 { print(\"a\") } nahole { print(\"b\") }\nprint(\"c\")\n", "brace: one-line chain closes each branch");
    TEST_ASSERT(peg_frontend::XellPegEngine::convertDialect(olb, brace, xell) == oneLine, "brace one-liner -> xell is exact");

    // Word operators get spaces: a+b -> a jog b.
    TEST_ASSERT(peg_frontend::XellPegEngine::convertDialect("x = 1+2\n", xell, brace) == "x = 1 jog 2\n", "operator word spaced from operands");

    TEST_PASS("Full dialect conversion: keywords, operators, layouts, interpolations, round trips");
}

// Empty blocks: the indent layout cannot write one, so it gets an indented
// `none` (a no-op statement, and a no-op member in class / struct / interface /
// mixin bodies in every layout). Converting back keeps that `none`.
static void testEmptyBlockConversion()
{
    using namespace xell;
    std::cout << "\n--- Empty blocks <-> indent layout (none placeholder) ---\n";
    dialect::XesyConfig xell;
    auto brace = dialect::parseXesyContent("[Meta]\nlayout = \"brace\"\n", "<brace>");
    auto indent = dialect::parseXesyContent("[Meta]\nlayout = \"indent\"\n", "<indent>");
    auto indentNil = dialect::parseXesyContent("[Meta]\nlayout = \"indent\"\n[KeyWords]\nnone = \"nil\"\n", "<indent-nil>");
    auto conv = [](const std::string &s, const dialect::XesyConfig &a, const dialect::XesyConfig &b)
    { return peg_frontend::XellPegEngine::convertDialect(s, a, b); };

    const std::string src =
        "class E: ;\n"
        "struct S:\n"
        ";\n"
        "interface I: ;\n"
        "mixin M:  # nothing yet\n"
        ";\n"
        "fn noop(): ;\n"
        "if true: else: print(\"never\") ;\n"
        "print(noop(), E())\n";
    const std::string wantIndent =
        "class E:\n    none\n"
        "struct S:\n    none\n"
        "interface I:\n    none\n"
        "mixin M:  # nothing yet\n    none\n"
        "fn noop():\n    none\n"
        "if true:\n    none\nelse:\n    print(\"never\")\n"
        "print(noop(), E())\n";
    auto want = runWithDialect(src, xell);
    TEST_ASSERT(want.size() == 1 && want[0] == "none E()", "empty-block sample runs");

    std::string in = conv(src, xell, indent);
    TEST_ASSERT(in == wantIndent, "each empty block becomes an indented none");
    TEST_ASSERT(runWithDialect(in, indent) == want, "indent output parses and prints the same");
    TEST_ASSERT(conv(conv(src, xell, brace), brace, indent) == wantIndent, "brace -> indent writes the same placeholders");
    TEST_ASSERT(conv(src, xell, indentNil).find("class E:\n    nil\n") != std::string::npos,
                "the placeholder uses the target dialect's spelling of none");

    // Back from indent: `none` is kept (it may have been written by hand),
    // and the result parses in every layout - also as a class member.
    std::string back = conv(in, indent, xell);
    TEST_ASSERT(back.find("class E:\n    none\n;\n") != std::string::npos, "indent -> xell keeps the none member");
    TEST_ASSERT(back.find("if true:\n    none\nelse:\n    print(\"never\")\n;\n") != std::string::npos,
                "indent -> xell keeps the none statement");
    TEST_ASSERT(runWithDialect(back, xell) == want, "xell with none members prints the same");
    std::string backBrace = conv(in, indent, brace);
    TEST_ASSERT(backBrace.find("class E {\n    none\n}\n") != std::string::npos, "indent -> brace keeps the none member");
    TEST_ASSERT(runWithDialect(backBrace, brace) == want, "brace with none members prints the same");
    TEST_ASSERT(conv(back, xell, indent) == in, "a second trip through indent changes nothing");

    // Delimited empty blocks round-trip exactly between xell and brace.
    TEST_ASSERT(conv(conv(src, xell, brace), brace, xell) == src, "empty blocks: xell -> brace -> xell is exact");

    // `none` as a member: a no-op in class, struct and interface bodies.
    auto out = runWithDialect("class C:\n    none\n    x = 1\n    none\n;\n"
                              "struct P: none ;\n"
                              "interface J:\n    none\n    fn f(self) ;\n;\n"
                              "class D implements J:\n    fn f(self): give 2 ;\n;\n"
                              "print(C()->x, P(), D()->f())\n", xell);
    TEST_ASSERT(out.size() == 1 && out[0] == "1 P() 2", "none members lower to nothing");

    TEST_PASS("Empty blocks: none placeholder for indent, kept on the way back, valid in every layout");
}

// [Meta] block_start / block_end: custom block words with the xell layout's
// shared chain closer, reserved like keywords; full convert / revert.
static void testCustomBlockDelimiters()
{
    using namespace xell;
    std::cout << "\n--- Custom block delimiters (block_start / block_end) ---\n";
    dialect::XesyConfig xell;
    auto be = dialect::parseXesyContent("[Meta]\nblock_start = \"begin\"\nblock_end = \"end\"\n", "<begin-end>");
    auto brace = dialect::parseXesyContent("[Meta]\nlayout = \"brace\"\n", "<brace>");
    auto indent = dialect::parseXesyContent("[Meta]\nlayout = \"indent\"\n", "<indent>");
    auto conv = [](const std::string &s, const dialect::XesyConfig &a, const dialect::XesyConfig &b)
    { return peg_frontend::XellPegEngine::convertDialect(s, a, b); };

    const std::string src =
        "endpoint = 2   # not the word end\n"
        "fn sign(n):\n"
        "    if n < 0:\n"
        "        give -1\n"
        "    elif n == 0:\n"
        "        give 0\n"
        "    else:\n"
        "        give 1\n"
        "    ;\n"
        ";\n"
        "try:\n"
        "    throw \"x\"\n"
        "catch e:\n"
        "    print(\"caught\")\n"
        ";\n"
        "class E: ;\n"
        "for i in [1, 2]: print(sign(i - endpoint)) ;\n";
    const std::string wantBe =
        "endpoint = 2   # not the word end\n"
        "fn sign(n) begin\n"
        "    if n < 0 begin\n"
        "        give -1\n"
        "    elif n == 0 begin\n"
        "        give 0\n"
        "    else begin\n"
        "        give 1\n"
        "    end\n"
        "end\n"
        "try begin\n"
        "    throw \"x\"\n"
        "catch e begin\n"
        "    print(\"caught\")\n"
        "end\n"
        "class E begin end\n"
        "for i in [1, 2] begin print(sign(i - endpoint)) end\n";
    auto want = runWithDialect(src, xell);
    TEST_ASSERT(want.size() == 3 && want[0] == "caught" && want[1] == "-1" && want[2] == "0", "begin/end sample runs");

    std::string b = conv(src, xell, be);
    TEST_ASSERT(b == wantBe, "xell -> begin/end: delimiters replaced, one end per if / try chain");
    TEST_ASSERT(runWithDialect(b, be) == want, "begin/end program prints the same");
    TEST_ASSERT(conv(b, be, xell) == src, "begin/end -> xell restores the source byte for byte");
    TEST_ASSERT(conv(conv(b, be, brace), brace, be) == b, "begin/end -> brace -> begin/end is exact");
    std::string in = conv(b, be, indent);
    TEST_ASSERT(in == conv(src, xell, indent), "begin/end -> indent equals xell -> indent");
    TEST_ASSERT(in.find("class E:\n    none\n") != std::string::npos, "empty begin/end block -> indented none");
    TEST_ASSERT(runWithDialect(in, indent) == want, "indent version prints the same");
    TEST_ASSERT(conv(in, indent, be).find("class E begin\n    none\nend\n") != std::string::npos,
                "indent -> begin/end keeps the none member");

    // A word delimiter is kept apart from the code next to it.
    TEST_ASSERT(conv("if true:print(1);x = 2\n", xell, be) == "if true begin print(1) end x = 2\n",
                "word delimiters spaced from adjacent code");
    // The words are reserved: a variable named `end` cannot be written in this dialect.
    bool reserved = false;
    try
    {
        conv("end = 1\n", xell, be);
    }
    catch (const ParseError &)
    {
        reserved = true;
    }
    TEST_ASSERT(reserved, "converting a variable named like a block word is refused");

    // Invalid delimiter settings.
    auto rejects = [](const std::string &meta)
    {
        try
        {
            auto cfg = dialect::parseXesyContent("[Meta]\n" + meta, "<bad>");
            peg_frontend::GrammarValidator::validateAndCompile(cfg, nullptr, true);
        }
        catch (const XellError &)
        {
            return true;
        }
        return false;
    };
    TEST_ASSERT(rejects("block_start = \"begin\"\n"), "block_start without block_end is rejected");
    TEST_ASSERT(rejects("layout = \"brace\"\nblock_start = \"a\"\nblock_end = \"b\"\n"), "block words with the brace layout are rejected");
    TEST_ASSERT(rejects("block_start = \"do\"\nblock_end = \"od\"\n"), "a block word spelled like a keyword is rejected");
    TEST_ASSERT(rejects("block_start = \"go\"\nblock_end = \"go\"\n"), "identical block words are rejected");

    // [PEG] rules that place BlockStart / BlockEnd make conversion refuse.
    auto custom = dialect::parseXesyContent(
        "[Meta]\n[PEG]\nWhileStmt <- KW_WHILE SlotCond _ BlockStart _ SlotBody _ BlockEnd { ast_name: WhileStmt }\n", "<peg>");
    bool refused = false;
    try
    {
        conv("x = 1\n", xell, custom);
    }
    catch (const ParseError &e)
    {
        refused = std::string(e.what()).find("redefines block rule 'WhileStmt'") != std::string::npos;
    }
    TEST_ASSERT(refused, "conversion into a dialect whose [PEG] redefines a block rule is refused");

    TEST_PASS("Custom block delimiters: begin/end convert and revert with every layout");
}

int main()
{
    std::cout << "═══════════════════════════════════════════\n";
    std::cout << "  Xell PEG Pipeline Tests (Phases 1–4)\n";
    std::cout << "═══════════════════════════════════════════\n";

    std::string tmpDir = (fs::temp_directory_path() / "xell_peg_pipeline_test").generic_string();
    fs::remove_all(tmpDir);
    fs::create_directories(tmpDir);

    testSectionedXesyAndInheritance(tmpDir);
    testGrammarValidator(tmpDir);
    testPegPrecedenceAndDefaultParity();
    testPegShellBlocks();
    testOrderIndependentSlotsAndKeywordBoundary(tmpDir);
    testIndentLayout(tmpDir);
    testModuleIRDiskCache(tmpDir);
    testMultiGrammarLinkingAndTraceback(tmpDir);
    testReviewGrammarAndLowererFixes(tmpDir);
    testReviewCacheSecurityAndModuleFixes(tmpDir);
    testBringPreservesCallerAndRollback(tmpDir);
    testCorruptIRAndDebugRoundTrip(tmpDir);
    testPegAllConstructs(tmpDir);
    testCustomXesySubExprValidatorAndLayout(tmpDir);
    testCliHardening(tmpDir);
    testKeywordSpanConversion();
    testFullDialectConversion();
    testEmptyBlockConversion();
    testCustomBlockDelimiters();

    fs::remove_all(tmpDir);

    std::cout << "═══════════════════════════════════════════\n";
    std::cout << "  Results: " << g_passed << " passed, " << g_failed << " failed\n";
    std::cout << "═══════════════════════════════════════════\n";
    return (g_failed == 0) ? 0 : 1;
}
