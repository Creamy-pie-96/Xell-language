// =============================================================================
// Shell Chaining Tests
// =============================================================================
// Tests for Xell's shell command chaining operators:
//   |   — pipe operator (builds pipeline strings)
//   &&  — shell AND (execute right only if left succeeds: exit code 0)
//   ||  — shell OR  (execute right only if left fails: exit code non-0)
//   set_e() / unset_e() — exit-on-error mode (like bash set -e)
//   exit_code() — returns last command's exit code
//   Grouping — (expr1 && expr2) || expr3
// =============================================================================

#include <cstdlib>
#include <filesystem>
#include "../src/os/sysinfo.hpp"
#include "../src/interpreter/interpreter.hpp"
#include "../src/lexer/lexer.hpp"
#include "../src/parser/parser.hpp"
#include <iostream>
#include <sstream>
#include <functional>
#include <string>
#include <vector>

using namespace xell;

// ---- Minimal test framework ------------------------------------------------

static int g_passed = 0;
static int g_failed = 0;

static void runTest(const std::string &name, std::function<void()> fn)
{
    try
    {
        fn();
        std::cout << "  PASS: " << name << "\n";
        g_passed++;
    }
    catch (const std::exception &e)
    {
        std::cout << "  FAIL: " << name << "\n        " << e.what() << "\n";
        g_failed++;
    }
}

#define XASSERT(cond)                                                      \
    do                                                                     \
    {                                                                      \
        if (!(cond))                                                       \
        {                                                                  \
            std::ostringstream os;                                         \
            os << "Assertion failed: " #cond " (line " << __LINE__ << ")"; \
            throw std::runtime_error(os.str());                            \
        }                                                                  \
    } while (0)

#define XASSERT_EQ(a, b)                                 \
    do                                                   \
    {                                                    \
        if ((a) != (b))                                  \
        {                                                \
            std::ostringstream os;                       \
            os << "Expected [" << (a) << "] == [" << (b) \
               << "] (line " << __LINE__ << ")";         \
            throw std::runtime_error(os.str());          \
        }                                                \
    } while (0)

// Helper: run Xell source and return the output lines
static std::vector<std::string> runXell(const std::string &source)
{
    Lexer lexer(source);
    auto tokens = lexer.tokenize();
    Parser parser(tokens);
    auto program = parser.parse();
    Interpreter interp;
    interp.run(program);
    return interp.output();
}

// Helper: run Xell source and expect a specific exception type
template <typename ExcType>
static bool expectError(const std::string &source)
{
    try
    {
        runXell(source);
        return false;
    }
    catch (const ExcType &)
    {
        return true;
    }
    catch (...)
    {
        return false;
    }
}

// ============================================================================
// PIPE OPERATOR TESTS
// ============================================================================

void testPipeBasic()
{
    // |> concatenates two strings with " | "
    auto out = runXell(R"(
        result = "ls -la" |> "grep foo"
        print(result)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "ls -la | grep foo");
}

void testPipeChain()
{
    // Multiple pipes chain left-to-right
    auto out = runXell(R"(
        result = "cat file.txt" |> "sort" |> "uniq" |> "head -10"
        print(result)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "cat file.txt | sort | uniq | head -10");
}

void testPipeWithVariables()
{
    auto out = runXell(R"(
        cmd1 = "find . -name '*.cpp'"
        cmd2 = "wc -l"
        pipeline = cmd1 |> cmd2
        print(pipeline)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "find . -name '*.cpp' | wc -l");
}

void testPipeTypeError()
{
    // |> on non-strings should throw TypeError
    XASSERT(expectError<TypeError>("x = 42 |> 10"));
}

void testPipeWithRunCapture()
{
    // Build a pipeline and run it
    auto out = runXell(R"(
        pipeline = "echo hello" |> "cat"
        result = run_capture(pipeline)
        print(result["stdout"])
    )");
    XASSERT_EQ(out.size(), 1u);
    // echo hello | cat should output "hello\n"
    XASSERT(out[0].find("hello") != std::string::npos);
}

// ============================================================================
// SHELL AND (&&) TESTS
// ============================================================================

void testShellAndSuccess()
{
    // 0 (success) && run right → returns right
    auto out = runXell(R"(
        result = run("true") && run("echo done")
        print(result)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "0"); // run("echo done") returns 0
}

void testShellAndFailure()
{
    // non-0 (failure) && don't run right → returns left
    auto out = runXell(R"(
        result = run("false") && run("echo should-not-run")
        print(result)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "1"); // run("false") returns 1, right side not evaluated
}

void testShellAndWithNumbers()
{
    // 0 = success → eval right
    auto out = runXell(R"(
        result = 0 && 42
        print(result)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "42");
}

void testShellAndWithNonZero()
{
    // non-0 = failure → return left
    auto out = runXell(R"(
        result = 1 && 42
        print(result)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "1");
}

void testShellAndShortCircuit()
{
    // Verify right side is NOT evaluated on failure
    // Use a function call with side effect (print) to verify
    auto out = runXell(R"(
        fn side_effect():
            print("side-effect-ran")
            give 99
        ;
        result = 1 && side_effect()
        print(result)
    )");
    // If short-circuit works, side_effect never runs, so only result prints
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "1"); // 1=fail, so left is returned
}

// ============================================================================
// SHELL OR (||) TESTS
// ============================================================================

void testShellOrSuccess()
{
    // 0 (success) || don't run right → returns left
    auto out = runXell(R"(
        result = run("true") || run("echo fallback")
        print(result)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "0"); // run("true") returns 0, right side skipped
}

void testShellOrFailure()
{
    // non-0 (failure) || run right → returns right
    auto out = runXell(R"(
        result = run("false") || run("echo recovered")
        print(result)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "0"); // run("echo recovered") returns 0
}

void testShellOrWithNumbers()
{
    // 0 = success → return left
    auto out = runXell(R"(
        result = 0 || 99
        print(result)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "0");
}

void testShellOrWithNonZero()
{
    // non-0 = failure → eval right
    auto out = runXell(R"(
        result = 1 || 99
        print(result)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "99");
}

void testShellOrShortCircuit()
{
    // Verify right side is NOT evaluated on success
    auto out = runXell(R"(
        fn side_effect():
            print("side-effect-ran")
            give 99
        ;
        result = 0 || side_effect()
        print(result)
    )");
    // If short-circuit works, side_effect never runs, so only result prints
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "0"); // 0=success, so left is returned
}

// ============================================================================
// CHAINING COMBINATIONS
// ============================================================================

void testAndOrChain()
{
    // cmd1 && cmd2 || cmd3
    // true && true || ... → returns cmd2 result (0)
    auto out = runXell(R"(
        result = run("true") && run("true") || run("echo fallback")
        print(result)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "0");
}

void testOrAndChain()
{
    // && has higher precedence than ||
    // run("false") || run("true") && run("echo yes")
    // = run("false") || (run("true") && run("echo yes"))
    // = 1 || (0 && 0) = 1 || 0 = 1 (fail → eval right) = 0
    auto out = runXell(R"(
        result = run("false") || run("true") && run("echo yes")
        print(result)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "0");
}

// ============================================================================
// COMMAND GROUPING WITH PARENTHESES
// ============================================================================

void testGroupedAndOr()
{
    // (cmd1 && cmd2) || cmd3
    // (false && ...) || echo recovered
    // (1) || 0 → 0
    auto out = runXell(R"(
        result = (run("false") && run("echo nope")) || run("echo recovered")
        print(result)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "0"); // echo recovered returns 0
}

void testGroupedOrAnd()
{
    // (cmd1 || cmd2) && cmd3
    // (false || true) && echo done
    // 0 && 0 → 0
    auto out = runXell(R"(
        result = (run("false") || run("true")) && run("echo done")
        print(result)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "0");
}

void testNestedGrouping()
{
    // ((a && b) || c) && d
    auto out = runXell(R"(
        result = ((run("true") && run("true")) || run("echo nope")) && run("echo final")
        print(result)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "0");
}

// ============================================================================
// SET_E / UNSET_E / EXIT_CODE TESTS
// ============================================================================

void testExitCodeAfterSuccess()
{
    auto out = runXell(R"(
        run("true")
        print(exit_code())
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "0");
}

void testExitCodeAfterFailure()
{
    auto out = runXell(R"(
        run("false")
        print(exit_code())
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "1");
}

void testSetEStopsOnFailure()
{
    // set_e + run("false") should throw CommandFailedError
    XASSERT(expectError<CommandFailedError>(R"(
        set_e()
        run("false")
        print("should not reach here")
    )"));
}

void testSetEAllowsSuccess()
{
    // set_e + run("true") should work fine
    auto out = runXell(R"(
        set_e()
        run("true")
        print("ok")
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "ok");
}

void testUnsetEResumesNormal()
{
    // set_e → unset_e → run("false") should NOT throw
    auto out = runXell(R"(
        set_e()
        unset_e()
        run("false")
        print("survived")
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "survived");
}

void testSetEWithRunCapture()
{
    // set_e + run_capture on a failing command should throw
    XASSERT(expectError<CommandFailedError>(R"(
        set_e()
        run_capture("false")
        print("should not reach here")
    )"));
}

void testExitCodeUpdatesOnEachRun()
{
    auto out = runXell(R"(
        run("true")
        print(exit_code())
        run("false")
        print(exit_code())
        run("true")
        print(exit_code())
    )");
    XASSERT_EQ(out.size(), 3u);
    XASSERT_EQ(out[0], "0");
    XASSERT_EQ(out[1], "1");
    XASSERT_EQ(out[2], "0");
}

// ============================================================================
// PIPE + RUN INTEGRATION
// ============================================================================

void testPipeBuildAndRun()
{
    // Build a pipeline string, then execute it
    auto out = runXell(R"(
        result = run_capture("echo hello world" |> "tr 'a-z' 'A-Z'")
        print(result["stdout"])
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT(out[0].find("HELLO WORLD") != std::string::npos);
}

void testPipeWithAndChain()
{
    // Build pipeline then chain: run(pipeline) && run(next)
    auto out = runXell(R"(
        result = run("echo hello" |> "cat") && run("echo done")
        print(result)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "0");
}

// ============================================================================
// MIXED LOGICAL AND SHELL OPERATORS
// ============================================================================

void testShellOpsVsLogicalOps()
{
    // Shell && (0=true) vs logical 'and' (truthy)
    // 0 && 5 → shell: 0 is success → eval right → 5
    // 0 and 5 → logical: 0 is falsy → return 0
    auto out = runXell(R"(
        shell_result = 0 && 5
        logic_result = 0 and 5
        print(shell_result)
        print(logic_result)
    )");
    XASSERT_EQ(out.size(), 2u);
    XASSERT_EQ(out[0], "5"); // shell: 0=success → eval right
    XASSERT_EQ(out[1], "0"); // logical: 0=falsy → return left
}

void testShellOrVsLogicalOr()
{
    // 0 || 5 → shell: 0 is success → return left (0)
    // 0 or 5 → logical: 0 is falsy → eval right (5)
    auto out = runXell(R"(
        shell_result = 0 || 5
        logic_result = 0 or 5
        print(shell_result)
        print(logic_result)
    )");
    XASSERT_EQ(out.size(), 2u);
    XASSERT_EQ(out[0], "0"); // shell: 0=success → return left
    XASSERT_EQ(out[1], "5"); // logical: 0=falsy → eval right
}

// ============================================================================
// WITH MAP RESULTS (run_capture returns {exit_code, stdout, stderr})
// ============================================================================

void testShellAndWithMapResult()
{
    // run_capture returns a map with exit_code → && checks it
    auto out = runXell(R"(
        result = run_capture("true") && run_capture("echo hello")
        print(result["stdout"])
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT(out[0].find("hello") != std::string::npos);
}

void testShellOrWithMapResult()
{
    // run_capture("false") returns map with exit_code=1 → || evals right
    auto out = runXell(R"(
        result = run_capture("false") || run_capture("echo fallback")
        print(result["stdout"])
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT(out[0].find("fallback") != std::string::npos);
}

// ============================================================================
// PRECEDENCE TESTS
// ============================================================================

void testPipeHigherThanAnd()
{
    // "a" | "b" && "c" | "d"
    // Should parse as: ("a" | "b") && ("c" | "d")
    // since | binds tighter than &&
    auto out = runXell(R"(
        result = 0 && ("ls" |> "grep foo")
        print(result)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "ls | grep foo");
}

void testAndHigherThanOr()
{
    // a || b && c  →  a || (b && c)
    // 1 || 0 && 42  →  1 || (0 && 42)  →  1 || 42  →  42 (1=fail so eval right)
    auto out = runXell(R"(
        result = 1 || 0 && 42
        print(result)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "42");
}

void testAllOpsPrecedence()
{
    // || < && < | < or < and  (shell ops have lowest precedence)
    // This ensures logical operators still work in their traditional context
    auto out = runXell(R"(
        a = true and true
        b = false or true
        print(a)
        print(b)
    )");
    XASSERT_EQ(out.size(), 2u);
    XASSERT_EQ(out[0], "true");
    XASSERT_EQ(out[1], "true");
}

// ============================================================================
// LEXER TOKEN TESTS
// ============================================================================

void testLexerPipeToken()
{
    Lexer lexer("a |> b");
    auto tokens = lexer.tokenize();
    XASSERT(tokens.size() >= 3);
    XASSERT(tokens[1].type == TokenType::PIPE);
    XASSERT_EQ(tokens[1].value, "|>");
}

void testLexerAmpAmpToken()
{
    Lexer lexer("a && b");
    auto tokens = lexer.tokenize();
    XASSERT(tokens.size() >= 3);
    XASSERT(tokens[1].type == TokenType::AMP_AMP);
    XASSERT_EQ(tokens[1].value, "&&");
}

void testLexerPipePipeToken()
{
    Lexer lexer("a || b");
    auto tokens = lexer.tokenize();
    XASSERT(tokens.size() >= 3);
    XASSERT(tokens[1].type == TokenType::PIPE_PIPE);
    XASSERT_EQ(tokens[1].value, "||");
}

void testLexerSingleAmpToken()
{
    // Single & is now the bitwise AND token (AMP)
    Lexer lexer("a & b");
    auto tokens = lexer.tokenize();
    XASSERT(tokens.size() >= 3);
    XASSERT(tokens[1].type == TokenType::AMP);
    XASSERT_EQ(tokens[1].value, "&");
}

// ============================================================================
// PHASE 1: SHELL BLOCK LEXER TESTS
// ============================================================================

void testLexerShellBlockPlain()
{
    Lexer lexer("shell { echo hello }");
    auto tokens = lexer.tokenize();
    XASSERT(tokens.size() >= 2);
    XASSERT(tokens[0].type == TokenType::SHELL);
    XASSERT(tokens[1].type == TokenType::RAW_SHELL_BLOCK);
    XASSERT_EQ(tokens[1].line, 1);
    XASSERT_EQ(tokens[1].segments.size(), 1u);
    XASSERT(!tokens[1].segments[0].isExpr);
    XASSERT_EQ(tokens[1].segments[0].text, " echo hello ");
}

void testLexerShellBlockCaptureNoArgs()
{
    Lexer lexer("shell->capture { echo hello }");
    auto tokens = lexer.tokenize();
    XASSERT(tokens.size() >= 4);
    XASSERT(tokens[0].type == TokenType::SHELL);
    XASSERT(tokens[1].type == TokenType::ARROW);
    XASSERT(tokens[2].type == TokenType::IDENTIFIER);
    XASSERT_EQ(tokens[2].value, "capture");
    XASSERT(tokens[3].type == TokenType::RAW_SHELL_BLOCK);
}

void testLexerShellBlockCaptureWithArgs()
{
    Lexer lexer("shell->capture(timeout: 5, cwd: \"/tmp\") { ls }");
    auto tokens = lexer.tokenize();
    XASSERT(tokens.size() >= 10);
    XASSERT(tokens[0].type == TokenType::SHELL);
    XASSERT(tokens[1].type == TokenType::ARROW);
    XASSERT(tokens[2].type == TokenType::IDENTIFIER);
    XASSERT_EQ(tokens[2].value, "capture");
    XASSERT(tokens[3].type == TokenType::LPAREN);
    bool foundBlock = false;
    for (const auto &tok : tokens)
    {
        if (tok.type == TokenType::RAW_SHELL_BLOCK)
        {
            foundBlock = true;
            XASSERT_EQ(tok.segments.size(), 1u);
            XASSERT_EQ(tok.segments[0].text, " ls ");
        }
    }
    XASSERT(foundBlock);
}

void testLexerShellBlockPlainWithArgs()
{
    Lexer lexer("shell(check: false) { ls }");
    auto tokens = lexer.tokenize();
    XASSERT(tokens[0].type == TokenType::SHELL);
    XASSERT(tokens[1].type == TokenType::LPAREN);
    bool foundBlock = false;
    for (const auto &tok : tokens)
    {
        if (tok.type == TokenType::RAW_SHELL_BLOCK)
        {
            foundBlock = true;
            XASSERT_EQ(tok.segments.size(), 1u);
            XASSERT_EQ(tok.segments[0].text, " ls ");
        }
    }
    XASSERT(foundBlock);
}

void testLexerShellBlockVarExpansion()
{
    Lexer lexer("shell { echo ${var} }");
    auto tokens = lexer.tokenize();
    XASSERT(tokens.size() >= 2);
    XASSERT(tokens[1].type == TokenType::RAW_SHELL_BLOCK);
    XASSERT_EQ(tokens[1].segments.size(), 1u);
    XASSERT(!tokens[1].segments[0].isExpr);
    XASSERT_EQ(tokens[1].segments[0].text, " echo ${var} ");
}

void testLexerShellBlockBraceExpansion()
{
    Lexer lexer("shell { echo {a,b} }");
    auto tokens = lexer.tokenize();
    XASSERT(tokens.size() >= 2);
    XASSERT(tokens[1].type == TokenType::RAW_SHELL_BLOCK);
    XASSERT_EQ(tokens[1].segments.size(), 1u);
    XASSERT(!tokens[1].segments[0].isExpr);
    XASSERT_EQ(tokens[1].segments[0].text, " echo {a,b} ");
}

void testLexerShellBlockFunctionDef()
{
    Lexer lexer("shell { f() { echo 1; } }");
    auto tokens = lexer.tokenize();
    XASSERT(tokens.size() >= 2);
    XASSERT(tokens[1].type == TokenType::RAW_SHELL_BLOCK);
    XASSERT_EQ(tokens[1].segments.size(), 1u);
    XASSERT(!tokens[1].segments[0].isExpr);
    XASSERT_EQ(tokens[1].segments[0].text, " f() { echo 1; } ");
}

void testLexerShellBlockBracesInQuotes()
{
    Lexer lexer("shell { echo '{' and '}' and \"{\" and \"}\" }");
    auto tokens = lexer.tokenize();
    XASSERT(tokens.size() >= 2);
    XASSERT(tokens[1].type == TokenType::RAW_SHELL_BLOCK);
    XASSERT_EQ(tokens[1].segments.size(), 1u);
    XASSERT(!tokens[1].segments[0].isExpr);
    XASSERT_EQ(tokens[1].segments[0].text, " echo '{' and '}' and \"{\" and \"}\" ");
}

void testLexerShellBlockComments()
{
    Lexer lexer("shell {\n# comment with { and }\necho 1\n}");
    auto tokens = lexer.tokenize();
    XASSERT(tokens.size() >= 2);
    XASSERT(tokens[1].type == TokenType::RAW_SHELL_BLOCK);
    XASSERT_EQ(tokens[1].segments.size(), 1u);
    XASSERT(!tokens[1].segments[0].isExpr);
    XASSERT_EQ(tokens[1].segments[0].text, "\n# comment with { and }\necho 1\n");
}

void testLexerShellBlockEscapedBraces()
{
    Lexer lexer("shell { echo \\{ and \\} }");
    auto tokens = lexer.tokenize();
    XASSERT(tokens.size() >= 2);
    XASSERT(tokens[1].type == TokenType::RAW_SHELL_BLOCK);
    XASSERT_EQ(tokens[1].segments.size(), 1u);
    XASSERT(!tokens[1].segments[0].isExpr);
    XASSERT_EQ(tokens[1].segments[0].text, " echo \\{ and \\} ");
}

void testLexerShellBlockAtInSingleQuotes()
{
    Lexer lexer("shell { echo '@{literal}' }");
    auto tokens = lexer.tokenize();
    XASSERT(tokens.size() >= 2);
    XASSERT(tokens[1].type == TokenType::RAW_SHELL_BLOCK);
    XASSERT_EQ(tokens[1].segments.size(), 1u);
    XASSERT(!tokens[1].segments[0].isExpr);
    XASSERT_EQ(tokens[1].segments[0].text, " echo '@{literal}' ");
}

void testLexerShellBlockEscapedAt()
{
    Lexer lexer("shell { echo \\@{literal} }");
    auto tokens = lexer.tokenize();
    XASSERT(tokens.size() >= 2);
    XASSERT(tokens[1].type == TokenType::RAW_SHELL_BLOCK);
    XASSERT_EQ(tokens[1].segments.size(), 1u);
    XASSERT(!tokens[1].segments[0].isExpr);
    XASSERT_EQ(tokens[1].segments[0].text, " echo @{literal} ");
}

void testLexerShellBlockDictInInterpolation()
{
    Lexer lexer("shell { echo @{{\"a\": 1, \"b\": {2: 3}}} }");
    auto tokens = lexer.tokenize();
    XASSERT(tokens.size() >= 2);
    XASSERT(tokens[1].type == TokenType::RAW_SHELL_BLOCK);
    XASSERT_EQ(tokens[1].segments.size(), 3u);
    XASSERT(!tokens[1].segments[0].isExpr);
    XASSERT_EQ(tokens[1].segments[0].text, " echo ");
    XASSERT(tokens[1].segments[1].isExpr);
    XASSERT_EQ(tokens[1].segments[1].text, "{\"a\": 1, \"b\": {2: 3}}");
    XASSERT_EQ((int)tokens[1].segments[1].quoteContext, (int)ShellQuoteContext::UNQUOTED);
    XASSERT(!tokens[1].segments[2].isExpr);
    XASSERT_EQ(tokens[1].segments[2].text, " ");
}

void testLexerShellBlockUnclosedBlock()
{
    bool threw = false;
    int errLine = -1;
    try
    {
        Lexer lexer("shell {\n  echo unclosed");
        lexer.tokenize();
    }
    catch (const LexerError &e)
    {
        threw = true;
        errLine = e.line();
    }
    XASSERT(threw);
    XASSERT_EQ(errLine, 1); // Reported at the line of the opening brace
}

void testLexerShellBlockEmpty()
{
    Lexer lexer("shell {}");
    auto tokens = lexer.tokenize();
    XASSERT(tokens.size() >= 2);
    XASSERT(tokens[1].type == TokenType::RAW_SHELL_BLOCK);
    XASSERT(tokens[1].segments.empty());
}

void testLexerShellBlockInterleaved()
{
    Lexer lexer("shell { cp @{src} @{dest} }");
    auto tokens = lexer.tokenize();
    XASSERT(tokens.size() >= 2);
    XASSERT(tokens[1].type == TokenType::RAW_SHELL_BLOCK);
    XASSERT_EQ(tokens[1].segments.size(), 5u);
    XASSERT(!tokens[1].segments[0].isExpr);
    XASSERT_EQ(tokens[1].segments[0].text, " cp ");
    XASSERT(tokens[1].segments[1].isExpr);
    XASSERT_EQ(tokens[1].segments[1].text, "src");
    XASSERT_EQ((int)tokens[1].segments[1].quoteContext, (int)ShellQuoteContext::UNQUOTED);
    XASSERT(!tokens[1].segments[2].isExpr);
    XASSERT_EQ(tokens[1].segments[2].text, " ");
    XASSERT(tokens[1].segments[3].isExpr);
    XASSERT_EQ(tokens[1].segments[3].text, "dest");
    XASSERT(!tokens[1].segments[4].isExpr);
    XASSERT_EQ(tokens[1].segments[4].text, " ");
}

void testLexerShellBlockDoubleQuoteInterpolation()
{
    Lexer lexer("shell { echo \"hello @{name}!\" }");
    auto tokens = lexer.tokenize();
    XASSERT(tokens.size() >= 2);
    XASSERT(tokens[1].type == TokenType::RAW_SHELL_BLOCK);
    XASSERT_EQ(tokens[1].segments.size(), 3u);
    XASSERT(!tokens[1].segments[0].isExpr);
    XASSERT_EQ(tokens[1].segments[0].text, " echo \"hello ");
    XASSERT(tokens[1].segments[1].isExpr);
    XASSERT_EQ(tokens[1].segments[1].text, "name");
    XASSERT_EQ((int)tokens[1].segments[1].quoteContext, (int)ShellQuoteContext::DOUBLE_QUOTES);
    XASSERT(!tokens[1].segments[2].isExpr);
    XASSERT_EQ(tokens[1].segments[2].text, "!\" ");
}

void testLexerShellBlockCommandSubstRejection()
{
    bool threw = false;
    try
    {
        Lexer lexer("shell { echo \"$(echo @{x})\" }");
        lexer.tokenize();
    }
    catch (const LexerError &e)
    {
        threw = true;
        std::string msg = e.what();
        XASSERT(msg.find("command substitution") != std::string::npos);
    }
    XASSERT(threw);
}

// ============================================================================
// PARSER TESTS (PHASE 2)
// ============================================================================

static Program parseXell(const std::string &code)
{
    Lexer lexer(code);
    auto tokens = lexer.tokenize();
    Parser parser(tokens);
    return parser.parse();
}

void testParserShellBlockPlain()
{
    auto prog = parseXell("shell { echo \"hello\" }");
    XASSERT_EQ(prog.statements.size(), 1u);
    auto *stmt = dynamic_cast<ExprStmt *>(prog.statements[0].get());
    XASSERT(stmt != nullptr);
    auto *block = dynamic_cast<ShellBlock *>(stmt->expr.get());
    XASSERT(block != nullptr);
    XASSERT(block->mode == ShellBlockMode::PLAIN);
    XASSERT(block->options.empty());
    XASSERT_EQ(block->segments.size(), 1u);
    XASSERT(!block->segments[0].isExpr);
    XASSERT_EQ(block->segments[0].text, " echo \"hello\" ");
    XASSERT(block->interpolatedExprs.empty());
}

void testParserShellBlockCaptureNoArgs()
{
    auto prog = parseXell("shell->capture { echo 1 }");
    XASSERT_EQ(prog.statements.size(), 1u);
    auto *stmt = dynamic_cast<ExprStmt *>(prog.statements[0].get());
    XASSERT(stmt != nullptr);
    auto *block = dynamic_cast<ShellBlock *>(stmt->expr.get());
    XASSERT(block != nullptr);
    XASSERT(block->mode == ShellBlockMode::CAPTURE);
    XASSERT(block->options.empty());
}

void testParserShellBlockCaptureEmptyArgs()
{
    auto prog = parseXell("shell->capture() { echo 1 }");
    XASSERT_EQ(prog.statements.size(), 1u);
    auto *stmt = dynamic_cast<ExprStmt *>(prog.statements[0].get());
    XASSERT(stmt != nullptr);
    auto *block = dynamic_cast<ShellBlock *>(stmt->expr.get());
    XASSERT(block != nullptr);
    XASSERT(block->mode == ShellBlockMode::CAPTURE);
    XASSERT(block->options.empty());
}

void testParserShellBlockCaptureWithOptions()
{
    auto prog = parseXell("shell->capture(timeout: 10, check: true, stdin: \"closed\") { echo 1 }");
    XASSERT_EQ(prog.statements.size(), 1u);
    auto *stmt = dynamic_cast<ExprStmt *>(prog.statements[0].get());
    XASSERT(stmt != nullptr);
    auto *block = dynamic_cast<ShellBlock *>(stmt->expr.get());
    XASSERT(block != nullptr);
    XASSERT(block->mode == ShellBlockMode::CAPTURE);
    XASSERT_EQ(block->options.size(), 3u);
    XASSERT_EQ(block->options[0].name, "timeout");
    auto *num = dynamic_cast<IntLiteral *>(block->options[0].value.get());
    XASSERT(num != nullptr && num->value == 10);
    XASSERT_EQ(block->options[1].name, "check");
    auto *b = dynamic_cast<BoolLiteral *>(block->options[1].value.get());
    XASSERT(b != nullptr && b->value == true);
    XASSERT_EQ(block->options[2].name, "stdin");
    auto *s = dynamic_cast<StringLiteral *>(block->options[2].value.get());
    XASSERT(s != nullptr && s->value == "closed");
}

void testParserShellBlockAllValidOptions()
{
    auto prog = parseXell("shell->capture(timeout: 5, max_output: 1024, stdin: \"inherit\", check: false, cwd: \"/tmp\", env: {\"K\": \"V\"}) { ls }");
    XASSERT_EQ(prog.statements.size(), 1u);
    auto *stmt = dynamic_cast<ExprStmt *>(prog.statements[0].get());
    XASSERT(stmt != nullptr);
    auto *block = dynamic_cast<ShellBlock *>(stmt->expr.get());
    XASSERT(block != nullptr);
    XASSERT_EQ(block->options.size(), 6u);
}

void testParserShellBlockMultilineOptions()
{
    auto prog = parseXell(R"(
        result = shell->capture(
            timeout=30,
            max_output=16777216,
            stdin="closed",
            check=false,
            cwd="/tmp",
            env={"GREETING": "hi"},
        )
        {
            echo "$GREETING"
        }
    )");
    XASSERT_EQ(prog.statements.size(), 1u);
    auto *stmt = dynamic_cast<Assignment *>(prog.statements[0].get());
    XASSERT(stmt != nullptr);
    auto *block = dynamic_cast<ShellBlock *>(stmt->value.get());
    XASSERT(block != nullptr);
    XASSERT_EQ(block->options.size(), 6u);
    XASSERT_EQ(block->options[0].name, "timeout");
    XASSERT_EQ(block->options[1].name, "max_output");
    XASSERT_EQ(block->options[2].name, "stdin");
    XASSERT_EQ(block->options[3].name, "check");
    XASSERT_EQ(block->options[4].name, "cwd");
    XASSERT_EQ(block->options[5].name, "env");

    auto out = runXell(R"(
        res = shell->capture(
            timeout=10,
            max_output=1048576,
            stdin="closed",
            check=false,
            cwd=".",
            env={"CUSTOM_VAR": "multiline_ok"}
        )
        {
            echo "$CUSTOM_VAR"
        }
        print(res->stdout)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT(out[0].find("multiline_ok") != std::string::npos);
}

void testParserShellBlockUnknownOptionRejection()
{
    bool threw = false;
    try
    {
        parseXell("shell->capture(foo: 123) { echo 1 }");
    }
    catch (const ParseError &e)
    {
        threw = true;
        std::string msg = e.what();
        XASSERT(msg.find("Unknown shell block option 'foo'") != std::string::npos);
    }
    XASSERT(threw);
}

void testParserShellBlockDuplicateOptionRejection()
{
    bool threw = false;
    try
    {
        parseXell("shell->capture(timeout: 5, timeout: 10) { echo 1 }");
    }
    catch (const ParseError &e)
    {
        threw = true;
        std::string msg = e.what();
        XASSERT(msg.find("Duplicate shell block option 'timeout'") != std::string::npos);
    }
    XASSERT(threw);
}

void testParserShellBlockPositionalOptionRejection()
{
    bool threw = false;
    try
    {
        // The first positional argument is the shell name; later ones must be named.
        parseXell("shell->capture(bash, 10) { echo 1 }");
    }
    catch (const ParseError &e)
    {
        threw = true;
        std::string msg = e.what();
        XASSERT(msg.find("named arguments") != std::string::npos);
    }
    XASSERT(threw);
}

void testParserShellBlockInvalidMethodRejection()
{
    bool threw = false;
    try
    {
        parseXell("shell->exec { echo 1 }");
    }
    catch (const ParseError &e)
    {
        threw = true;
        std::string msg = e.what();
        XASSERT(msg.find("capture") != std::string::npos);
    }
    XASSERT(threw);
}

void testParserShellBlockMissingBrace()
{
    bool threw = false;
    try
    {
        parseXell("shell;");
    }
    catch (const ParseError &e)
    {
        threw = true;
        std::string msg = e.what();
        XASSERT(msg.find("Expected '{'") != std::string::npos);
    }
    XASSERT(threw);
}

void testParserShellBlockWithInterpolations()
{
    auto prog = parseXell("shell { echo @{x + 1} and @{name} }");
    XASSERT_EQ(prog.statements.size(), 1u);
    auto *stmt = dynamic_cast<ExprStmt *>(prog.statements[0].get());
    XASSERT(stmt != nullptr);
    auto *block = dynamic_cast<ShellBlock *>(stmt->expr.get());
    XASSERT(block != nullptr);
    XASSERT_EQ(block->interpolatedExprs.size(), 2u);

    auto *bin = dynamic_cast<BinaryExpr *>(block->interpolatedExprs[0].get());
    XASSERT(bin != nullptr);
    XASSERT_EQ(bin->op, "+");
    auto *id = dynamic_cast<Identifier *>(bin->left.get());
    XASSERT(id != nullptr && id->name == "x");
    auto *lit = dynamic_cast<IntLiteral *>(bin->right.get());
    XASSERT(lit != nullptr && lit->value == 1);

    auto *id2 = dynamic_cast<Identifier *>(block->interpolatedExprs[1].get());
    XASSERT(id2 != nullptr && id2->name == "name");
}

void testParserShellBlockInterpolationError()
{
    bool threw = false;
    try
    {
        parseXell("shell { echo @{1 +} }");
    }
    catch (const ParseError &e)
    {
        threw = true;
    }
    XASSERT(threw);
}

void testParserShellBlockInterpolationUnexpectedToken()
{
    bool threw = false;
    try
    {
        parseXell("shell { echo @{x 123} }");
    }
    catch (const ParseError &e)
    {
        threw = true;
        std::string msg = e.what();
        XASSERT(msg.find("Unexpected token in @{...} expression") != std::string::npos);
    }
    XASSERT(threw);
}

void testParserShellBlockAsExpressionAssignment()
{
    auto prog = parseXell("res = shell->capture() { ls }");
    XASSERT_EQ(prog.statements.size(), 1u);
    auto *assign = dynamic_cast<Assignment *>(prog.statements[0].get());
    XASSERT(assign != nullptr);
    XASSERT_EQ(assign->name, "res");
    auto *block = dynamic_cast<ShellBlock *>(assign->value.get());
    XASSERT(block != nullptr);
    XASSERT(block->mode == ShellBlockMode::CAPTURE);
}

void testParserShellBlockChainedMemberAccess()
{
    auto prog = parseXell("out = shell->capture() { ls }->stdout");
    XASSERT_EQ(prog.statements.size(), 1u);
    auto *assign = dynamic_cast<Assignment *>(prog.statements[0].get());
    XASSERT(assign != nullptr);
    XASSERT_EQ(assign->name, "out");
    auto *mem = dynamic_cast<MemberAccess *>(assign->value.get());
    XASSERT(mem != nullptr);
    XASSERT_EQ(mem->member, "stdout");
    auto *block = dynamic_cast<ShellBlock *>(mem->object.get());
    XASSERT(block != nullptr);
    XASSERT(block->mode == ShellBlockMode::CAPTURE);
}

// ============================================================================
// RUNTIME TESTS (PHASE 3 & 4)
// ============================================================================

void testShellBlockPlainSuccess()
{
    auto out = runXell(R"(
        shell { true }
        print("ok")
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "ok");
}

void testShellBlockPlainFailureRaises()
{
    bool threw = false;
    try
    {
        runXell(R"(
            shell { exit 42 }
        )");
    }
    catch (const ShellProcessError &e)
    {
        threw = true;
        XASSERT_EQ(e.exitCode, 42);
    }
    XASSERT(threw);
}

void testShellBlockPlainCheckFalse()
{
    auto out = runXell(R"(
        code = shell(check: false) { exit 42 }
        print(code)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "42");
}

void testShellBlockCaptureSuccess()
{
    auto out = runXell(R"(
        res = shell->capture() { echo "captured output" }
        print(res->code)
        print(res->signal)
        print(res->success)
        print(res->stdout)
    )");
    XASSERT_EQ(out.size(), 4u);
    XASSERT_EQ(out[0], "0");
    XASSERT_EQ(out[1], "0");
    XASSERT_EQ(out[2], "true");
    XASSERT(out[3].find("captured output") != std::string::npos);
}

void testShellBlockCaptureStderr()
{
    auto out = runXell(R"(
        res = shell->capture() { echo "err output" >&2 }
        print(res->stderr)
        print(res->stdout)
    )");
    XASSERT_EQ(out.size(), 2u);
    XASSERT(out[0].find("err output") != std::string::npos);
    XASSERT_EQ(out[1], "");
}

void testShellBlockCaptureNonZeroNoCheck()
{
    auto out = runXell(R"(
        res = shell->capture() { echo "before exit"; exit 7 }
        print(res->code)
        print(res->success)
        print(res->stdout)
    )");
    XASSERT_EQ(out.size(), 3u);
    XASSERT_EQ(out[0], "7");
    XASSERT_EQ(out[1], "false");
    XASSERT(out[2].find("before exit") != std::string::npos);
}

void testShellBlockCaptureCheckTrueRaises()
{
    bool threw = false;
    try
    {
        runXell(R"(
            shell->capture(check: true) { echo "error message" >&2; exit 5 }
        )");
    }
    catch (const ShellProcessError &e)
    {
        threw = true;
        XASSERT_EQ(e.exitCode, 5);
        XASSERT(e.stderrStr.find("error message") != std::string::npos);
    }
    XASSERT(threw);
}

void testShellBlockSignalDeath()
{
    auto out = runXell(R"(
        res = shell->capture() { kill -SEGV $$ }
        print(res->signal)
        print(res->success)
    )");
    XASSERT_EQ(out.size(), 2u);
    XASSERT_EQ(out[0], "11");
    XASSERT_EQ(out[1], "false");

    auto out2 = runXell(R"(
        res = shell->capture { kill -9 $$ }
        print(res->signal)
        print(res->success)
    )");
    XASSERT_EQ(out2.size(), 2u);
    XASSERT_EQ(out2[0], "9");
    XASSERT_EQ(out2[1], "false");
}

void testShellBlockTimeout()
{
    bool threw = false;
    try
    {
        runXell(R"(
            shell->capture(timeout: 0.2) { sleep 5 }
        )");
    }
    catch (const ShellTimeoutError &e)
    {
        threw = true;
    }
    XASSERT(threw);

    auto out = runXell(R"(
        try :
            shell->capture(timeout: 1) { sleep 1000 & sleep 1000 }
            print("FAILED")
        
        catch e :
            print(e->type)
        ;
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "ProcessError");
    // No `sleep 1000` may survive the timeout kill.
    bool survivor = false;
    for (auto &p : xell::os::listProcesses())
    {
        std::string n = p.name;
        if (n == "sleep" || n == "sleep.exe")
#ifdef _WIN32
            survivor = true; // Windows reports no arguments; any sleep is ours
#else
            survivor = survivor || p.cmdline.find("1000") != std::string::npos;
#endif
    }
    XASSERT(!survivor);
}

void testShellBlockOutputLimit()
{
    bool threw = false;
    try
    {
        runXell(R"(
            shell->capture(max_output: 50) { yes "output limit test data" }
        )");
    }
    catch (const ShellOutputLimitError &e)
    {
        threw = true;
        XASSERT(!e.stdoutStr.empty());
    }
    XASSERT(threw);

    auto out = runXell(R"(
        try :
            shell->capture(max_output: 1000) { yes }
            print("FAILED")
        
        catch e :
            print(e->type)
            print(str(size(e->stdout) > 0))
        ;
    )");
    XASSERT_EQ(out.size(), 2u);
    XASSERT_EQ(out[0], "ProcessError");
    XASSERT_EQ(out[1], "true");
}

void testShellBlockStdinClosedDefault()
{
    auto out = runXell(R"(
        res = shell->capture() { cat }
        print(res->code)
        print(res->stdout)
    )");
    XASSERT_EQ(out.size(), 2u);
    XASSERT_EQ(out[0], "0");
    XASSERT_EQ(out[1], "");
}


// ---- One engine: run / run_capture / $ / shell{} -----------------------------
// These name `sh` explicitly, so they behave the same on every OS (Windows:
// Git for Windows' sh).

void testShellNamedPositional()
{
    auto out = runXell(R"(
        r = shell->capture(sh) { echo "named shell" }
        print(r->stdout)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT(out[0].find("named shell") != std::string::npos);
}

void testShellOptionAsKeywordName()
{
    auto out = runXell(R"(
        r = shell->capture(shell: "sh", stderr: "merge") { echo out; echo err 1>&2 }
        print(r->stdout)
        print(r->stderr == "")
    )");
    XASSERT_EQ(out.size(), 2u);
    XASSERT(out[0].find("out") != std::string::npos && out[0].find("err") != std::string::npos);
    XASSERT_EQ(out[1], "true");
}

void testShellInterpolationCannotInject()
{
    auto out = runXell(R"(
        evil = "x\"; echo INJECTED; \"y"
        r = shell->capture(sh) { printf '%s' @{evil} }
        print(r->stdout)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "x\"; echo INJECTED; \"y");
}

void testShellInputAndNullStderr()
{
    auto out = runXell(R"(
        r = shell->capture(sh, input: "abc\n", stderr: "null") { tr a-z A-Z; echo hidden 1>&2 }
        print(r->stdout)
        print(r->stderr == "")
    )");
    XASSERT_EQ(out.size(), 2u);
    XASSERT(out[0].find("ABC") != std::string::npos);
    XASSERT_EQ(out[1], "true");
}

void testShellBinaryOutput()
{
    auto out = runXell(R"(
        r = shell->capture(sh, binary: true) { printf '\377\001' }
        print(type(r->stdout), len(r->stdout))
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "bytes 2");
}

void testRunCaptureListNoShell()
{
    auto out = runXell(R"(
        r = run_capture(["sh", "-c", "printf '%s|' \"$@\"", "sh", "a b", "c;d"])
        print(r["stdout"])
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "a b|c;d|");
}

void testRunCaptureOptions()
{
    auto out = runXell(R"(
        r = run_capture("cat", shell: "sh", input: "fed")
        print(r["stdout"])
        r = run_capture("echo x; exit 3", shell: "sh")
        print(r["exit_code"])
    )");
    XASSERT_EQ(out.size(), 2u);
    XASSERT_EQ(out[0], "fed");
    XASSERT_EQ(out[1], "3");
}

void testRunCheckTimeoutAndBadKeyword()
{
    XASSERT(expectError<ShellProcessError>(R"(run_capture("exit 4", shell: "sh", check: true))"));
    XASSERT(expectError<ShellTimeoutError>(R"(run("sleep 5", shell: "sh", timeout: 0.3))"));
    XASSERT(expectError<TypeError>(R"(run_capture("echo x", timout: 1))"));
    XASSERT(expectError<TypeError>(R"(len("abc", shell: "sh"))"));
    XASSERT(expectError<ValueError>(R"(run(["echo", "x"], shell: "sh"))"));
}

void testShellNameErrors()
{
#ifdef _WIN32
    auto out = runXell(R"(
        r = shell->capture(cmd) { echo from cmd }
        print(r->stdout)
    )");
    XASSERT(out[0].find("from cmd") != std::string::npos);
#else
    XASSERT(expectError<ProcessError>(R"(shell(cmd) { echo hi })"));
#endif
    XASSERT(expectError<ProcessError>(R"(shell(no_such_shell_xyz) { echo hi })"));
}

void testDollarUsesEngine()
{
    auto out = runXell(R"(
        x = $ echo one
        print(x)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT(out[0].find("one") != std::string::npos);
}

void testShellBlockCwd()
{
    // The temp folder: /tmp, /var/folders/.../T (macOS), C:/.../Temp (Windows).
    std::filesystem::path tmp = std::filesystem::temp_directory_path().lexically_normal();
    if (tmp.filename().empty())
        tmp = tmp.parent_path();
    auto out = runXell("res = shell->capture(cwd: \"" + tmp.generic_string() + "\") { pwd -P }\n"
                       "print(res->stdout)\n");
    XASSERT_EQ(out.size(), 1u);
    // pwd -P may spell the folder differently (/private/..., /c/...):
    // compare the last component, case-insensitively.
    auto lower = [](std::string s)
    { for (auto &c : s) c = (char)std::tolower((unsigned char)c); return s; };
    std::string got = out[0];
    while (!got.empty() && (got.back() == '\n' || got.back() == '\r' || got.back() == '/'))
        got.pop_back();
    std::string last = got.substr(got.find_last_of('/') + 1);
    XASSERT_EQ(lower(last), lower(tmp.filename().string()));
}

void testShellBlockEnv()
{
    auto out = runXell(R"(
        res = shell->capture(env: {"TEST_VAR_XYZ": "custom_val_123"}) { echo $TEST_VAR_XYZ }
        print(res->stdout)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT(out[0].find("custom_val_123") != std::string::npos);
}

void testShellBlockUserEnvXellPrefixRejected()
{
    bool threw = false;
    try
    {
        runXell(R"(
            shell->capture(env: {"XELL_MY_VAR": "bad"}) { echo 1 }
        )");
    }
    catch (const ValueError &e)
    {
        threw = true;
        std::string msg = e.what();
        XASSERT(msg.find("XELL_") != std::string::npos);
    }
    XASSERT(threw);
}

void testShellBlockFailFast()
{
    auto out = runXell(R"(
        res = shell->capture() {
            false
            echo "after false"
        }
        print(res->code)
        print(res->stdout)
    )");
    XASSERT_EQ(out.size(), 2u);
    XASSERT(out[0] != "0");
    XASSERT(out[1].find("after false") == std::string::npos);
}

void testShellBlockLossyUtf8()
{
    auto out = runXell(R"(
        res = shell->capture() { printf '\xff\xfe\xfd' }
        print(res->code)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "0");
}

void testShellBlockChaining()
{
    auto out = runXell(R"(
        res1 = shell->capture() { true } && shell->capture() { echo "second" }
        print(res1->stdout)
        res2 = shell->capture() { false } || shell->capture() { echo "fallback" }
        print(res2->stdout)
    )");
    XASSERT_EQ(out.size(), 2u);
    XASSERT(out[0].find("second") != std::string::npos);
    XASSERT(out[1].find("fallback") != std::string::npos);
}

// ============================================================================
// INTERPOLATION TESTS (PHASE 5)
// ============================================================================

void testShellBlockInterpolationScalarUnquoted()
{
    auto out = runXell(R"(
        x = "hello world"
        res = shell->capture() { echo @{x} }
        print(res->stdout)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "hello world\n");
}

void testShellBlockInterpolationScalarDoubleQuotes()
{
    auto out = runXell(R"(
        x = "world"
        res = shell->capture() { echo "hello @{x}!" }
        print(res->stdout)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "hello world!\n");
}

void testShellBlockInterpolationSingleQuotesLiteral()
{
    auto out = runXell(R"(
        x = "world"
        res = shell->capture() { echo '@{x}' }
        print(res->stdout)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "@{x}\n");
}

void testShellBlockInterpolationInjectionSafety()
{
    auto out = runXell(R"(
        malicious = "; echo INJECTED; #"
        res = shell->capture() { echo @{malicious} }
        print(res->stdout)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "; echo INJECTED; #\n");
}

void testShellBlockInterpolationFilenameInert()
{
    auto out = runXell(R"(
        filename = "; rm -rf ~"
        res = shell->capture() { echo @{filename} }
        print(res->stdout)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "; rm -rf ~\n");
}

void testShellBlockInterpolationList()
{
    auto out = runXell(R"(
        items = ["foo bar", "baz", "qux"]
        res = shell->capture() { printf '[%s]\n' @{items} }
        print(res->stdout)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "[foo bar]\n[baz]\n[qux]\n");
}

void testShellBlockInterpolationEmptyList()
{
    auto out = runXell(R"(
        items = []
        res = shell->capture() { echo start @{items} end }
        print(res->stdout)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "start end\n");
}

void testShellBlockInterpolationDictRejected()
{
    bool threw = false;
    try
    {
        runXell(R"(
            d = {"a": 1}
            shell { echo @{d} }
        )");
    }
    catch (const TypeError &e)
    {
        threw = true;
        std::string msg = e.what();
        XASSERT(msg.find("Dictionary interpolation") != std::string::npos);
    }
    XASSERT(threw);
}

void testShellBlockInterpolationNumbersAndBools()
{
    auto out = runXell(R"(
        a = 123
        b = true
        res = shell->capture() { echo @{a} @{b} }
        print(res->stdout)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "123 true\n");
}

void testShellBlockMultipleInterpolations()
{
    auto out = runXell(R"(
        first = "Alice"
        last = "Smith"
        res = shell->capture() { echo @{first} @{last} }
        print(res->stdout)
    )");
    XASSERT_EQ(out.size(), 1u);
    XASSERT_EQ(out[0], "Alice Smith\n");
}

// ============================================================================
// ERROR AND DIAGNOSTICS TESTS (PHASE 6)
// ============================================================================

void testShellBlockErrorReporting()
{
    bool threw = false;
    try
    {
        runXell(R"(
            shell->capture(check: true) {
                echo "start"
                nonexistent_command_12345
            }
        )");
    }
    catch (const ShellProcessError &e)
    {
        threw = true;
        // In this multi-line script, line 2 is where shell block is located
        XASSERT_EQ(e.line(), 2);
        XASSERT(e.exitCode != 0);
        XASSERT(!e.stderrStr.empty());
        // Shell line should be extracted best-effort (second command line in block)
        XASSERT(e.shellLine >= 1);
        std::string msg = e.what();
        XASSERT(msg.find("Shell block failed") != std::string::npos);
        XASSERT(msg.find("shell line") != std::string::npos);
    }
    XASSERT(threw);
}

void testShellBlockPlainErrorReporting()
{
    bool threw = false;
    try
    {
        runXell(R"(
            x = 10
            shell {
                exit 13
            }
        )");
    }
    catch (const ShellProcessError &e)
    {
        threw = true;
        // shell block is on line 3
        XASSERT_EQ(e.line(), 3);
        XASSERT_EQ(e.exitCode, 13);
        std::string msg = e.what();
        XASSERT(msg.find("Shell block failed with exit code 13") != std::string::npos);
    }
    XASSERT(threw);
}

void testNoImplicitPathExecution()
{
    bool threw = false;
    try
    {
        runXell("git(\"status\")");
    }
    catch (const UndefinedFunctionError &e)
    {
        threw = true;
        std::string msg = e.what();
        XASSERT(msg.find("undefined function 'git'") != std::string::npos);
        XASSERT(msg.find("shell { git ... }") != std::string::npos);
    }
    XASSERT(threw);
}

// ============================================================================
// MAIN
// ============================================================================

int main()
{
#ifdef _WIN32
    // These tests are written in POSIX sh. The default shell on Windows is
    // cmd.exe, so run them in Git for Windows' sh (the same lookup as
    // shell(sh)); the cmd default has its own tests.
    _putenv_s("XELL_SHELL", "sh");
#endif
    std::cout << "============================================\n";
    std::cout << "  Shell Chaining Tests\n";
    std::cout << "============================================\n";

    // Pipe operator
    runTest("pipe: basic string concat", testPipeBasic);
    runTest("pipe: multi-stage chain", testPipeChain);
    runTest("pipe: with variables", testPipeWithVariables);
    runTest("pipe: type error on non-strings", testPipeTypeError);
    runTest("pipe: build and run_capture", testPipeWithRunCapture);

    // Shell AND
    runTest("&&: success runs right", testShellAndSuccess);
    runTest("&&: failure skips right", testShellAndFailure);
    runTest("&&: with numbers (0=success)", testShellAndWithNumbers);
    runTest("&&: with non-zero (fail)", testShellAndWithNonZero);
    runTest("&&: short-circuit on failure", testShellAndShortCircuit);

    // Shell OR
    runTest("||: success skips right", testShellOrSuccess);
    runTest("||: failure runs right", testShellOrFailure);
    runTest("||: with numbers (0=success)", testShellOrWithNumbers);
    runTest("||: with non-zero (fail)", testShellOrWithNonZero);
    runTest("||: short-circuit on success", testShellOrShortCircuit);

    // Chaining combinations
    runTest("&&/||: and-then-or chain", testAndOrChain);
    runTest("&&/||: or-then-and chain", testOrAndChain);

    // Grouping
    runTest("grouping: (a && b) || c", testGroupedAndOr);
    runTest("grouping: (a || b) && c", testGroupedOrAnd);
    runTest("grouping: nested ((a && b) || c) && d", testNestedGrouping);

    // set_e / unset_e / exit_code
    runTest("exit_code: after success", testExitCodeAfterSuccess);
    runTest("exit_code: after failure", testExitCodeAfterFailure);
    runTest("set_e: stops on failure", testSetEStopsOnFailure);
    runTest("set_e: allows success", testSetEAllowsSuccess);
    runTest("unset_e: resumes normal", testUnsetEResumesNormal);
    runTest("set_e: with run_capture", testSetEWithRunCapture);
    runTest("exit_code: updates on each run", testExitCodeUpdatesOnEachRun);

    // Integration
    runTest("pipe+run: build and execute pipeline", testPipeBuildAndRun);
    runTest("pipe+&&: pipeline then chain", testPipeWithAndChain);

    // Shell vs logical
    runTest("shell && vs logical and", testShellOpsVsLogicalOps);
    runTest("shell || vs logical or", testShellOrVsLogicalOr);

    // With map results
    runTest("&&: with run_capture map", testShellAndWithMapResult);
    runTest("||: with run_capture map", testShellOrWithMapResult);

    // Precedence
    runTest("precedence: | higher than &&", testPipeHigherThanAnd);
    runTest("precedence: && higher than ||", testAndHigherThanOr);
    runTest("precedence: logical and/or still work", testAllOpsPrecedence);

    // Lexer
    runTest("lexer: | token", testLexerPipeToken);
    runTest("lexer: && token", testLexerAmpAmpToken);
    runTest("lexer: || token", testLexerPipePipeToken);
    runTest("lexer: single & is AMP token", testLexerSingleAmpToken);

    // Shell block lexer (Phase 1)
    runTest("shell block lexer: plain block", testLexerShellBlockPlain);
    runTest("shell block lexer: capture no args", testLexerShellBlockCaptureNoArgs);
    runTest("shell block lexer: capture with args", testLexerShellBlockCaptureWithArgs);
    runTest("shell block lexer: plain with args", testLexerShellBlockPlainWithArgs);
    runTest("shell block lexer: variable expansion ${var}", testLexerShellBlockVarExpansion);
    runTest("shell block lexer: brace expansion {a,b}", testLexerShellBlockBraceExpansion);
    runTest("shell block lexer: function definition f() { ... }", testLexerShellBlockFunctionDef);
    runTest("shell block lexer: braces in quotes", testLexerShellBlockBracesInQuotes);
    runTest("shell block lexer: comments with braces", testLexerShellBlockComments);
    runTest("shell block lexer: escaped braces \\{ and \\}", testLexerShellBlockEscapedBraces);
    runTest("shell block lexer: @{ in single quotes is literal", testLexerShellBlockAtInSingleQuotes);
    runTest("shell block lexer: \\@{ is literal", testLexerShellBlockEscapedAt);
    runTest("shell block lexer: dict literal in interpolation", testLexerShellBlockDictInInterpolation);
    runTest("shell block lexer: unclosed block error line", testLexerShellBlockUnclosedBlock);
    runTest("shell block lexer: empty block", testLexerShellBlockEmpty);
    runTest("shell block lexer: interleaved segments", testLexerShellBlockInterleaved);
    runTest("shell block lexer: double quote interpolation", testLexerShellBlockDoubleQuoteInterpolation);
    runTest("shell block lexer: command substitution rejection", testLexerShellBlockCommandSubstRejection);

    // Shell block parser (Phase 2)
    runTest("shell block parser: plain block", testParserShellBlockPlain);
    runTest("shell block parser: capture no args", testParserShellBlockCaptureNoArgs);
    runTest("shell block parser: capture empty args", testParserShellBlockCaptureEmptyArgs);
    runTest("shell block parser: capture with options", testParserShellBlockCaptureWithOptions);
    runTest("shell block parser: all valid options", testParserShellBlockAllValidOptions);
    runTest("shell block parser: multiline options", testParserShellBlockMultilineOptions);
    runTest("shell block parser: unknown option rejection", testParserShellBlockUnknownOptionRejection);
    runTest("shell block parser: duplicate option rejection", testParserShellBlockDuplicateOptionRejection);
    runTest("shell block parser: positional option rejection", testParserShellBlockPositionalOptionRejection);
    runTest("shell block parser: invalid method rejection", testParserShellBlockInvalidMethodRejection);
    runTest("shell block parser: missing brace rejection", testParserShellBlockMissingBrace);
    runTest("shell block parser: with interpolations", testParserShellBlockWithInterpolations);
    runTest("shell block parser: interpolation error", testParserShellBlockInterpolationError);
    runTest("shell block parser: interpolation unexpected token", testParserShellBlockInterpolationUnexpectedToken);
    runTest("shell block parser: as expression assignment", testParserShellBlockAsExpressionAssignment);
    runTest("shell block parser: chained member access", testParserShellBlockChainedMemberAccess);

    // Shell block runtime (Phase 3 & 4)
    runTest("shell block runtime: plain success", testShellBlockPlainSuccess);
    runTest("shell block runtime: plain failure raises", testShellBlockPlainFailureRaises);
    runTest("shell block runtime: plain check false returns code", testShellBlockPlainCheckFalse);
    runTest("shell block runtime: capture success", testShellBlockCaptureSuccess);
    runTest("shell block runtime: capture stderr", testShellBlockCaptureStderr);
    runTest("shell block runtime: capture non-zero no check", testShellBlockCaptureNonZeroNoCheck);
    runTest("shell block runtime: capture check true raises", testShellBlockCaptureCheckTrueRaises);
    runTest("shell block runtime: signal death", testShellBlockSignalDeath);
    runTest("shell block runtime: timeout enforcement", testShellBlockTimeout);
    runTest("shell block runtime: max output enforcement", testShellBlockOutputLimit);
    runTest("shell block runtime: stdin closed default", testShellBlockStdinClosedDefault);
    runTest("shell block runtime: cwd option", testShellBlockCwd);
    runTest("shell block runtime: env option", testShellBlockEnv);
    runTest("shell block runtime: user env XELL_ prefix rejected", testShellBlockUserEnvXellPrefixRejected);
    runTest("shell block runtime: fail fast on POSIX", testShellBlockFailFast);
    runTest("shell block runtime: lossy utf8 decoding", testShellBlockLossyUtf8);
    runTest("shell block runtime: && and || chaining", testShellBlockChaining);

    // Shell block interpolation (Phase 5)
    runTest("shell block interpolation: scalar unquoted", testShellBlockInterpolationScalarUnquoted);
    runTest("shell block interpolation: scalar in double quotes", testShellBlockInterpolationScalarDoubleQuotes);
    runTest("shell block interpolation: single quotes literal", testShellBlockInterpolationSingleQuotesLiteral);
    runTest("shell block interpolation: injection safety", testShellBlockInterpolationInjectionSafety);
    runTest("shell block interpolation: filename containing '; rm -rf ~' inert", testShellBlockInterpolationFilenameInert);
    runTest("shell block interpolation: list expansion", testShellBlockInterpolationList);
    runTest("shell block interpolation: empty list expansion", testShellBlockInterpolationEmptyList);
    runTest("shell block interpolation: dictionary rejected", testShellBlockInterpolationDictRejected);
    runTest("shell block interpolation: numbers and booleans", testShellBlockInterpolationNumbersAndBools);
    runTest("shell block interpolation: multiple interpolations", testShellBlockMultipleInterpolations);

    // Shell block error reporting (Phase 6)
    runTest("shell block error reporting with line", testShellBlockErrorReporting);
    runTest("shell block plain error reporting with line", testShellBlockPlainErrorReporting);

    // Phase 7: Cleanups
    runTest("external command PATH fallback removed (throws UndefinedVariable)", testNoImplicitPathExecution);

    // One process engine for run / run_capture / $ / shell{}
    runTest("shell(sh) positional shell name", testShellNamedPositional);
    runTest("shell: option name (keyword) + stderr merge", testShellOptionAsKeywordName);
    runTest("interpolation cannot inject shell code", testShellInterpolationCannotInject);
    runTest("input: + stderr: null", testShellInputAndNullStderr);
    runTest("binary: returns bytes", testShellBinaryOutput);
    runTest("run_capture(list) runs without a shell", testRunCaptureListNoShell);
    runTest("run_capture input:/exit code", testRunCaptureOptions);
    runTest("check:, timeout:, unknown keyword errors", testRunCheckTimeoutAndBadKeyword);
    runTest("shell name errors / cmd on Windows", testShellNameErrors);
    runTest("$ command uses the engine", testDollarUsesEngine);

    std::cout << "\n============================================\n";
    std::cout << "  Total: " << (g_passed + g_failed)
              << "  |  Passed: " << g_passed
              << "  |  Failed: " << g_failed << "\n";
    std::cout << "============================================\n";

    return g_failed > 0 ? 1 : 0;
}
