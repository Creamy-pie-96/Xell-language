#pragma once

// =============================================================================
// term/session/terminal_session.hpp — One terminal tab: process + emulator
// =============================================================================
// The single terminal engine object every UI uses (standalone window, IDE
// panel, split panes). It owns:
//   - the PTY and its long-lived child process (any program: see Profile)
//   - the Terminal emulator, fed by a background reader thread
//   - the viewport (scroll position, pinned to absolute history lines so it
//     does not drift while output arrives) and the text selection
// The UI talks to it with plain structs (KeyEvent, MouseEvent) and draws the
// Snapshot it returns. It is a blind messenger: it never inspects commands.
//
// Threading: all public methods are safe to call from the UI thread while the
// reader thread runs. `setWakeCallback` is invoked from the reader thread.
// =============================================================================

#include "../emulator/terminal.hpp"
#include "../input/encoders.hpp"
#include "../pty/pty.hpp"
#include "profile.hpp"
#include "snapshot.hpp"
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace xterm::term
{

    struct SessionEvent
    {
        enum class Type
        {
            Title,        // text = new title
            Bell,
            Clipboard,    // text = data, extra = target ("c", "p", ...)
            WorkingDir,   // text = file:// URI reported by the program (OSC 7)
            PromptMark,   // text = kind ("A".."D"), extra = args
            Notification, // text = body, extra = title
            Exited,       // code = exit status
            HostCommand,  // text = OSC 7700 payload, e.g. "ide"
        };
        Type type;
        std::string text;
        std::string extra;
        int code = 0;
    };

    enum class SelectionUnit
    {
        Char,
        Word,
        Line,
    };

    class TerminalSession
    {
    public:
        explicit TerminalSession(int rows = 24, int cols = 80, TerminalOptions opts = {});
        ~TerminalSession();

        TerminalSession(const TerminalSession &) = delete;
        TerminalSession &operator=(const TerminalSession &) = delete;

        // ------------------------------------------------------- lifecycle
        /// Spawn the profile's program in a new PTY and start reading.
        bool start(const Profile &profile);
        /// Kill the child and stop the reader thread.
        void stop();
        bool isRunning() const { return running_.load(); }
        /// Exit code after the process ended (-1 while running).
        int exitCode() const { return exitCode_.load(); }
        const Profile &profile() const { return profile_; }

        /// Called (from the reader thread) whenever there is something new to
        /// draw or new events to drain. Typically pushes a UI wake-up event.
        void setWakeCallback(std::function<void()> cb);
        /// Totals of program output received (bytes and '\n' count), for
        /// activity indicators. Monotonic; safe from any thread.
        uint64_t bytesReceived() const { return bytesIn_.load(std::memory_order_relaxed); }
        uint64_t newlinesReceived() const { return linesIn_.load(std::memory_order_relaxed); }

        // ---------------------------------------------------------- size
        void resize(int rows, int cols);
        int rows() const;
        int cols() const;

        // ---------------------------------------------------------- input
        /// Keys with no text meaning (arrows, F-keys, Ctrl/Alt combos).
        /// Returns true if bytes were sent.
        bool sendKey(const KeyEvent &ev);
        /// Typed text (UTF-8) — sent verbatim.
        void sendText(const std::string &utf8);
        /// Clipboard paste — honours bracketed paste.
        void sendPaste(const std::string &utf8);
        /// Raw bytes straight to the program.
        void sendRaw(const std::string &bytes);
        void sendFocus(bool focused);

        /// Mouse press/release/move. Returns true if the *program* consumed it
        /// (mouse reporting on and Shift not held) — the UI should then not
        /// start a selection.
        bool sendMouse(const MouseEvent &ev);
        /// Mouse wheel: notches > 0 scrolls up (back in history). Routed to
        /// the program (mouse reporting), to arrow keys (alt screen + ?1007)
        /// or to the viewport — the same policy for every UI. Shift forces the
        /// viewport.
        void wheel(int notches, int row, int col, uint8_t modifiers, int linesPerNotch = 3);

        // ------------------------------------------------------- viewport
        void scrollLines(int delta); // > 0 = up (older)
        void scrollPages(int delta);
        void scrollToBottom();
        void scrollToTop();
        /// 0.0 = top of history, 1.0 = live bottom (scrollbar dragging).
        void scrollToRatio(double ratio);
        bool atBottom() const;
        /// Lines the view is above the live bottom (0 = following output).
        int viewOffset() const;
        /// Lines of scrollback history (0 while the alternate screen is shown).
        int historySize() const;

        // ------------------------------------------------------ selection
        /// Coordinates are viewport cells (row 0 = top visible row).
        void selectionBegin(int row, int col, SelectionUnit unit = SelectionUnit::Char);
        void selectionExtend(int row, int col);
        void selectionEnd();
        void selectionClear();
        void selectAll();
        bool hasSelection() const;
        bool selecting() const;
        std::string selectedText() const;
        /// The OSC 8 hyperlink under a viewport cell, or "".
        std::string linkAt(int row, int col) const;
        /// Plain text of one viewport row (for "copy line", AI context, etc.).
        std::string rowText(int row) const;
        /// The last `maxLines` non-empty lines of history+screen as text.
        std::vector<std::string> recentLines(int maxLines) const;

        // ------------------------------------------------------- drawing
        Snapshot snapshot() const;
        /// Changes whenever the snapshot might look different.
        uint64_t version() const { return version_.load(); }

        // --------------------------------------------- events / queries
        /// Drain events (title, bell, clipboard, exit...) on the UI thread.
        std::vector<SessionEvent> takeEvents();
        std::string title() const;
        Modes modes() const;
        void setPalette(const Palette &p);
        void setOptions(const TerminalOptions &o);
        /// Output not from the program (e.g. "[process exited]" banners).
        void injectOutput(const std::string &bytes);

        // Process info (tab names, "close running process?" prompts)
        bool hasForegroundChild() const;
        std::string foregroundProcessName() const;
        int childPid() const;

    private:
        class Listener;
        struct SelPoint
        {
            int64_t line = 0; // absolute line id
            int col = 0;
        };

        // All private helpers expect mutex_ to be held.
        int64_t bottomTopAbs() const; // abs id of live screen row 0
        int64_t firstAbs() const;     // abs id of the oldest history line
        int64_t viewTopAbs() const;
        const Line *lineAbs(int64_t abs) const;
        SelPoint viewToAbs(int row, int col) const;
        bool cellSelected(int64_t abs, int col) const;
        void scrollLinesLocked(int delta);
        void writeOut(const std::string &bytes);
        void readerLoop();
        void notify();
        SelPoint wordStart(SelPoint p) const;
        SelPoint wordEnd(SelPoint p) const;

        mutable std::mutex mutex_; // guards term_, viewport, selection, events_
        Terminal term_;
        std::unique_ptr<Listener> listener_;
        std::vector<SessionEvent> events_;
        std::string pendingReplies_;

        // Viewport: follow the bottom, or pinned at an absolute line id.
        bool follow_ = true;
        int64_t pinnedTop_ = 0;

        // Selection
        bool hasSel_ = false;
        bool selecting_ = false;
        SelectionUnit selUnit_ = SelectionUnit::Char;
        SelPoint unitStart_; // the word/line/cell first clicked...
        SelPoint unitEnd_;   // ...and where that unit ends
        SelPoint selFrom_;   // current selection, normalised (inclusive)
        SelPoint selTo_;

        // Synchronized output (?2026): hold the last good picture briefly
        mutable Snapshot frozen_;
        mutable bool haveFrozen_ = false;
        std::chrono::steady_clock::time_point syncSince_{};
        bool syncWasOn_ = false;

        // Process
        Profile profile_;
        std::unique_ptr<IPty> pty_;
        mutable std::mutex writeMutex_;
        std::thread reader_;
        std::atomic<bool> running_{false};
        std::atomic<bool> stopRequested_{false};
        std::atomic<int> exitCode_{-1};
        std::atomic<uint64_t> version_{1};
        std::mutex wakeMutex_;
        std::function<void()> wake_;
        std::atomic<uint64_t> bytesIn_{0};
        std::atomic<uint64_t> linesIn_{0};
    };

} // namespace xterm::term
