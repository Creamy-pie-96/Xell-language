#pragma once

// =============================================================================
// term/emulator/modes.hpp — Terminal modes the running program can switch
// =============================================================================
// These are set by escape sequences from the program (SM/RM, DECSET/DECRST,
// DECSCUSR, ...) and read by the input encoders and the UI. Nothing here is
// specific to any shell or language.
// =============================================================================

namespace xterm::term
{

    enum class MouseTracking
    {
        None,
        X10,         // ?9    press only
        Normal,      // ?1000 press + release (+ wheel)
        ButtonEvent, // ?1002 + motion while a button is held
        AnyEvent,    // ?1003 + all motion
    };

    enum class MouseEncoding
    {
        Default, // ESC [ M Cb Cx Cy  (coordinates limited to 223)
        Utf8,    // ?1005
        Sgr,     // ?1006  ESC [ < b ; x ; y M/m
        Urxvt,   // ?1015  ESC [ b ; x ; y M
    };

    enum class CursorShape
    {
        Block,
        Underline,
        Bar,
    };

    struct Modes
    {
        bool appCursorKeys = false;   // ?1   DECCKM
        bool appKeypad = false;       // ESC = / ESC >  (DECKPAM/DECKPNM), ?66
        bool autowrap = true;         // ?7   DECAWM
        bool origin = false;          // ?6   DECOM
        bool insert = false;          // 4    IRM
        bool newline = false;         // 20   LNM
        bool reverseVideo = false;    // ?5   DECSCNM
        bool cursorVisible = true;    // ?25  DECTCEM
        bool cursorBlink = true;      // ?12 / DECSCUSR
        CursorShape cursorShape = CursorShape::Block;
        bool altScreen = false;       // ?47 / ?1047 / ?1049
        bool bracketedPaste = false;  // ?2004
        bool focusEvents = false;     // ?1004
        bool alternateScroll = true;  // ?1007 wheel → arrow keys on the alt screen
        bool synchronizedOutput = false; // ?2026
        MouseTracking mouse = MouseTracking::None;
        MouseEncoding mouseEncoding = MouseEncoding::Default;

        bool mouseReporting() const { return mouse != MouseTracking::None; }
    };

} // namespace xterm::term
