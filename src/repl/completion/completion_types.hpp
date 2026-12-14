#pragma once

// =============================================================================
// completion_types.hpp — Shared data types of the Xell completion engine
// =============================================================================
//
//   LineEditor ──Tab──▶ CompletionEngine ──▶ providers (path, command, spec,
//                         │                    xell symbols)
//                         └─ tokenizer: what is being completed, and where
//
// Every provider fills `Candidate`s for one `CompletionContext`. The engine
// merges them, the LineEditor inserts / lists them.
// =============================================================================

#include <string>
#include <vector>

namespace xell
{
namespace completion
{

    enum class CandidateKind
    {
        Directory,
        File,
        Executable, // command on PATH or REPL builtin
        Subcommand, // from a spec ("git checkout")
        Option,     // from a spec ("--force")
        Value,      // from a spec generator (git branch names, ...)
        Keyword,    // Xell keyword
        Symbol      // Xell builtin / variable
    };

    struct Candidate
    {
        /// The complete word, unquoted (e.g. "src/repl/"). Replaces the word
        /// being completed.
        std::string value;
        /// What a listing shows (e.g. "repl/").
        std::string display;
        CandidateKind kind = CandidateKind::Value;

        /// A unique directory keeps the word open (no space after it).
        bool continues() const { return kind == CandidateKind::Directory; }
    };

    /// How the line under the cursor is interpreted.
    enum class LineMode
    {
        Xell,   // Xell code: identifiers, keywords, builtins
        Command // a shell command line (cd, ls, run ..., executables)
    };

    /// What is being completed. Built by the tokenizer.
    struct CompletionContext
    {
        LineMode mode = LineMode::Xell;

        /// Words of the current command before the word under the cursor,
        /// unquoted ("git", "checkout"). Starts after the last | && || ; &.
        std::vector<std::string> words;
        /// The word under the cursor up to the cursor, unquoted.
        std::string current;
        /// Byte range of the raw word in the line that a completion replaces
        /// (includes an opening quote, if any).
        size_t replaceStart = 0;
        size_t replaceEnd = 0;
        /// Quote the word was opened with: 0, '"' or '\''.
        char quote = 0;
        /// The previous token was a redirection (> >> < 2>): complete a file.
        bool afterRedirect = false;
        /// Xell mode: the cursor is inside an open string literal.
        bool inString = false;

        size_t argIndex() const { return words.size(); } // 0 = command name
    };

} // namespace completion
} // namespace xell
