#pragma once

// =============================================================================
// term/grid/reflow.hpp — Resize the primary screen + history, re-wrapping text
// =============================================================================
// When the width changes, soft-wrapped rows (Line::wrapped) are joined back
// into logical lines and wrapped again at the new width, so long output is
// neither cut off nor left with stale line breaks. The cursor follows its
// character. When only the height changes, rows move between the screen and
// the scrollback without re-wrapping.
// =============================================================================

#include "screen.hpp"
#include "scrollback.hpp"

namespace xterm::term
{

    /// Resize `screen` to newRows x newCols, moving lines to/from `history`.
    void reflowResize(Screen &screen, Scrollback &history, int newRows, int newCols);

} // namespace xterm::term
