#pragma once

// =============================================================================
// ui/terminal_view.hpp — The SDL face of one terminal tab
// =============================================================================
// Thin UI adapter over term::TerminalSession (the shared engine). Both the
// standalone terminal window and the IDE terminal panel use this class, so
// keyboard handling, mouse selection, wheel policy, clipboard and drawing
// behave the same everywhere. Layout, chrome, tabs and scrollbars stay with
// the host UI.
//
// Coordinates passed in are terminal cells (row 0 / col 0 = top-left cell of
// the terminal grid as currently shown).
// =============================================================================

#include "../term/session/terminal_session.hpp"
#include "../terminal/screen_buffer.hpp"
#include "../terminal/types.hpp"
#include "terminal_input.hpp"
#include <SDL3/SDL.h>
#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace xterm
{

    struct TerminalViewColors
    {
        Color bg = Color::default_bg();
        Color fg = Color::default_fg();
        Color cursor = Color::cursor_color();
        Color selection{38, 79, 120};
        std::array<Color, 16> ansi{};
        bool hasAnsi = false;
    };

    class TerminalView
    {
    public:
        TerminalView(int rows, int cols);
        ~TerminalView();

        TerminalView(const TerminalView &) = delete;
        TerminalView &operator=(const TerminalView &) = delete;

        term::TerminalSession &session() { return *session_; }
        const term::TerminalSession &session() const { return *session_; }

        // ---------------------------------------------------- lifecycle
        /// Start with the user's default profile (TerminalSettings).
        bool start();
        bool start(const term::Profile &profile);
        void stop();
        bool isRunning() const { return session_->isRunning(); }
        /// Called from the reader thread when there is something to draw.
        void setWakeCallback(std::function<void()> cb) { session_->setWakeCallback(std::move(cb)); }
        bool hasForegroundChild() const { return session_->hasForegroundChild(); }
        /// Name for tab labels: the foreground process, else the profile name.
        std::string foregroundProcessName() const;
        int childPid() const { return session_->childPid(); }

        // ---------------------------------------------------------- size
        void resize(int rows, int cols);
        int rows() const { return rows_; }
        int cols() const { return cols_; }

        // ------------------------------------------------------ keyboard
        /// Handles a key-down. Copy/paste/select-all/scrolling are done here;
        /// zoom actions are returned for the host to apply.
        InputAction handleKeyDown(const SDL_KeyboardEvent &key);
        void handleTextInput(const std::string &utf8);
        void paste(const std::string &text) { session_->sendPaste(text); }
        void pasteClipboard();
        void focusChanged(bool focused) { session_->sendFocus(focused); }

        // --------------------------------------------------------- mouse
        /// `clicks` = 1, 2 (word) or 3 (line). Returns true if handled.
        bool mouseDown(int row, int col, Uint8 button, int clicks, SDL_Keymod mod);
        void mouseMove(int row, int col, bool leftHeld, SDL_Keymod mod);
        void mouseUp(int row, int col, Uint8 button, SDL_Keymod mod);
        /// SDL wheel delta (positive = away from user = scroll up).
        void wheel(float deltaY, int row, int col, SDL_Keymod mod);
        /// OSC 8 link under a cell (Ctrl+click to open).
        std::string linkAt(int row, int col) const { return session_->linkAt(row, col); }

        // ------------------------------------------------------ selection
        bool hasSelection() const { return session_->hasSelection(); }
        std::string selectedText() const { return session_->selectedText(); }
        bool copySelection();
        void selectAll() { session_->selectAll(); }
        void clearSelection() { session_->selectionClear(); }

        // ------------------------------------------------------ scrolling
        int scrollOffset() const;   // lines above the live bottom
        int scrollbackSize() const; // lines of history (0 on the alt screen)
        void scrollLines(int delta) { session_->scrollLines(delta); }
        void scrollToBottom() { session_->scrollToBottom(); }
        /// 0.0 = oldest history at top, 1.0 = live bottom.
        void scrollToRatio(double r) { session_->scrollToRatio(r); }

        // ------------------------------------------------- events/drawing
        /// Drain engine events on the UI thread (title, clipboard, bell,
        /// exit). Returns true if anything changed that needs a redraw.
        bool processEvents();
        const std::string &title() const { return title_; }
        bool bellPending() { bool b = bell_; bell_ = false; return b; }
        bool exited() const { return exited_; }
        /// Requests the program sent to the terminal app (OSC 7700), oldest first.
        std::vector<std::string> takeHostCommands() { return std::move(hostCommands_); }

        void setColors(const TerminalViewColors &c);
        /// True when the picture may have changed since the last draw call.
        bool needsRedraw() const { return session_->version() != drawnVersion_; }

        /// Fill a host cell grid (IDE panel path). `themeBg` replaces the
        /// terminal default background so panel translucency is kept.
        void renderInto(std::vector<std::vector<Cell>> &grid, int startRow,
                        Color themeBg = Color::default_bg(), int startCol = 0);
        /// Fill a ScreenBuffer canvas for Renderer::render (standalone path).
        /// Sets canvas cursor position; returns whether the cursor is shown.
        bool renderToCanvas(ScreenBuffer &canvas);
        /// Cursor position from the last render, for hosts that draw it.
        int cursorRow() const { return lastCursorRow_; }
        int cursorCol() const { return lastCursorCol_; }
        bool cursorShown() const { return lastCursorVisible_; }

        // ---------------------------------- compatibility with older code
        void write(const std::string &bytes) { session_->sendRaw(bytes); }
        void handleKeyEvent(const SDL_Event &e)
        {
            if (e.type == SDL_EVENT_KEY_DOWN)
                handleKeyDown(e.key);
        }
        void startSelection(int row, int col) { mouseDown(row, col, SDL_BUTTON_LEFT, 1, SDL_KMOD_NONE); }
        void updateSelection(int row, int col) { mouseMove(row, col, true, SDL_KMOD_NONE); }
        void finishSelection() { mouseUp(0, 0, SDL_BUTTON_LEFT, SDL_KMOD_NONE); }
        std::string getSelectedText() const { return selectedText(); }
        void scrollUp(int lines = 3) { session_->scrollLines(lines); }
        void scrollDown(int lines = 3) { session_->scrollLines(-lines); }
        /// Absolute offset in lines above the bottom (scrollbars).
        void scrollTo(int offset);

    private:
        Color toColor(const term::Rgb &c) const { return Color(c.r, c.g, c.b); }
        Cell toCell(const term::ViewCell &v, const term::Snapshot &s, const Color &defaultBg) const;

        std::unique_ptr<term::TerminalSession> session_;
        int rows_;
        int cols_;
        TerminalViewColors colors_;
        std::string title_;
        bool bell_ = false;
        bool exited_ = false;
        std::vector<std::string> hostCommands_;
        uint64_t drawnVersion_ = 0;
        int lastCursorRow_ = 0;
        int lastCursorCol_ = 0;
        bool lastCursorVisible_ = false;

        // Mouse state
        bool selectingWithMouse_ = false;
        bool appMouseDown_ = false;
        int appMouseButton_ = 0;
        int lastMouseRow_ = -1;
        int lastMouseCol_ = -1;
        float wheelAccum_ = 0.0f;
    };

} // namespace xterm
