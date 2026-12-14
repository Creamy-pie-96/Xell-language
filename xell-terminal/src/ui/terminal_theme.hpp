#pragma once

// =============================================================================
// ui/terminal_theme.hpp — Theme → terminal colors
// =============================================================================

#include "../theme/theme.hpp"
#include "terminal_view.hpp"

namespace xterm
{

    inline TerminalViewColors terminalColorsFromTheme(const UITheme &t)
    {
        TerminalViewColors c;
        c.bg = t.terminal.bg;
        c.fg = t.terminal.fg;
        c.cursor = t.terminal.cursor;
        c.selection = t.terminal.selection;
        c.ansi = t.terminal.ansiPalette;
        c.hasAnsi = false;
        for (const auto &a : t.terminal.ansiPalette)
            if (a.a != 0)
                c.hasAnsi = true;
        return c;
    }

} // namespace xterm
