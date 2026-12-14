#pragma once

// =============================================================================
// term/emulator/terminal.hpp — The VT/xterm emulator (shell-agnostic)
// =============================================================================
// Feed it the bytes a program writes; it maintains the screens, history and
// modes exactly like an xterm-compatible terminal would. It never interprets
// *what* the program is (xell, bash, pwsh, vim, ...). Things that leave the
// emulator — replies to queries, title changes, clipboard writes, prompt
// marks — go out through TerminalListener; the owner decides what to do.
//
// Not thread-safe: the owner (TerminalSession) serialises access.
// =============================================================================

#include "../grid/screen.hpp"
#include "../grid/scrollback.hpp"
#include "../parser/vt_parser.hpp"
#include "links.hpp"
#include "modes.hpp"
#include "palette.hpp"
#include <memory>
#include <string>

namespace xterm::term
{

    struct TerminalOptions
    {
        int scrollbackLines = 10000;
        /// Ignore "erase scrollback" (ESC[3J) so programs that redraw by
        /// clearing everything cannot wipe the user's history.
        bool preserveScrollbackOnClear = true;
        /// Let programs set the clipboard via OSC 52.
        bool allowClipboardWrite = true;
    };

    /// Everything that flows *out* of the emulator. All methods are optional.
    class TerminalListener
    {
    public:
        virtual ~TerminalListener() = default;
        /// Bytes the terminal must send back to the program (DSR, DA, ...).
        virtual void onReply(const std::string &bytes) { (void)bytes; }
        virtual void onTitle(const std::string &title) { (void)title; }
        virtual void onBell() {}
        /// OSC 52 clipboard write (already base64-decoded). `target` e.g. "c".
        virtual void onClipboardWrite(const std::string &target, const std::string &text)
        {
            (void)target;
            (void)text;
        }
        /// OSC 7: the program reports its working directory (a file:// URI).
        virtual void onWorkingDirectory(const std::string &uri) { (void)uri; }
        /// OSC 133 shell-integration marks: 'A' prompt start, 'B' input start,
        /// 'C' command output start, 'D' command finished (args = exit code).
        virtual void onPromptMark(char kind, const std::string &args)
        {
            (void)kind;
            (void)args;
        }
        /// OSC 9 / OSC 777 desktop notification.
        virtual void onNotification(const std::string &title, const std::string &body)
        {
            (void)title;
            (void)body;
        }
        /// Scrollback was cleared or rebuilt (viewports should re-anchor).
        virtual void onHistoryReset() {}
        /// OSC 7700 ; <payload> — a request addressed to the terminal
        /// application itself (e.g. "ide"). Passed through uninterpreted;
        /// the host decides what, if anything, it means.
        virtual void onHostCommand(const std::string &payload) { (void)payload; }
    };

    class Terminal : private VtHandler
    {
    public:
        Terminal(int rows, int cols, TerminalOptions opts = {});

        void setListener(TerminalListener *l) { listener_ = l ? l : &nullListener_; }
        void setOptions(const TerminalOptions &o);
        const TerminalOptions &options() const { return opts_; }

        /// Process program output.
        void feed(const char *data, size_t len) { parser_.feed(data, len); }
        void feed(const std::string &data) { parser_.feed(data); }

        void resize(int rows, int cols);
        int rows() const { return primary_.rows(); }
        int cols() const { return primary_.cols(); }

        /// Full reset (RIS) — also available to the UI ("Reset terminal").
        void fullReset();

        // --- State for renderers / encoders ---
        const Screen &screen() const { return modes_.altScreen ? alt_ : primary_; }
        const Screen &primaryScreen() const { return primary_; }
        const Scrollback &history() const { return history_; }
        Scrollback &history() { return history_; }
        const Modes &modes() const { return modes_; }
        Palette &palette() { return palette_; }
        const Palette &palette() const { return palette_; }
        const LinkTable &links() const { return links_; }
        const std::string &title() const { return title_; }

        /// Report focus change if the program asked for it (?1004).
        std::string focusReport(bool focused) const;

    private:
        // ---- VtHandler ----
        void print(char32_t cp) override;
        void execute(uint8_t control) override;
        void escDispatch(const std::string &intermediates, char final) override;
        void csiDispatch(const CsiSequence &seq) override;
        void oscDispatch(const std::string &payload) override;
        void dcsDispatch(const CsiSequence &header, const std::string &data) override;

        // ---- helpers ----
        Screen &scr() { return modes_.altScreen ? alt_ : primary_; }
        Scrollback *historySink();
        void lineFeed();
        void reverseIndex();
        void carriageReturn();
        void moveTo(int row, int col);   // absolute, origin-mode aware
        void moveRel(int drow, int dcol); // relative, margin aware for rows
        void setPrivateMode(int mode, bool on);
        void setAnsiMode(int mode, bool on);
        int privateModeState(int mode) const; // DECRQM: 1 set, 2 reset, 0 unknown
        void sgr(const CsiParams &p);
        void saveCursor();
        void restoreCursor();
        void switchScreen(bool toAlt);
        void softReset();
        void reply(const std::string &s) { listener_->onReply(s); }
        char32_t translateCharset(char32_t cp) const;

        enum class Charset
        {
            Ascii,
            DecSpecial,
            Uk,
        };

        struct SavedCursor
        {
            Cursor cursor;
            CellStyle pen;
            bool origin = false;
            bool autowrap = true;
            Charset g[4] = {Charset::Ascii, Charset::Ascii, Charset::Ascii, Charset::Ascii};
            int gl = 0;
            bool valid = false;
        };

        TerminalOptions opts_;
        TerminalListener nullListener_;
        TerminalListener *listener_ = &nullListener_;
        VtParser parser_;

        Screen primary_;
        Screen alt_;
        Scrollback history_;
        Modes modes_;
        Palette palette_;
        LinkTable links_;
        std::string title_;

        CellStyle pen_;
        Charset g_[4] = {Charset::Ascii, Charset::Ascii, Charset::Ascii, Charset::Ascii};
        int gl_ = 0;
        SavedCursor savedPrimary_;
        SavedCursor savedAlt_;
        char32_t lastPrinted_ = 0;
    };

} // namespace xterm::term
