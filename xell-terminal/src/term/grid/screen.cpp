// =============================================================================
// term/grid/screen.cpp
// =============================================================================

#include "screen.hpp"
#include <algorithm>

namespace xterm::term
{

    Screen::Screen(int rows, int cols)
        : rows_(std::max(1, rows)), cols_(std::max(1, cols))
    {
        lines_.assign(static_cast<size_t>(rows_), Line(cols_));
        resetMargins();
        resetTabStops();
    }

    // ---------------------------------------------------------------- margins

    void Screen::setMargins(int top, int bottom)
    {
        top = std::clamp(top, 0, rows_ - 1);
        bottom = std::clamp(bottom, 0, rows_ - 1);
        if (top >= bottom)
        {
            resetMargins();
            return;
        }
        top_ = top;
        bottom_ = bottom;
    }

    void Screen::resetMargins()
    {
        top_ = 0;
        bottom_ = rows_ - 1;
    }

    // --------------------------------------------------------------- tab stops

    void Screen::resetTabStops()
    {
        tabStops_.assign(static_cast<size_t>(cols_), false);
        for (int c = 8; c < cols_; c += 8)
            tabStops_[static_cast<size_t>(c)] = true;
    }

    void Screen::setTabStop(int col)
    {
        if (col >= 0 && col < cols_)
            tabStops_[static_cast<size_t>(col)] = true;
    }

    void Screen::clearTabStop(int col)
    {
        if (col >= 0 && col < cols_)
            tabStops_[static_cast<size_t>(col)] = false;
    }

    void Screen::clearAllTabStops()
    {
        std::fill(tabStops_.begin(), tabStops_.end(), false);
    }

    int Screen::nextTabStop(int col) const
    {
        for (int c = col + 1; c < cols_; ++c)
            if (tabStops_[static_cast<size_t>(c)])
                return c;
        return cols_ - 1;
    }

    int Screen::prevTabStop(int col) const
    {
        for (int c = col - 1; c > 0; --c)
            if (tabStops_[static_cast<size_t>(c)])
                return c;
        return 0;
    }

    // --------------------------------------------------------------- scrolling

    void Screen::scrollUp(int top, int bottom, int n, const CellStyle &erase, Scrollback *sink)
    {
        top = std::clamp(top, 0, rows_ - 1);
        bottom = std::clamp(bottom, 0, rows_ - 1);
        if (n <= 0 || top > bottom)
            return;
        const int height = bottom - top + 1;
        n = std::min(n, height);

        const Cell blank = Cell::blank(erase);
        for (int i = 0; i < n; ++i)
        {
            Line leaving = std::move(lines_[static_cast<size_t>(top)]);
            for (int r = top; r < bottom; ++r)
                lines_[static_cast<size_t>(r)] = std::move(lines_[static_cast<size_t>(r + 1)]);
            lines_[static_cast<size_t>(bottom)] = Line(cols_, blank);
            if (sink)
                sink->push(std::move(leaving));
        }
    }

    void Screen::scrollDown(int top, int bottom, int n, const CellStyle &erase)
    {
        top = std::clamp(top, 0, rows_ - 1);
        bottom = std::clamp(bottom, 0, rows_ - 1);
        if (n <= 0 || top > bottom)
            return;
        const int height = bottom - top + 1;
        n = std::min(n, height);

        const Cell blank = Cell::blank(erase);
        for (int r = bottom; r >= top + n; --r)
            lines_[static_cast<size_t>(r)] = std::move(lines_[static_cast<size_t>(r - n)]);
        for (int r = top; r < top + n; ++r)
            lines_[static_cast<size_t>(r)] = Line(cols_, blank);
    }

    // ----------------------------------------------------------------- erasing

    void Screen::breakWideAt(int row, int col, const CellStyle &erase)
    {
        if (row < 0 || row >= rows_ || col <= 0 || col >= cols_)
            return;
        Line &l = lines_[static_cast<size_t>(row)];
        if (l[col].isSpacer() && l[col - 1].isWide())
        {
            l[col - 1] = Cell::blank(erase);
            l[col] = Cell::blank(erase);
        }
    }

    void Screen::eraseCells(int row, int fromCol, int toColExclusive, const CellStyle &erase)
    {
        if (row < 0 || row >= rows_)
            return;
        fromCol = std::clamp(fromCol, 0, cols_);
        toColExclusive = std::clamp(toColExclusive, 0, cols_);
        if (fromCol >= toColExclusive)
            return;
        breakWideAt(row, fromCol, erase);
        breakWideAt(row, toColExclusive, erase);
        Line &l = lines_[static_cast<size_t>(row)];
        const Cell blank = Cell::blank(erase);
        for (int c = fromCol; c < toColExclusive; ++c)
            l[c] = blank;
        if (toColExclusive >= cols_)
            l.wrapped = false;
    }

    void Screen::eraseRows(int fromRow, int toRowExclusive, const CellStyle &erase)
    {
        fromRow = std::clamp(fromRow, 0, rows_);
        toRowExclusive = std::clamp(toRowExclusive, 0, rows_);
        const Cell blank = Cell::blank(erase);
        for (int r = fromRow; r < toRowExclusive; ++r)
            lines_[static_cast<size_t>(r)].fill(blank);
    }

    void Screen::insertCells(int row, int col, int n, const CellStyle &erase)
    {
        if (row < 0 || row >= rows_ || col < 0 || col >= cols_ || n <= 0)
            return;
        n = std::min(n, cols_ - col);
        breakWideAt(row, col, erase);
        Line &l = lines_[static_cast<size_t>(row)];
        for (int c = cols_ - 1; c >= col + n; --c)
            l[c] = l[c - n];
        const Cell blank = Cell::blank(erase);
        for (int c = col; c < col + n; ++c)
            l[c] = blank;
        // A wide char pushed off the edge leaves an orphan head at the end.
        if (l[cols_ - 1].isWide())
            l[cols_ - 1] = blank;
        l.wrapped = false;
    }

    void Screen::deleteCells(int row, int col, int n, const CellStyle &erase)
    {
        if (row < 0 || row >= rows_ || col < 0 || col >= cols_ || n <= 0)
            return;
        n = std::min(n, cols_ - col);
        breakWideAt(row, col, erase);
        breakWideAt(row, col + n, erase);
        Line &l = lines_[static_cast<size_t>(row)];
        for (int c = col; c < cols_ - n; ++c)
            l[c] = l[c + n];
        const Cell blank = Cell::blank(erase);
        for (int c = cols_ - n; c < cols_; ++c)
            l[c] = blank;
        l.wrapped = false;
    }

    // ------------------------------------------------------------------ resize

    void Screen::resizeSimple(int rows, int cols)
    {
        rows = std::max(1, rows);
        cols = std::max(1, cols);
        lines_.resize(static_cast<size_t>(rows), Line(cols));
        for (auto &l : lines_)
            l.resize(cols);
        rows_ = rows;
        cols_ = cols;
        resetMargins();
        resetTabStops();
        clampCursor();
    }

    void Screen::fillAll(const Cell &c)
    {
        for (auto &l : lines_)
            l.fill(c);
    }

    void Screen::clampCursor()
    {
        cursor.row = std::clamp(cursor.row, 0, rows_ - 1);
        cursor.col = std::clamp(cursor.col, 0, cols_ - 1);
        if (cursor.col < cols_ - 1)
            cursor.pendingWrap = false;
    }

} // namespace xterm::term
