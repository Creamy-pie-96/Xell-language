// Input encoder tests.

#include "test_framework.hpp"
#include "term/input/encoders.hpp"

using namespace xterm::term;

TEST(keys_cursor_modes)
{
    Modes m;
    KeyEvent up{Key::Up, 0, 0};
    CHECK_EQ(encodeKey(up, m), std::string("\x1b[A"));
    m.appCursorKeys = true;
    CHECK_EQ(encodeKey(up, m), std::string("\x1bOA"));
    up.modifiers = mods::Ctrl;
    CHECK_EQ(encodeKey(up, m), std::string("\x1b[1;5A"));
}

TEST(keys_ctrl_alt_and_specials)
{
    Modes m;
    CHECK_EQ(encodeKey({Key::Char, U'c', mods::Ctrl}, m), std::string("\x03"));
    CHECK_EQ(encodeKey({Key::Char, U'[', mods::Ctrl}, m), std::string("\x1b"));
    CHECK_EQ(encodeKey({Key::Char, U'b', mods::Alt}, m), std::string("\x1b" "b"));
    CHECK_EQ(encodeKey({Key::Char, U'b', static_cast<uint8_t>(mods::Alt | mods::Shift)}, m), std::string("\x1b" "B"));
    CHECK_EQ(encodeKey({Key::Char, U'x', 0}, m), std::string("")); // plain text comes via text input
    CHECK_EQ(encodeKey({Key::Enter, 0, mods::Shift}, m), std::string("\x1b[13;2u"));
    CHECK_EQ(encodeKey({Key::Tab, 0, mods::Shift}, m), std::string("\x1b[Z"));
    CHECK_EQ(encodeKey({Key::Delete, 0, 0}, m), std::string("\x1b[3~"));
    CHECK_EQ(encodeKey({Key::PageUp, 0, mods::Shift}, m), std::string("\x1b[5;2~"));
    CHECK_EQ(encodeKey({Key::F1, 0, 0}, m), std::string("\x1bOP"));
    CHECK_EQ(encodeKey({Key::F5, 0, mods::Ctrl}, m), std::string("\x1b[15;5~"));
}

TEST(mouse_encodings)
{
    Modes m;
    MouseEvent press{MouseAction::Press, 0, 4, 9, 0};
    CHECK_EQ(encodeMouse(press, m), std::string("")); // not requested
    m.mouse = MouseTracking::Normal;
    CHECK_EQ(encodeMouse(press, m), std::string("\x1b[M\x20\x2a\x25"));
    m.mouseEncoding = MouseEncoding::Sgr;
    CHECK_EQ(encodeMouse(press, m), std::string("\x1b[<0;10;5M"));
    MouseEvent rel{MouseAction::Release, 0, 4, 9, 0};
    CHECK_EQ(encodeMouse(rel, m), std::string("\x1b[<0;10;5m"));
    MouseEvent wheel{MouseAction::WheelUp, 0, 0, 0, 0};
    CHECK_EQ(encodeMouse(wheel, m), std::string("\x1b[<64;1;1M"));
    MouseEvent move{MouseAction::Move, -1, 0, 0, 0};
    CHECK_EQ(encodeMouse(move, m), std::string("")); // Normal tracking: no motion
    m.mouse = MouseTracking::AnyEvent;
    CHECK_EQ(encodeMouse(move, m), std::string("\x1b[<35;1;1M"));
}

TEST(paste_bracketed_and_sanitised)
{
    Modes m;
    CHECK_EQ(encodePaste("a\r\nb\nc", m), std::string("a\rb\rc"));
    m.bracketedPaste = true;
    CHECK_EQ(encodePaste("x\x1b[201~y\n", m), std::string("\x1b[200~x[201~y\r\x1b[201~"));
}
