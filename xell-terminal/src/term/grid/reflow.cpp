// =============================================================================
// term/grid/reflow.cpp
// =============================================================================

#include "reflow.hpp"
#include <algorithm>

namespace xterm::term
{

    namespace
    {
        /// Height-only change: keep the cursor row's content in place relative
        /// to the bottom, trading rows with the scrollback.
        void resizeRowsOnly(Screen &screen, Scrollback &history, int newRows)
        {
            const int cols = screen.cols();
            std::vector<Line> &lines = screen.lines();
            int oldRows = screen.rows();
            Cursor cur = screen.cursor;

            if (newRows < oldRows)
            {
                // Drop blank rows below the cursor first, then push from the top.
                int excess = oldRows - newRows;
                int lastUsed = oldRows - 1;
                while (excess > 0 && lastUsed > cur.row && lines[static_cast<size_t>(lastUsed)].usedLength() == 0)
                {
                    lines.pop_back();
                    --lastUsed;
                    --excess;
                }
                for (int i = 0; i < excess; ++i)
                {
                    history.push(std::move(lines.front()));
                    lines.erase(lines.begin());
                    --cur.row;
                }
            }
            else if (newRows > oldRows)
            {
                // Pull lines back from history so the prompt stays at the bottom.
                int grow = newRows - oldRows;
                int pulled = 0;
                while (pulled < grow && !history.empty())
                {
                    Line l = history.popNewest();
                    l.resize(cols);
                    lines.insert(lines.begin(), std::move(l));
                    ++pulled;
                    ++cur.row;
                }
                for (int i = pulled; i < grow; ++i)
                    lines.emplace_back(cols);
            }

            screen.cursor = cur;
            screen.resizeSimple(newRows, cols); // fixes counts, margins, tabs, clamps
        }
    } // namespace

    void reflowResize(Screen &screen, Scrollback &history, int newRows, int newCols)
    {
        newRows = std::max(1, newRows);
        newCols = std::max(1, newCols);
        if (newCols == screen.cols())
        {
            if (newRows != screen.rows())
                resizeRowsOnly(screen, history, newRows);
            return;
        }

        const Cursor oldCursor = screen.cursor;
        const int sbCount = history.size();

        // ---- 1. Gather physical lines: history + screen down to last used row
        int lastRow = oldCursor.row;
        for (int r = screen.rows() - 1; r > lastRow; --r)
        {
            if (screen.line(r).usedLength() > 0)
            {
                lastRow = r;
                break;
            }
        }

        std::vector<Line> physical;
        physical.reserve(static_cast<size_t>(sbCount + lastRow + 1));
        for (auto &l : history.raw())
            physical.push_back(std::move(l));
        for (int r = 0; r <= lastRow; ++r)
            physical.push_back(std::move(screen.line(r)));
        history.raw().clear();

        const int cursorPhys = sbCount + oldCursor.row;

        // ---- 2. Join into logical lines, re-wrap at the new width
        std::vector<Line> out;
        out.reserve(physical.size());
        int newCursorRow = -1;
        int newCursorCol = 0;

        size_t i = 0;
        while (i < physical.size())
        {
            // Logical line spans physical[i..j]
            size_t j = i;
            while (j + 1 < physical.size() && physical[j].wrapped)
                ++j;

            std::vector<Cell> logical;
            long cursorOffset = -1;
            for (size_t k = i; k <= j; ++k)
            {
                const Line &pl = physical[k];
                int len = (k == j) ? pl.usedLength() : pl.size();
                // A wide char that did not fit at the right edge left a blank
                // padding cell behind; it is not part of the text.
                if (k < j && len > 0 && pl[len - 1].isBlank() && physical[k + 1].size() > 0 &&
                    physical[k + 1][0].isWide())
                    --len;
                if (static_cast<int>(k) == cursorPhys)
                {
                    cursorOffset = static_cast<long>(logical.size()) + oldCursor.col;
                    len = std::max(len, std::min(oldCursor.col, pl.size()));
                }
                for (int c = 0; c < len; ++c)
                    logical.push_back(pl[c]);
            }

            // Re-wrap
            const size_t firstOut = out.size();
            Line cur(newCols);
            int col = 0;
            long srcIdx = 0;
            for (const Cell &cell : logical)
            {
                if (cell.isSpacer())
                {
                    ++srcIdx;
                    continue; // re-created with its head below
                }
                const int w = cell.isWide() ? 2 : 1;
                if (col + w > newCols)
                {
                    cur.wrapped = true;
                    out.push_back(std::move(cur));
                    cur = Line(newCols);
                    col = 0;
                }
                if (srcIdx == cursorOffset)
                {
                    newCursorRow = static_cast<int>(out.size());
                    newCursorCol = col;
                }
                cur[col] = cell;
                if (w == 2 && col + 1 < newCols)
                {
                    Cell spacer = cell;
                    spacer.ch = U' ';
                    spacer.width = 0;
                    cur[col + 1] = spacer;
                }
                col += w;
                ++srcIdx;
            }
            // Cursor beyond the text (e.g. after a prompt's trailing space)
            if (cursorOffset >= 0 && newCursorRow < 0)
            {
                long extra = cursorOffset - srcIdx; // columns past the text end
                long target = col + std::max(0L, extra);
                while (target >= newCols)
                {
                    cur.wrapped = true;
                    out.push_back(std::move(cur));
                    cur = Line(newCols);
                    target -= newCols;
                }
                newCursorRow = static_cast<int>(out.size());
                newCursorCol = static_cast<int>(target);
            }
            out.push_back(std::move(cur));
            (void)firstOut;
            i = j + 1;
        }

        if (out.empty())
            out.emplace_back(newCols);
        if (newCursorRow < 0)
        {
            newCursorRow = static_cast<int>(out.size()) - 1;
            newCursorCol = 0;
        }

        // ---- 3. Split back into history + screen
        int total = static_cast<int>(out.size());
        int start = std::max(0, total - newRows);
        start = std::min(start, newCursorRow); // keep the cursor on screen

        for (int k = 0; k < start; ++k)
            history.push(std::move(out[static_cast<size_t>(k)]));

        std::vector<Line> &lines = screen.lines();
        lines.clear();
        for (int k = start; k < total && static_cast<int>(lines.size()) < newRows; ++k)
            lines.push_back(std::move(out[static_cast<size_t>(k)]));
        while (static_cast<int>(lines.size()) < newRows)
            lines.emplace_back(newCols);

        screen.cursor.row = newCursorRow - start;
        screen.cursor.col = newCursorCol;
        screen.cursor.pendingWrap = false;
        screen.resizeSimple(newRows, newCols); // sets dimensions, margins, tabs; clamps
    }

} // namespace xterm::term
