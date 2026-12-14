#pragma once

// =============================================================================
// term/grid/line.hpp — One row of cells
// =============================================================================
// `wrapped` is true when the text on this row continues on the next row
// because it hit the right margin (soft wrap). Reflow on resize and text
// extraction (copy) rely on it to join soft-wrapped rows back together.
// =============================================================================

#include "cell.hpp"
#include <vector>

namespace xterm::term
{

    struct Line
    {
        std::vector<Cell> cells;
        bool wrapped = false;

        Line() = default;
        explicit Line(int cols, const Cell &fill = Cell{}) : cells(static_cast<size_t>(cols), fill) {}

        int size() const { return static_cast<int>(cells.size()); }
        Cell &operator[](int c) { return cells[static_cast<size_t>(c)]; }
        const Cell &operator[](int c) const { return cells[static_cast<size_t>(c)]; }

        /// Number of columns up to and including the last non-blank cell.
        int usedLength() const
        {
            for (int c = size() - 1; c >= 0; --c)
                if (!cells[static_cast<size_t>(c)].isBlank())
                    return c + 1;
            return 0;
        }

        void resize(int cols, const Cell &fill = Cell{})
        {
            cells.resize(static_cast<size_t>(cols), fill);
            // A wide char cut in half at the new right edge becomes a blank.
            if (cols > 0 && cells[static_cast<size_t>(cols - 1)].isWide())
                cells[static_cast<size_t>(cols - 1)] = fill;
        }

        void fill(const Cell &c)
        {
            for (auto &x : cells)
                x = c;
            wrapped = false;
        }
    };

} // namespace xterm::term
