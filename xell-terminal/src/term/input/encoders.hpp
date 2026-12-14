#pragma once

// =============================================================================
// term/input/encoders.hpp — UI-independent input → bytes for the program
// =============================================================================
// The UI translates its native events (SDL, Win32, ...) into these small
// structs; the encoders turn them into the byte sequences an xterm sends,
// honouring the modes the running program asked for (DECCKM, mouse
// tracking/encoding, bracketed paste, ...).
// =============================================================================

#include "../emulator/modes.hpp"
#include <cstdint>
#include <string>

namespace xterm::term
{

    namespace mods
    {
        constexpr uint8_t Shift = 1;
        constexpr uint8_t Alt = 2;
        constexpr uint8_t Ctrl = 4;
        constexpr uint8_t Super = 8;
    }

    enum class Key
    {
        None,
        Char, // a printable/ctrl-able character in KeyEvent::ch (with modifiers)
        Enter,
        Tab,
        Backspace,
        Escape,
        Up,
        Down,
        Left,
        Right,
        Home,
        End,
        PageUp,
        PageDown,
        Insert,
        Delete,
        F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    };

    struct KeyEvent
    {
        Key key = Key::None;
        char32_t ch = 0; // for Key::Char: the unshifted base character ('a', '[', '2' ...)
        uint8_t modifiers = 0;
    };

    /// Bytes for a key press. Returns "" for keys that should instead arrive
    /// as text input (plain printable characters without Ctrl/Alt).
    std::string encodeKey(const KeyEvent &ev, const Modes &modes);

    enum class MouseAction
    {
        Press,
        Release,
        Move,
        WheelUp,
        WheelDown,
        WheelLeft,
        WheelRight,
    };

    struct MouseEvent
    {
        MouseAction action = MouseAction::Press;
        int button = 0; // 0 left, 1 middle, 2 right; for Move: held button or -1
        int row = 0;    // 0-based cell coordinates
        int col = 0;
        uint8_t modifiers = 0;
    };

    /// Bytes for a mouse event, or "" if the program did not ask for it.
    std::string encodeMouse(const MouseEvent &ev, const Modes &modes);

    /// Paste text: normalises newlines to CR and wraps in ESC[200~ … ESC[201~
    /// when bracketed paste is on (any ESC inside the text is removed so the
    /// paste cannot end the bracket early or inject sequences).
    std::string encodePaste(const std::string &text, const Modes &modes);

    /// Encode a code point as UTF-8.
    std::string utf8Encode(char32_t cp);

} // namespace xterm::term
