#pragma once

// =============================================================================
// ui/terminal_input.hpp — SDL keyboard events → terminal engine input
// =============================================================================
// The only SDL-specific input code for terminals. It decides whether a key is
// a terminal-UI shortcut (copy, paste, zoom...) or input for the program, and
// converts program input into the engine's UI-independent KeyEvent.
// =============================================================================

#include "../term/input/encoders.hpp"
#include <SDL3/SDL.h>

namespace xterm
{

    /// What a key press means at the terminal-UI level.
    enum class InputAction
    {
        NONE,        // not handled here
        SEND_TO_PTY, // `key` should go to the program
        COPY,
        PASTE,
        SELECT_ALL,
        ZOOM_IN,
        ZOOM_OUT,
        ZOOM_RESET,
        SCROLL_PAGE_UP,
        SCROLL_PAGE_DOWN,
        SCROLL_TOP,
        SCROLL_BOTTOM,
    };

    struct TerminalKeyResult
    {
        InputAction action = InputAction::NONE;
        term::KeyEvent key;
    };

    /// Translate a key-down event. `hasSelection` lets Ctrl+C copy instead of
    /// sending SIGINT when text is selected.
    TerminalKeyResult translateTerminalKey(const SDL_KeyboardEvent &key, bool hasSelection);

    /// Should a TEXT_INPUT event be ignored because the matching key-down was
    /// already sent as a Ctrl/Alt combination?
    bool terminalTextSuppressed(SDL_Keymod mod);

    /// SDL modifier state → engine modifier bits.
    uint8_t toTermMods(SDL_Keymod mod);

} // namespace xterm
