#pragma once

// =============================================================================
// term/session/snapshot.hpp — A finished picture of the viewport, for drawing
// =============================================================================
// Produced by TerminalSession::snapshot() under the session lock; afterwards
// the UI can draw it at leisure without blocking the reader thread. Colors are
// fully resolved (palette, inverse, dim, hidden, selection already applied).
// =============================================================================

#include "../emulator/modes.hpp"
#include "../emulator/palette.hpp"
#include <cstdint>
#include <vector>

namespace xterm::term
{

    struct ViewCell
    {
        char32_t ch = U' ';
        Rgb fg;
        Rgb bg;
        uint16_t attrs = 0; // attr:: bits (Inverse/Dim/Hidden already applied to colors)
        uint8_t width = 1;  // 1, 2 (wide head) or 0 (spacer: draw nothing)
        bool selected = false;
        uint32_t link = 0;
    };

    struct SnapshotCursor
    {
        int row = 0;
        int col = 0;
        bool visible = true; // false when hidden by the program or scrolled away
        bool blink = true;
        CursorShape shape = CursorShape::Block;
        Rgb color;
    };

    struct Snapshot
    {
        int rows = 0;
        int cols = 0;
        std::vector<ViewCell> cells; // rows * cols, row-major
        SnapshotCursor cursor;
        Rgb defaultFg;
        Rgb defaultBg;

        // Scrolling state (for scrollbars)
        int historyLines = 0; // lines in scrollback (0 on the alt screen)
        int viewOffset = 0;   // how many lines the view is above the live bottom
        bool altScreen = false;
        bool mouseReporting = false;
        uint64_t version = 0; // increases whenever content may have changed

        const ViewCell &at(int r, int c) const { return cells[static_cast<size_t>(r * cols + c)]; }
    };

} // namespace xterm::term
