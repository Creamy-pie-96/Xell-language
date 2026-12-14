// =============================================================================
// term/input/encoders.cpp
// =============================================================================

#include "encoders.hpp"

namespace xterm::term
{

    std::string utf8Encode(char32_t cp)
    {
        std::string out;
        if (cp < 0x80)
            out.push_back(static_cast<char>(cp));
        else if (cp < 0x800)
        {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
        else if (cp < 0x10000)
        {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
        else
        {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
        return out;
    }

    namespace
    {
        constexpr const char *ESC = "\x1b";

        /// xterm modifier parameter: 1 + shift(1) + alt(2) + ctrl(4) + super(8)
        int modParam(uint8_t m)
        {
            int v = 1;
            if (m & mods::Shift)
                v += 1;
            if (m & mods::Alt)
                v += 2;
            if (m & mods::Ctrl)
                v += 4;
            if (m & mods::Super)
                v += 8;
            return v;
        }

        /// Cursor-style keys: ESC [ X, ESC O X (app mode) or ESC [ 1 ; m X
        std::string cursorKey(char final, uint8_t m, bool appMode)
        {
            if (m & (mods::Shift | mods::Alt | mods::Ctrl | mods::Super))
                return std::string(ESC) + "[1;" + std::to_string(modParam(m)) + final;
            return std::string(ESC) + (appMode ? "O" : "[") + final;
        }

        /// Tilde keys: ESC [ n ~ or ESC [ n ; m ~
        std::string tildeKey(int n, uint8_t m)
        {
            if (m & (mods::Shift | mods::Alt | mods::Ctrl | mods::Super))
                return std::string(ESC) + "[" + std::to_string(n) + ";" + std::to_string(modParam(m)) + "~";
            return std::string(ESC) + "[" + std::to_string(n) + "~";
        }

        /// Ctrl+<char> → control byte, or -1 if there is none.
        int ctrlByte(char32_t c)
        {
            if (c >= 'a' && c <= 'z')
                return static_cast<int>(c - 'a' + 1);
            if (c >= 'A' && c <= 'Z')
                return static_cast<int>(c - 'A' + 1);
            switch (c)
            {
            case '@':
            case ' ':
            case '2':
                return 0;
            case '[':
            case '3':
                return 27;
            case '\\':
            case '4':
                return 28;
            case ']':
            case '5':
                return 29;
            case '^':
            case '6':
            case '~':
                return 30;
            case '_':
            case '7':
            case '/':
            case '-':
                return 31;
            case '8':
            case '?':
                return 127;
            default:
                return -1;
            }
        }
    } // namespace

    std::string encodeKey(const KeyEvent &ev, const Modes &modes)
    {
        const uint8_t m = ev.modifiers;
        const bool shift = m & mods::Shift;
        const bool alt = m & mods::Alt;
        const bool ctrl = m & mods::Ctrl;
        const std::string altPrefix = alt ? ESC : "";

        switch (ev.key)
        {
        case Key::Char:
        {
            if (ctrl)
            {
                int b = ctrlByte(ev.ch);
                if (b < 0)
                    return {};
                return altPrefix + std::string(1, static_cast<char>(b));
            }
            if (alt)
            {
                char32_t c = ev.ch;
                if (shift && c >= 'a' && c <= 'z')
                    c = c - 'a' + 'A';
                return std::string(ESC) + utf8Encode(c);
            }
            return {}; // plain text arrives via the UI's text-input event
        }
        case Key::Enter:
            if (shift || ctrl)
                return std::string(ESC) + "[13;" + std::to_string(modParam(m)) + "u";
            return altPrefix + (modes.newline ? "\r\n" : "\r");
        case Key::Tab:
            if (shift)
                return std::string(ESC) + "[Z";
            return altPrefix + "\t";
        case Key::Backspace:
            if (ctrl)
                return altPrefix + "\x08";
            return altPrefix + "\x7f";
        case Key::Escape:
            return altPrefix + ESC;
        case Key::Up:
            return cursorKey('A', m, modes.appCursorKeys);
        case Key::Down:
            return cursorKey('B', m, modes.appCursorKeys);
        case Key::Right:
            return cursorKey('C', m, modes.appCursorKeys);
        case Key::Left:
            return cursorKey('D', m, modes.appCursorKeys);
        case Key::Home:
            return cursorKey('H', m, modes.appCursorKeys);
        case Key::End:
            return cursorKey('F', m, modes.appCursorKeys);
        case Key::Insert:
            return tildeKey(2, m);
        case Key::Delete:
            return tildeKey(3, m);
        case Key::PageUp:
            return tildeKey(5, m);
        case Key::PageDown:
            return tildeKey(6, m);
        case Key::F1:
            return cursorKey('P', m, true);
        case Key::F2:
            return cursorKey('Q', m, true);
        case Key::F3:
            return cursorKey('R', m, true);
        case Key::F4:
            return cursorKey('S', m, true);
        case Key::F5:
            return tildeKey(15, m);
        case Key::F6:
            return tildeKey(17, m);
        case Key::F7:
            return tildeKey(18, m);
        case Key::F8:
            return tildeKey(19, m);
        case Key::F9:
            return tildeKey(20, m);
        case Key::F10:
            return tildeKey(21, m);
        case Key::F11:
            return tildeKey(23, m);
        case Key::F12:
            return tildeKey(24, m);
        default:
            return {};
        }
    }

    std::string encodeMouse(const MouseEvent &ev, const Modes &modes)
    {
        const MouseTracking t = modes.mouse;
        if (t == MouseTracking::None)
            return {};

        const bool isWheel = ev.action == MouseAction::WheelUp || ev.action == MouseAction::WheelDown ||
                             ev.action == MouseAction::WheelLeft || ev.action == MouseAction::WheelRight;

        // Filter by tracking level
        if (t == MouseTracking::X10 && ev.action != MouseAction::Press)
            return {};
        if (ev.action == MouseAction::Move)
        {
            if (t == MouseTracking::Normal)
                return {};
            if (t == MouseTracking::ButtonEvent && ev.button < 0)
                return {};
        }

        int cb;
        if (isWheel)
        {
            cb = ev.action == MouseAction::WheelUp     ? 64
                 : ev.action == MouseAction::WheelDown ? 65
                 : ev.action == MouseAction::WheelLeft ? 66
                                                       : 67;
        }
        else if (ev.action == MouseAction::Move)
        {
            cb = (ev.button >= 0 ? ev.button : 3) + 32;
        }
        else
        {
            cb = ev.button & 3;
        }

        const bool release = ev.action == MouseAction::Release;
        if (release && modes.mouseEncoding != MouseEncoding::Sgr)
            cb = 3; // legacy encodings cannot say which button was released

        if (t != MouseTracking::X10)
        {
            if (ev.modifiers & mods::Shift)
                cb += 4;
            if (ev.modifiers & mods::Alt)
                cb += 8;
            if (ev.modifiers & mods::Ctrl)
                cb += 16;
        }

        const int x = ev.col + 1;
        const int y = ev.row + 1;

        switch (modes.mouseEncoding)
        {
        case MouseEncoding::Sgr:
            return std::string(ESC) + "[<" + std::to_string(cb) + ";" + std::to_string(x) + ";" +
                   std::to_string(y) + (release ? "m" : "M");
        case MouseEncoding::Urxvt:
            return std::string(ESC) + "[" + std::to_string(cb + 32) + ";" + std::to_string(x) + ";" +
                   std::to_string(y) + "M";
        case MouseEncoding::Utf8:
            if (x > 2015 || y > 2015)
                return {};
            return std::string(ESC) + "[M" + static_cast<char>(32 + cb) + utf8Encode(static_cast<char32_t>(32 + x)) +
                   utf8Encode(static_cast<char32_t>(32 + y));
        default:
            if (x > 223 || y > 223)
                return {};
            return std::string(ESC) + "[M" + static_cast<char>(32 + cb) + static_cast<char>(32 + x) +
                   static_cast<char>(32 + y);
        }
    }

    std::string encodePaste(const std::string &text, const Modes &modes)
    {
        std::string body;
        body.reserve(text.size());
        for (size_t i = 0; i < text.size(); ++i)
        {
            char c = text[i];
            if (c == '\r')
            {
                body.push_back('\r');
                if (i + 1 < text.size() && text[i + 1] == '\n')
                    ++i;
                continue;
            }
            if (c == '\n')
            {
                body.push_back('\r');
                continue;
            }
            if (c == '\x1b' && modes.bracketedPaste)
                continue;
            body.push_back(c);
        }
        if (!modes.bracketedPaste)
            return body;
        return std::string(ESC) + "[200~" + body + ESC + "[201~";
    }

} // namespace xterm::term
