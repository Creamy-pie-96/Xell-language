// =============================================================================
// Completion engine tests (src/repl/completion)
// =============================================================================
// Builds a temporary folder tree, PATH folder and spec folder, then checks
// what Tab would produce: paths (cd d<Tab>), quoting, hidden files, ~,
// commands on PATH, spec subcommands/options/generators, Xell symbols, and
// the tokenizer's view of the line.
// =============================================================================

#include "../src/repl/completion/completion_engine.hpp"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace xell;
using namespace xell::completion;
namespace fs = std::filesystem;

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

#define EXPECT(cond)                                                       \
    do                                                                     \
    {                                                                      \
        if (!(cond))                                                       \
            throw std::runtime_error(std::string("expected: ") + #cond);   \
    } while (0)

#define EXPECT_EQ(a, b)                                                                    \
    do                                                                                     \
    {                                                                                      \
        auto _a = (a);                                                                     \
        auto _b = (b);                                                                     \
        if (!(_a == _b))                                                                   \
            throw std::runtime_error(std::string(#a " == " #b "\n        got: ") + toStr(_a) + \
                                     "\n        want: " + toStr(_b));                     \
    } while (0)

static std::string toStr(const std::string &s) { return "\"" + s + "\""; }
static std::string toStr(const char *s) { return toStr(std::string(s)); }
static std::string toStr(size_t v) { return std::to_string(v); }
static std::string toStr(bool v) { return v ? "true" : "false"; }
static std::string toStr(const std::vector<std::string> &v)
{
    std::string s = "[";
    for (size_t i = 0; i < v.size(); ++i)
        s += (i ? ", " : "") + toStr(v[i]);
    return s + "]";
}

static void setEnv(const char *k, const std::string &v)
{
#ifdef _WIN32
    _putenv_s(k, v.c_str());
#else
    setenv(k, v.c_str(), 1);
#endif
}

static void touch(const fs::path &p, bool exec = false)
{
    std::ofstream(p) << "x";
    if (exec)
        fs::permissions(p, fs::perms::owner_all, fs::perm_options::add);
}

// An executable fixture name: Windows decides "executable" by extension
// (PATHEXT), POSIX by permission bits.
#ifdef _WIN32
static const std::string kExeExt = ".cmd";
#else
static const std::string kExeExt = "";
#endif

static std::vector<std::string> values(const CompletionResult &r)
{
    std::vector<std::string> v;
    for (const auto &c : r.candidates)
        v.push_back(c.value);
    return v;
}

/// What one Tab press inserts: the whole new line.
static std::string tab(CompletionEngine &eng, const std::string &line)
{
    CompletionResult r = eng.complete(line, line.size());
    std::string text;
    if (r.candidates.size() == 1)
        text = eng.render(r.ctx, r.candidates[0], true);
    else if (r.candidates.size() > 1)
    {
        std::string common = commonPrefix(r.candidates, CompletionEngine::caseInsensitive());
        if (common.size() <= r.ctx.current.size())
            return line;
        text = eng.renderValue(r.ctx, common, false);
    }
    else
        return line;
    return line.substr(0, r.ctx.replaceStart) + text;
}

int main()
{
    std::cout << "\n===== Completion Engine Tests =====\n\n";

    // ---- fixture ------------------------------------------------------------
    fs::path root = fs::temp_directory_path() / ("xell_completion_test_" + std::to_string(std::rand()));
    fs::remove_all(root);
    fs::create_directories(root / "work" / "Downloads");
    fs::create_directories(root / "work" / "Documents" / "notes");
    fs::create_directories(root / "work" / "My Folder");
    fs::create_directories(root / "work" / ".hidden");
    fs::create_directories(root / "work" / "src" / "repl");
    touch(root / "work" / "desktop.txt");
    touch(root / "work" / "src" / "readme.md");
    touch(root / "work" / ("run" + kExeExt + (kExeExt.empty() ? ".sh" : "")), true);
    fs::create_directories(root / "bin");
    touch(root / "bin" / ("xelltestcmd" + kExeExt), true);
    touch(root / "bin" / ("xelltestother" + kExeExt), true);
    touch(root / "bin" / "notexec");
    // Branch generator fixture: a script on PATH, in each OS's script form.
#ifdef _WIN32
    std::ofstream(root / "bin" / "xellbranches.cmd") << "@echo main\r\n@echo feature/login\r\n@echo fix-1\r\n";
#else
    std::ofstream(root / "bin" / "xellbranches") << "#!/bin/sh\nprintf 'main\\nfeature/login\\nfix-1\\n'\n";
    fs::permissions(root / "bin" / "xellbranches", fs::perms::owner_all, fs::perm_options::add);
#endif
    fs::create_directories(root / "specs");
    std::ofstream(root / "specs" / "fakegit.json") << R"({
        "command": "fakegit",
        "options": ["--version", "--help", "-C"],
        "option_args": { "-C": "dirs" },
        "subcommands": {
            "checkout": { "options": ["-b", "--force"], "option_args": {"-b": "none"},
                          "args": "branches+files" },
            "commit":   { "options": ["-m", "--amend"] },
            "stash":    { "subcommands": { "pop": {}, "push": {}, "list": {} } }
        },
        "generators": {
            "branches": { "run": ["xellbranches"] }
        }
    })";
    std::ofstream(root / "specs" / "broken.json") << "{ not json";

    fs::current_path(root / "work");
    setEnv("HOME", (root / "work").string());
    setEnv("PATH", (root / "bin").string());

    Completer symbols;
    CompletionEngine eng(symbols);
    eng.setQuoteStyle(QuoteStyle::Posix);
    eng.specs().setSearchDirs({root / "specs"});
    eng.setCommandWordPredicate([](const std::string &w)
                                { return w == "fakegit" || w == "xelltestcmd" || w == "cat" || w == "echo"; });

    // ---- tokenizer ------------------------------------------------------------
    std::cout << "--- Tokenizer ---\n";
    runTest("words before the cursor", []
            {
        auto c = analyzeCommandLine("git checkout ma", 15, true);
        EXPECT_EQ(c.words, (std::vector<std::string>{"git", "checkout"}));
        EXPECT_EQ(c.current, std::string("ma"));
        EXPECT_EQ(c.replaceStart, size_t(13)); });
    runTest("open double quote", []
            {
        auto c = analyzeCommandLine("cd \"My Fo", 9, true);
        EXPECT_EQ(c.current, std::string("My Fo"));
        EXPECT(c.quote == '"');
        EXPECT_EQ(c.replaceStart, size_t(3)); });
    runTest("backslash escape joins the word", []
            {
        auto c = analyzeCommandLine("cd My\\ Fo", 9, true);
        EXPECT_EQ(c.current, std::string("My Fo"));
        EXPECT_EQ(c.words, (std::vector<std::string>{"cd"})); });
    runTest("pipe starts a new command", []
            {
        auto c = analyzeCommandLine("ls -la | gr", 11, true);
        EXPECT(c.words.empty());
        EXPECT_EQ(c.current, std::string("gr")); });
    runTest("&& starts a new command", []
            {
        auto c = analyzeCommandLine("make && ./ru", 12, true);
        EXPECT(c.words.empty());
        EXPECT_EQ(c.current, std::string("./ru")); });
    runTest("redirect target is a file", []
            {
        auto c = analyzeCommandLine("echo hi > ou", 12, true);
        EXPECT(c.afterRedirect);
        EXPECT_EQ(c.words, (std::vector<std::string>{"echo", "hi"})); });
    runTest("2>&1 is not a new command", []
            {
        auto c = analyzeCommandLine("cmd 2>&1 ar", 11, true);
        EXPECT_EQ(c.words, (std::vector<std::string>{"cmd"}));
        EXPECT(!c.afterRedirect); });
    runTest("empty word after a space", []
            {
        auto c = analyzeCommandLine("cd ", 3, true);
        EXPECT_EQ(c.current, std::string(""));
        EXPECT_EQ(c.replaceStart, size_t(3)); });
    runTest("xell: identifier word", []
            {
        auto c = analyzeXellLine("x = pri", 7);
        EXPECT_EQ(c.current, std::string("pri"));
        EXPECT(!c.words.empty()); });
    runTest("xell: inside a string", []
            {
        auto c = analyzeXellLine("data = read(\"Dow", 16);
        EXPECT(c.inString);
        EXPECT_EQ(c.current, std::string("Dow")); });

    // ---- paths ----------------------------------------------------------------
    std::cout << "\n--- Paths ---\n";
    runTest("cd Dow<Tab> -> Downloads/", [&]
            { EXPECT_EQ(tab(eng, "cd Dow"), std::string("cd Downloads/")); });
    runTest("cd D<Tab> -> common prefix Do", [&]
            { EXPECT_EQ(tab(eng, "cd D"), std::string("cd Do")); });
    runTest("cd Do<Tab><Tab> lists both", [&]
            {
        auto r = eng.complete("cd Do", 5);
        EXPECT_EQ(values(r), (std::vector<std::string>{"Documents/", "Downloads/"})); });
    runTest("cd lists directories only", [&]
            {
        auto r = eng.complete("cd ", 3);
        for (auto &v : values(r))
            EXPECT(v.back() == '/');
        EXPECT_EQ(r.candidates.size(), size_t(4)); // Documents Downloads My Folder src
    });
    runTest("ls des<Tab> -> file + space", [&]
            { EXPECT_EQ(tab(eng, "cat des"), std::string("cat desktop.txt ")); });
    runTest("space is escaped", [&]
            { EXPECT_EQ(tab(eng, "cd My"), std::string("cd My\\ Folder/")); });
    runTest("open quote is kept, dir not closed", [&]
            { EXPECT_EQ(tab(eng, "cd \"My"), std::string("cd \"My Folder/")); });
    runTest("hidden only with a dot prefix", [&]
            {
        auto r = eng.complete("cd .", 4);
        auto v = values(r);
        EXPECT(std::find(v.begin(), v.end(), ".hidden/") != v.end());
        EXPECT(std::find(v.begin(), v.end(), "../") != v.end());
        auto r2 = eng.complete("cd ", 3);
        auto v2 = values(r2);
        EXPECT(std::find(v2.begin(), v2.end(), ".hidden/") == v2.end()); });
    runTest("nested path", [&]
            { EXPECT_EQ(tab(eng, "cat src/re"), std::string("cat src/re")); /* repl/ + readme.md */
              auto r = eng.complete("cat src/re", 10);
              EXPECT_EQ(values(r), (std::vector<std::string>{"src/readme.md", "src/repl/"})); });
    runTest("tilde is kept", [&]
            { EXPECT_EQ(tab(eng, "cd ~/Dow"), std::string("cd ~/Downloads/")); });
    runTest("redirect completes files", [&]
            { EXPECT_EQ(tab(eng, "echo hi > desk"), std::string("echo hi > desktop.txt ")); });
    runTest("./ completes executables and dirs", [&]
            {
        auto r = eng.complete("./", 2);
        auto v = values(r);
        EXPECT(std::find(v.begin(), v.end(), "./run" + (kExeExt.empty() ? std::string(".sh") : kExeExt)) != v.end());
        EXPECT(std::find(v.begin(), v.end(), "./desktop.txt") == v.end()); });
    runTest("no match -> nothing", [&]
            { EXPECT(eng.complete("cd zzz", 6).candidates.empty()); });

    // ---- commands ----------------------------------------------------------------
    std::cout << "\n--- Commands ---\n";
    runTest("first word: executables on PATH", [&]
            {
        auto r = eng.complete("xelltest", 8);
        EXPECT_EQ(values(r), (std::vector<std::string>{"xelltestcmd", "xelltestother"})); });
    runTest("non-executable files are not commands", [&]
            { EXPECT(eng.complete("notex", 5).candidates.empty()); });
    runTest("unique command gets no space in Xell mode", [&]
            { EXPECT_EQ(tab(eng, "xelltestc"), std::string("xelltestcmd")); });
    runTest("after a pipe: commands again", [&]
            {
        auto r = eng.complete("cat desktop.txt | xelltesto", 27);
        EXPECT_EQ(values(r), (std::vector<std::string>{"xelltestother"})); });

    // ---- specs -------------------------------------------------------------------
    std::cout << "\n--- Specs ---\n";
    runTest("subcommands", [&]
            {
        auto r = eng.complete("fakegit c", 9);
        EXPECT_EQ(values(r), (std::vector<std::string>{"checkout", "commit"})); });
    runTest("unique subcommand + space", [&]
            { EXPECT_EQ(tab(eng, "fakegit chec"), std::string("fakegit checkout ")); });
    runTest("options of a subcommand", [&]
            {
        auto r = eng.complete("fakegit checkout --", 19);
        EXPECT_EQ(values(r), (std::vector<std::string>{"--force"})); });
    runTest("generator values + files", [&]
            {
        auto r = eng.complete("fakegit checkout f", 18);
        EXPECT_EQ(values(r), (std::vector<std::string>{"feature/login", "fix-1"})); });
    runTest("option argument kind (none)", [&]
            { EXPECT(eng.complete("fakegit checkout -b ", 20).candidates.empty()); });
    runTest("option argument kind (dirs)", [&]
            { EXPECT_EQ(tab(eng, "fakegit -C Dow"), std::string("fakegit -C Downloads/")); });
    runTest("nested subcommands", [&]
            {
        auto r = eng.complete("fakegit stash p", 15);
        EXPECT_EQ(values(r), (std::vector<std::string>{"pop", "push"})); });
    runTest("run prefix is transparent", [&]
            { EXPECT_EQ(tab(eng, "run fakegit chec"), std::string("run fakegit checkout ")); });
    runTest("broken spec file is ignored", [&]
            { EXPECT(!eng.specs().hasSpec("broken")); });

    // ---- xell ------------------------------------------------------------------
    std::cout << "\n--- Xell code ---\n";
    runTest("keywords", [&]
            {
        auto r = eng.complete("x = whi", 7);
        EXPECT_EQ(values(r), (std::vector<std::string>{"while"})); });
    runTest("not the first word: no commands", [&]
            { EXPECT(eng.complete("x = xelltest", 12).candidates.empty()); });
    runTest("path inside a string", [&]
            { EXPECT_EQ(tab(eng, "d = read(\"Dow"), std::string("d = read(\"Downloads/")); });

    // ---- listing --------------------------------------------------------------
    std::cout << "\n--- Listing ---\n";
    runTest("columns fill top to bottom", []
            {
        std::vector<Candidate> c;
        for (const char *n : {"a", "b", "c", "d", "e"})
            c.push_back({n, n, CandidateKind::File});
        std::string out = formatColumns(c, 9); // "x  " = 3 cols wide -> 3 columns, 2 rows
        EXPECT_EQ(out, std::string("a  c  e\r\nb  d\r\n")); });

    fs::current_path(fs::temp_directory_path());
    fs::remove_all(root);

    std::cout << "\n===== Results: " << g_passed << " passed, " << g_failed << " failed =====\n\n";
    return g_failed == 0 ? 0 : 1;
}
