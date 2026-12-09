#pragma once

// =============================================================================
// embedded_terminal.hpp — Embeddable PTY terminal for the IDE bottom panel
// =============================================================================
// Wraps PTY + VTParser + ScreenBuffer into a self-contained widget that can
// be embedded as a sub-panel. Runs its own reader thread to feed PTY output
// into the VT parser.
// =============================================================================

#include <string>
#include <vector>
#include <thread>
#include <mutex>
#include <atomic>
#include <chrono>
#include "../terminal/types.hpp"
#include "../terminal/screen_buffer.hpp"
#include "../terminal/vt_parser.hpp"
#include "../terminal/input_handler.hpp"
#include "../pty/pty.hpp"

#ifdef _WIN32
#include <cstdlib> // _dupenv_s
#else
#include <unistd.h>
#include <pwd.h>
#endif

namespace xterm
{

    class EmbeddedTerminal
    {
    public:
        EmbeddedTerminal(int rows, int cols)
            : rows_(rows), cols_(cols),
              screenBuffer_(rows, cols),
              vtParser_(screenBuffer_)
        {
        }

        ~EmbeddedTerminal()
        {
            stop();
        }

        // Non-copyable
        EmbeddedTerminal(const EmbeddedTerminal &) = delete;
        EmbeddedTerminal &operator=(const EmbeddedTerminal &) = delete;

        /// Start the embedded terminal with the Xell shell
        bool start()
        {
            if (running_.load())
                return true; // already running

            if (readerThread_.joinable())
            {
                running_.store(false);
                readerThread_.join();
                pty_.kill();
            }

            std::string xellBin = findXellBinary();
            if (xellBin.empty())
                return false;

            // Spawn plain xell REPL (no --terminal; that would launch the full GUI)
            std::vector<std::string> args;
            if (!pty_.spawn(xellBin, rows_, cols_, args))
                return false;

            running_.store(true);
            readerThread_ = std::thread([this]()
                                        { readerLoop(); });
            return true;
        }

        /// Stop the terminal
        void stop()
        {
            running_.store(false);
            if (readerThread_.joinable())
                readerThread_.join();
            pty_.kill();
        }

        bool isRunning() const { return running_.load(); }

        bool hasForegroundChild() const
        {
            return running_.load() && pty_.hasForegroundChild();
        }

        std::string foregroundProcessName() const
        {
            if (!running_.load())
                return "xell";
            std::string name = pty_.foregroundProcessName();
            return name.empty() ? std::string("xell") : name;
        }

        bool sendCdIfIdle(const std::string &dir)
        {
            if (dir.empty() || !running_.load() || pty_.hasForegroundChild())
                return false;
            std::string escaped;
            for (char c : dir)
            {
                if (c == '"' || c == '\\' || c == '$' || c == '`')
                    escaped += '\\';
                escaped += c;
            }
            pty_.write("cd \"" + escaped + "\"\n");
            return true;
        }

        /// Resize the embedded terminal
        void resize(int rows, int cols)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            rows_ = rows;
            cols_ = cols;
            screenBuffer_.resize(rows, cols);
            if (running_.load())
                pty_.resize(rows, cols);
        }

        /// Send keyboard input to the PTY
        void write(const std::string &data)
        {
            if (running_.load())
                pty_.write(data);
        }

        /// Handle an SDL keyboard event — translate to PTY bytes
        void handleKeyEvent(const SDL_Event &event)
        {
            if (!running_.load())
                return;
            // Reset scroll offset on any key press (snap to bottom)
            scrollOffset_ = 0;
            auto result = InputHandler::translate(event, false);
            if (result.action == InputAction::PASTE)
            {
                char *clip = SDL_GetClipboardText();
                if (clip)
                {
                    if (clip[0] != '\0')
                        pty_.write(clip);
                    SDL_free(clip);
                }
                return;
            }
            if (!result.data.empty())
                pty_.write(result.data);
        }

        /// Handle text input
        void handleTextInput(const std::string &text)
        {
            if (running_.load())
            {
                scrollOffset_ = 0; // Snap to bottom on input
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    selection_.clear();
                }
                pty_.write(text);
            }
        }

        void startSelection(int row, int col)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            row = std::clamp(row, 0, std::max(0, rows_ - 1));
            col = std::clamp(col, 0, std::max(0, cols_ - 1));
            selection_.active = true;
            selection_.has_selection = true;
            selection_.start = {row, col};
            selection_.end = {row, col};
        }

        void updateSelection(int row, int col)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!selection_.active)
                return;
            row = std::clamp(row, 0, std::max(0, rows_ - 1));
            col = std::clamp(col, 0, std::max(0, cols_ - 1));
            selection_.end = {row, col};
        }

        void finishSelection()
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (selection_.active)
            {
                selection_.active = false;
                if (selection_.start == selection_.end)
                    selection_.clear();
            }
        }

        void clearSelection()
        {
            std::lock_guard<std::mutex> lock(mutex_);
            selection_.clear();
        }

        bool hasSelection() const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            return selection_.has_selection;
        }

        std::string getSelectedText() const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!selection_.has_selection)
                return "";
            return screenBuffer_.extract_text(selection_, scrollOffset_);
        }

        /// Scroll up into scrollback history
        void scrollUp(int lines = 3)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            int maxOffset = screenBuffer_.scrollback_size();
            scrollOffset_ = std::min(scrollOffset_ + lines, maxOffset);
        }

        /// Scroll down (towards live content)
        void scrollDown(int lines = 3)
        {
            scrollOffset_ = std::max(0, scrollOffset_ - lines);
        }

        void scrollTo(int offset)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            int maxOffset = screenBuffer_.scrollback_size();
            scrollOffset_ = std::clamp(offset, 0, maxOffset);
        }

        int scrollOffset() const { return scrollOffset_; }

        /// Total number of scrollback lines available
        int scrollbackSize() const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            return screenBuffer_.scrollback_size();
        }

        /// Check if there's new data to render
        bool hasNewData()
        {
            bool expected = true;
            return hasNewData_.compare_exchange_strong(expected, false);
        }

        /// Get the current cell grid for rendering
        /// Returns a snapshot of the screen buffer
        std::vector<std::vector<Cell>> getCells() const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            std::vector<std::vector<Cell>> cells(rows_);
            for (int r = 0; r < rows_; r++)
            {
                cells[r].resize(cols_);
                for (int c = 0; c < cols_; c++)
                {
                    cells[r][c] = screenBuffer_.get_cell(r, c);
                }
            }
            return cells;
        }

        /// Copy the screen buffer cells directly into an output grid
        /// starting at the given row/col offset. Supports scrollback via scrollOffset_.
        void renderInto(std::vector<std::vector<Cell>> &grid, int startRow,
                        Color themeBg = Color::default_bg(), int startCol = 0) const
        {
            std::lock_guard<std::mutex> lock(mutex_);

            const Color defBg = Color::default_bg();
            auto applyThemeBg = [&](Cell &cell, int r, int c)
            {
                if (cell.bg.r == defBg.r && cell.bg.g == defBg.g && cell.bg.b == defBg.b)
                    cell.bg = themeBg;
                if (selection_.has_selection && selection_.contains(r, c))
                    cell.bg = Color{45, 85, 145};
            };

            int sbSize = screenBuffer_.scrollback_size();

            if (scrollOffset_ > 0)
            {
                // We're scrolled back — show scrollback lines
                for (int r = 0; r < rows_ && startRow + r < (int)grid.size(); r++)
                {
                    int rowCols = (int)grid[startRow + r].size();
                    int availCols = std::max(0, rowCols - startCol);
                    int sbLine = sbSize - scrollOffset_ + r;
                    if (sbLine >= 0 && sbLine < sbSize)
                    {
                        const auto &sbRow = screenBuffer_.scrollback_line(sbLine);
                        int copyCols = std::min({cols_, availCols, (int)sbRow.size()});
                        for (int c = 0; c < copyCols; c++)
                        {
                            Cell cell = sbRow[c];
                            applyThemeBg(cell, r, c);
                            cell.dirty = true;
                            grid[startRow + r][startCol + c] = cell;
                        }
                        for (int c = copyCols; c < std::min(cols_, availCols); c++)
                        {
                            Cell blank{};
                            blank.ch = U' ';
                            blank.bg = (selection_.has_selection && selection_.contains(r, c)) ? Color{45, 85, 145} : themeBg;
                            blank.fg = Color::default_fg();
                            blank.dirty = true;
                            grid[startRow + r][startCol + c] = blank;
                        }
                    }
                    else if (sbLine >= sbSize)
                    {
                        int gridRow = sbLine - sbSize;
                        if (gridRow >= 0 && gridRow < rows_)
                        {
                            int copyCols = std::min(cols_, availCols);
                            for (int c = 0; c < copyCols; c++)
                            {
                                Cell cell = screenBuffer_.get_cell(gridRow, c);
                                applyThemeBg(cell, r, c);
                                cell.dirty = true;
                                grid[startRow + r][startCol + c] = cell;
                            }
                            for (int c = copyCols; c < std::min(cols_, availCols); c++)
                            {
                                Cell blank{};
                                blank.ch = U' ';
                                blank.bg = (selection_.has_selection && selection_.contains(r, c)) ? Color{45, 85, 145} : themeBg;
                                blank.fg = Color::default_fg();
                                blank.dirty = true;
                                grid[startRow + r][startCol + c] = blank;
                            }
                        }
                    }
                }
            }
            else
            {
                // Normal rendering (no scroll offset)
                for (int r = 0; r < rows_ && startRow + r < (int)grid.size(); r++)
                {
                    int rowCols = (int)grid[startRow + r].size();
                    int availCols = std::max(0, rowCols - startCol);
                    int copyCols = std::min(cols_, availCols);
                    for (int c = 0; c < copyCols; c++)
                    {
                        Cell cell = screenBuffer_.get_cell(r, c);
                        applyThemeBg(cell, r, c);
                        cell.dirty = true;
                        grid[startRow + r][startCol + c] = cell;
                    }
                    for (int c = copyCols; c < std::min(cols_, availCols); c++)
                    {
                        Cell blank{};
                        blank.ch = U' ';
                        blank.bg = (selection_.has_selection && selection_.contains(r, c)) ? Color{45, 85, 145} : themeBg;
                        blank.fg = Color::default_fg();
                        blank.dirty = true;
                        grid[startRow + r][startCol + c] = blank;
                    }
                }
                // Render cursor as a reverse-video block
                int cr = screenBuffer_.cursor_row;
                int cc = screenBuffer_.cursor_col;
                if (cr >= 0 && cr < rows_ && cc >= 0 && cc < cols_ &&
                    startRow + cr < (int)grid.size() && startCol + cc < (int)grid[startRow + cr].size())
                {
                    auto &cell = grid[startRow + cr][startCol + cc];
                    std::swap(cell.fg, cell.bg);
                    cell.dirty = true;
                }
            }
        }

        /// Get cursor position
        std::pair<int, int> cursorPos() const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            return {screenBuffer_.cursor_row, screenBuffer_.cursor_col};
        }

        int rows() const { return rows_; }
        int cols() const { return cols_; }

    private:
        int rows_;
        int cols_;
        mutable ScreenBuffer screenBuffer_;
        VTParser vtParser_;
        PTY pty_;

        int scrollOffset_ = 0; // How many lines scrolled back into scrollback
        TextSelection selection_{};

        std::thread readerThread_;
        mutable std::mutex mutex_;
        std::atomic<bool> running_{false};
        std::atomic<bool> hasNewData_{false};

        void readerLoop()
        {
            while (running_.load())
            {
                std::string data = pty_.read(100);
                if (!data.empty())
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    vtParser_.feed(data);
                    hasNewData_.store(true);
                }
                else
                {
                    // Small sleep to avoid busy-waiting
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }

                if (!pty_.is_alive())
                {
                    // Respawn or mark as stopped
                    running_.store(false);
                    break;
                }
            }
        }

        static std::string findXellBinary()
        {
            // Prefer project-local / newly-built binaries before system PATH
            std::vector<std::string> candidates = {
                "./build/xell",
                "../build/xell",
                "./xell",
                "/usr/local/bin/xell",
                "/usr/bin/xell",
                "xell" // rely on PATH
            };

            // Also try relative to /proc/self/exe (Linux)
#ifndef _WIN32
            char selfPath[1024] = {0};
            ssize_t len = readlink("/proc/self/exe", selfPath, sizeof(selfPath) - 1);
            if (len > 0)
            {
                selfPath[len] = '\0';
                std::string dir(selfPath);
                auto pos = dir.rfind('/');
                if (pos != std::string::npos)
                {
                    dir = dir.substr(0, pos);
                    candidates.insert(candidates.begin(), dir + "/../../build/xell");
                    candidates.insert(candidates.begin(), dir + "/xell");
                }
            }
#endif

            for (const auto &c : candidates)
            {
                // For "xell" (no path), check if it's in PATH
                if (c.find('/') == std::string::npos && c.find('\\') == std::string::npos)
                {
                    // Use `which` to find it
                    std::string cmd = "which " + c + " 2>/dev/null";
                    FILE *fp = popen(cmd.c_str(), "r");
                    if (fp)
                    {
                        char buf[512] = {0};
                        if (fgets(buf, sizeof(buf), fp))
                        {
                            std::string result(buf);
                            while (!result.empty() && (result.back() == '\n' || result.back() == '\r'))
                                result.pop_back();
                            pclose(fp);
                            if (!result.empty())
                                return result;
                        }
                        else
                        {
                            pclose(fp);
                        }
                    }
                    continue;
                }
                // Check if the file exists
                if (access(c.c_str(), X_OK) == 0)
                    return c;
            }

            // Fallback: return "xell" and hope it's in PATH
            return "xell";
        }

        static std::string getDefaultShell()
        {
#ifdef _WIN32
            char *shell = nullptr;
            size_t len = 0;
            if (_dupenv_s(&shell, &len, "COMSPEC") == 0 && shell)
            {
                std::string s(shell);
                free(shell);
                return s;
            }
            return "cmd.exe";
#else
            const char *shell = std::getenv("SHELL");
            if (shell && shell[0])
                return std::string(shell);
            struct passwd *pw = getpwuid(getuid());
            if (pw && pw->pw_shell && pw->pw_shell[0])
                return std::string(pw->pw_shell);
            return "/bin/sh";
#endif
        }
    };

} // namespace xterm
