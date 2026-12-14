#pragma once

// =============================================================================
// term/emulator/charwidth.hpp — How many columns a code point occupies
// =============================================================================
// 0 = combining / zero-width, 1 = normal, 2 = East Asian wide or emoji.
// Based on Unicode 15 East_Asian_Width (W/F), Emoji_Presentation and
// general categories Mn/Me/Cf.
// =============================================================================

namespace xterm::term
{

    int charWidth(char32_t cp);

} // namespace xterm::term
