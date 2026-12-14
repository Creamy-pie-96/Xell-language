#pragma once

// =============================================================================
// term/grid/screen.hpp — The visible grid: lines, cursor, margins, tab stops
// =============================================================================
// Pure data + primitive editing operations. It has no idea about escape
// sequences or modes; the emulator (term/emulator/terminal.cpp) decides which
// primitive to call. Every erase/shift primitive keeps wide characters
// consistent (never leaves half of a wide char behind).
// =============================================================================

#include "line.hpp"
#include "scrollback.hpp"
#include <vector>

namespace xterm::term
{

    struct Cursor
    {
        int row = 0;
        int col = 0;
        /// DEC "last column flag": the cursor sits on the last column after
        /// printing there; the *next* printable char wraps first.
        bool pendingWrap = false;
    };

    class Screen
    {
    public:
        Screen(int rows, int cols);

        int rows() const { return rows_; }
        int cols() const { return cols_; }

        Line &line(int r) { return lines_[static_cast<size_t>(r)]; }
        const Line &line(int r) const { return lines_[static_cast<size_t>(r)]; }
        Cell &cell(int r, int c) { return lines_[static_cast<size_t>(r)][c]; }
        const Cell &cell(int r, int c) const { return lines_[static_cast<size_t>(r)][c]; }
        std::vector<Line> &lines() { return lines_; }
        const std::vector<Line> &lines() const { return lines_; }

        Cursor cursor;

        // --- Scroll region (DECSTBM), inclusive row indices ---
        int marginTop() const { return top_; }
        int marginBottom() const { return bottom_; }
        void setMargins(int top, int bottom);
        void resetMargins();

        // --- Tab stops ---
        void resetTabStops();
        void setTabStop(int col);
        void clearTabStop(int col);
        void clearAllTabStops();
        int nextTabStop(int col) const; // returns cols-1 if none
        int prevTabStop(int col) const; // returns 0 if none

        // --- Region scrolling ---
        /// Move rows [top..bottom] up by n. Rows leaving at `top` go to `sink`
        /// (if non-null), new rows at the bottom are blank with `erase` bg.
        void scrollUp(int top, int bottom, int n, const CellStyle &erase, Scrollback *sink);
        /// Move rows [top..bottom] down by n; new rows at the top are blank.
        void scrollDown(int top, int bottom, int n, const CellStyle &erase);

        // --- Erase / shift within rows ---
        void eraseCells(int row, int fromCol, int toColExclusive, const CellStyle &erase);
        void eraseRows(int fromRow, int toRowExclusive, const CellStyle &erase);
        void insertCells(int row, int col, int n, const CellStyle &erase);
        void deleteCells(int row, int col, int n, const CellStyle &erase);

        /// Resize without reflowing (truncate / pad). Cursor is clamped.
        void resizeSimple(int rows, int cols);

        void fillAll(const Cell &c);
        void clampCursor();

        /// If column `col` splits a wide char pair (col-1 is a wide head and
        /// col is its spacer), blank both halves.
        void breakWideAt(int row, int col, const CellStyle &erase);

    private:
        int rows_;
        int cols_;
        int top_ = 0;
        int bottom_ = 0;
        std::vector<Line> lines_;
        std::vector<bool> tabStops_;
    };

} // namespace xterm::term
