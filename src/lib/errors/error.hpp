#pragma once

// =============================================================================
// Xell Error Hierarchy
// =============================================================================
// Every error Xell can produce lives here. All inherit from XellError, which
// inherits from std::runtime_error, so a single `catch (XellError&)` will
// catch any Xell-specific error. Each subclass carries the source line where
// the error occurred and provides a formatted `.what()` message.
// =============================================================================

#include <stdexcept>
#include <string>
#include "../../common/source_span.hpp"

namespace xell
{

    // ========================================================================
    // Base: XellError
    // ========================================================================
    // Every Xell error inherits from this. It adds a line number and a
    // standardised "[XELL ERROR] Line N — Category: message" format.
    // ========================================================================

    class XellError : public std::runtime_error
    {
    public:
        XellError(const std::string &category, const std::string &message, int line)
            : std::runtime_error(formatMessage(category, message, line)),
              line_(line), category_(category), detail_(message)
        {
            span_.line = line;
        }

        XellError(const std::string &category, const std::string &message, const SourceSpan &span)
            : std::runtime_error(formatMessage(category, message, span.line)),
              line_(span.line), span_(span), category_(category), detail_(message) {}

        int line() const noexcept { return line_; }
        const SourceSpan &span() const noexcept { return span_; }
        void setSpan(const SourceSpan &s) noexcept
        {
            span_ = s;
            if (s.line > 0)
                line_ = s.line;
        }
        const std::string &category() const noexcept { return category_; }
        const std::string &detail() const noexcept { return detail_; }

    private:
        int line_;
        SourceSpan span_;
        std::string category_;
        std::string detail_;

        static std::string formatMessage(const std::string &category,
                                         const std::string &message, int line)
        {
            return "[XELL ERROR] Line " + std::to_string(line) +
                   " \xe2\x80\x94 " + category + ": " + message;
        }
    };

    // ========================================================================
    // 1. Lexer errors — problems during tokenization
    // ========================================================================

    /// Unterminated string literal, malformed number, etc.
    class LexerError : public XellError
    {
    public:
        LexerError(const std::string &message, int line)
            : XellError("LexerError", message, line) {}
    };

    // ========================================================================
    // 2. Parse errors — problems during parsing
    // ========================================================================

    /// Unexpected token, missing delimiter, malformed statement.
    class ParseError : public XellError
    {
    public:
        ParseError(const std::string &message, int line)
            : XellError("ParseError", message, line) {}
        ParseError(const std::string &message, const SourceSpan &span)
            : XellError("ParseError", message, span) {}
    };

    // ========================================================================
    // 3. Runtime errors — problems during interpretation / execution
    // ========================================================================

    // ---- 3a. Type errors ----------------------------------------------------

    /// Wrong type used in an operation (e.g. adding a list and a number).
    class TypeError : public XellError
    {
    public:
        TypeError(const std::string &message, int line)
            : XellError("TypeError", message, line) {}
    };

    // ---- 3b. Name resolution ------------------------------------------------

    /// Variable used before being assigned.
    class UndefinedVariableError : public XellError
    {
    public:
        UndefinedVariableError(const std::string &name, int line)
            : XellError("UndefinedVariable",
                        "'" + name + "' is not defined", line) {}

    protected:
        UndefinedVariableError(const std::string &category, const std::string &message, int line)
            : XellError(category, message, line) {}
    };

    /// Function called that doesn't exist.
    class UndefinedFunctionError : public UndefinedVariableError
    {
    public:
        UndefinedFunctionError(const std::string &name, int line)
            : UndefinedVariableError("UndefinedFunction",
                        "undefined function '" + name + "' (hint: use shell { " + name + " ... })", line) {}
    };

    // ---- 3c. Collection access ----------------------------------------------

    /// List index out of range.
    class IndexError : public XellError
    {
    public:
        IndexError(const std::string &message, int line)
            : XellError("IndexError", message, line) {}
    };

    /// Map key doesn't exist.
    class KeyError : public XellError
    {
    public:
        KeyError(const std::string &key, int line)
            : XellError("KeyError",
                        "'" + key + "' not found in map", line) {}
    };

    // ---- 3d. Arithmetic -----------------------------------------------------

    /// Division (or modulo) by zero.
    class DivisionByZeroError : public XellError
    {
    public:
        DivisionByZeroError(int line)
            : XellError("DivisionByZero", "division by zero", line) {}
    };

    /// Numeric overflow / underflow (future-proofing).
    class OverflowError : public XellError
    {
    public:
        OverflowError(const std::string &message, int line)
            : XellError("OverflowError", message, line) {}
    };

    // ---- 3e. Function call errors -------------------------------------------

    /// Wrong number of arguments passed to a function.
    class ArityError : public XellError
    {
    public:
        ArityError(const std::string &fnName, int expected, int got, int line)
            : XellError("ArityError",
                        "'" + fnName + "' expects " + std::to_string(expected) +
                            " arg(s), got " + std::to_string(got),
                        line) {}
    };

    // ---- 3f. Import / module errors -----------------------------------------

    /// File not found, name missing in file, or circular bring.
    class BringError : public XellError
    {
    public:
        BringError(const std::string &message, int line)
            : XellError("BringError", message, line) {}
    };

    /// Module definition, resolution, or metadata errors.
    class ModuleError : public XellError
    {
    public:
        ModuleError(const std::string &message, int line)
            : XellError("ModuleError", message, line) {}
    };

    /// Unsatisfied `requires` dependency in a module.
    class RequireError : public XellError
    {
    public:
        RequireError(const std::string &message, int line)
            : XellError("RequireError", message, line) {}
    };

    // ---- 3g. File-system / IO errors ----------------------------------------

    /// Built-in file operation on a missing or inaccessible path.
    class FileNotFoundError : public XellError
    {
    public:
        FileNotFoundError(const std::string &path, int line)
            : XellError("FileNotFound",
                        "'" + path + "' does not exist", line) {}
    };

    /// General IO failure (permission denied, disk full, etc.).
    class IOError : public XellError
    {
    public:
        IOError(const std::string &message, int line)
            : XellError("IOError", message, line) {}
    };

    // ---- 3h. Process execution errors ---------------------------------------

    /// External command failed (non-zero exit code, command not found, etc.).
    class ProcessError : public XellError
    {
    public:
        ProcessError(const std::string &message, int line)
            : XellError("ProcessError", message, line) {}
    };

    class ShellProcessError : public ProcessError
    {
    public:
        std::string stdoutStr;
        std::string stderrStr;
        int exitCode = -1;
        int signalNum = 0;
        int shellLine = -1;

        ShellProcessError(const std::string &message, int line,
                          std::string out = "", std::string err = "",
                          int code = -1, int sig = 0, int shLine = -1)
            : ProcessError(message, line),
              stdoutStr(std::move(out)), stderrStr(std::move(err)),
              exitCode(code), signalNum(sig), shellLine(shLine) {}
    };

    class ShellTimeoutError : public ShellProcessError
    {
    public:
        ShellTimeoutError(const std::string &message, int line,
                          std::string out = "", std::string err = "")
            : ShellProcessError(message, line, std::move(out), std::move(err), -1, 15) {}
    };

    class ShellOutputLimitError : public ShellProcessError
    {
    public:
        ShellOutputLimitError(const std::string &message, int line,
                              std::string out = "", std::string err = "")
            : ShellProcessError(message, line, std::move(out), std::move(err), -1, 9) {}
    };

    // ---- 3i. Conversion errors ----------------------------------------------

    /// Failed to convert a value to the expected type (e.g. to_number("abc")).
    class ConversionError : public XellError
    {
    public:
        ConversionError(const std::string &message, int line)
            : XellError("ConversionError", message, line) {}
    };

    // ---- 3j. Environment errors ---------------------------------------------

    /// Environment variable not found.
    class EnvError : public XellError
    {
    public:
        EnvError(const std::string &name, int line)
            : XellError("EnvError",
                        "environment variable '" + name + "' not found", line) {}
    };

    // ---- 3k. Recursion errors -----------------------------------------------

    /// Maximum call depth exceeded (stack overflow protection).
    class RecursionError : public XellError
    {
    public:
        RecursionError(int depth, int line)
            : XellError("RecursionError",
                        "maximum recursion depth (" + std::to_string(depth) + ") exceeded",
                        line) {}
    };

    // ---- 3l. Assertion errors -----------------------------------------------

    /// User-level assert statement failed (future `assert` keyword).
    class AssertionError : public XellError
    {
    public:
        AssertionError(const std::string &message, int line)
            : XellError("AssertionError", message, line) {}
    };

    // ---- 3m. Hash errors ----------------------------------------------------

    /// Attempt to hash a mutable (non-hashable) type, or other hash failure.
    class HashError : public XellError
    {
    public:
        HashError(const std::string &message, int line)
            : XellError("HashError", message, line) {}
    };

    // ---- 3m2. Value errors --------------------------------------------------

    /// A value is of the right type but is inappropriate (e.g. step == 0).
    class ValueError : public XellError
    {
    public:
        ValueError(const std::string &message, int line)
            : XellError("ValueError", message, line) {}
    };

    // ---- 3n. Immutability errors --------------------------------------------

    /// Attempt to mutate an immutable object (e.g. tuple).
    class ImmutabilityError : public XellError
    {
    public:
        ImmutabilityError(const std::string &message, int line)
            : XellError("ImmutabilityError", message, line) {}
    };

    // ---- 3p. Attribute errors -----------------------------------------------

    /// Access to a non-existent field/attribute on a struct/class instance.
    class AttributeError : public XellError
    {
    public:
        AttributeError(const std::string &message, int line)
            : XellError("AttributeError", message, line) {}
    };

    // ---- 3q. Access control errors -----------------------------------------

    /// Attempt to access a private or protected member from outside the class.
    class AccessError : public XellError
    {
    public:
        AccessError(const std::string &message, int line)
            : XellError("AccessError", message, line) {}
    };

    // ---- 3r. Iteration errors -----------------------------------------------

    /// Attempt to iterate over a non-iterable type (no __iter__ method).
    class IterationError : public XellError
    {
    public:
        IterationError(const std::string &message, int line)
            : XellError("IterationError", message, line) {}
    };

    // ---- 3o. Not-implemented placeholder ------------------------------------

    /// Feature or built-in that is stubbed but not yet implemented.
    class NotImplementedError : public XellError
    {
    public:
        NotImplementedError(const std::string &feature, int line)
            : XellError("NotImplementedError",
                        "'" + feature + "' is not yet implemented", line) {}
    };

    // ---- 3n. Command failure (set_e mode) -----------------------------------

    /// Generic runtime error for situations that don't fit other categories.
    class RuntimeError : public XellError
    {
    public:
        RuntimeError(const std::string &message, int line)
            : XellError("RuntimeError", message, line) {}
    };

    /// Raised when a command exits non-zero and set_e() is active.
    class CommandFailedError : public XellError
    {
    public:
        CommandFailedError(const std::string &command, int exitCode, int line)
            : XellError("CommandFailed",
                        "command exited with code " + std::to_string(exitCode) +
                            (command.empty() ? "" : ": " + command),
                        line) {}
    };

    /// Control-flow signal thrown by exit(code) to unwind RAII and threads cleanly.
    struct ExitSignal
    {
        int code = 0;
    };

} // namespace xell
