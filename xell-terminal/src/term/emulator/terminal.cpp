// =============================================================================
// term/emulator/terminal.cpp
// =============================================================================

#include "terminal.hpp"
#include "charwidth.hpp"
#include "../grid/reflow.hpp"
#include <algorithm>
#include <cstdlib>

namespace xterm::term
{

    namespace
    {
        std::string base64Decode(const std::string &in)
        {
            auto val = [](char c) -> int
            {
                if (c >= 'A' && c <= 'Z')
                    return c - 'A';
                if (c >= 'a' && c <= 'z')
                    return c - 'a' + 26;
                if (c >= '0' && c <= '9')
                    return c - '0' + 52;
                if (c == '+')
                    return 62;
                if (c == '/')
                    return 63;
                return -1;
            };
            std::string out;
            unsigned buf = 0;
            int bits = 0;
            for (char c : in)
            {
                int v = val(c);
                if (v < 0)
                    continue; // skip '=' padding and whitespace
                buf = ((buf << 6) | static_cast<unsigned>(v)) & 0xFFFFFFu;
                bits += 6;
                if (bits >= 8)
                {
                    bits -= 8;
                    out.push_back(static_cast<char>((buf >> bits) & 0xFF));
                }
            }
            return out;
        }

        // DEC Special Graphics (line drawing), for 0x5F..0x7E
        constexpr char32_t kDecSpecial[] = {
            0x00A0, // _  (blank)
            0x25C6, // `  diamond
            0x2592, // a  checkerboard
            0x2409, // b  HT
            0x240C, // c  FF
            0x240D, // d  CR
            0x240A, // e  LF
            0x00B0, // f  degree
            0x00B1, // g  plus/minus
            0x2424, // h  NL
            0x240B, // i  VT
            0x2518, // j  ┘
            0x2510, // k  ┐
            0x250C, // l  ┌
            0x2514, // m  └
            0x253C, // n  ┼
            0x23BA, // o  scan line 1
            0x23BB, // p  scan line 3
            0x2500, // q  ─
            0x23BC, // r  scan line 7
            0x23BD, // s  scan line 9
            0x251C, // t  ├
            0x2524, // u  ┤
            0x2534, // v  ┴
            0x252C, // w  ┬
            0x2502, // x  │
            0x2264, // y  ≤
            0x2265, // z  ≥
            0x03C0, // {  pi
            0x2260, // |  ≠
            0x00A3, // }  pound
            0x00B7, // ~  middle dot
        };
    } // namespace

    // ======================================================================
    // Construction / configuration
    // ======================================================================

    Terminal::Terminal(int rows, int cols, TerminalOptions opts)
        : opts_(opts),
          parser_(static_cast<VtHandler &>(*this)),
          primary_(rows, cols),
          alt_(rows, cols),
          history_(opts.scrollbackLines)
    {
    }

    void Terminal::setOptions(const TerminalOptions &o)
    {
        opts_ = o;
        history_.setCapacity(o.scrollbackLines);
    }

    void Terminal::resize(int rows, int cols)
    {
        rows = std::max(1, rows);
        cols = std::max(1, cols);
        if (rows == primary_.rows() && cols == primary_.cols())
            return;
        reflowResize(primary_, history_, rows, cols);
        alt_.resizeSimple(rows, cols);
        listener_->onHistoryReset();
    }

    void Terminal::fullReset()
    {
        parser_.reset();
        modes_ = Modes{};
        pen_ = CellStyle{};
        for (auto &g : g_)
            g = Charset::Ascii;
        gl_ = 0;
        savedPrimary_ = SavedCursor{};
        savedAlt_ = SavedCursor{};
        primary_.fillAll(Cell{});
        primary_.cursor = Cursor{};
        primary_.resetMargins();
        primary_.resetTabStops();
        alt_.fillAll(Cell{});
        alt_.cursor = Cursor{};
        alt_.resetMargins();
        alt_.resetTabStops();
        palette_.resetAll();
        lastPrinted_ = 0;
        if (!opts_.preserveScrollbackOnClear)
        {
            history_.clear();
            listener_->onHistoryReset();
        }
    }

    void Terminal::softReset()
    {
        modes_.insert = false;
        modes_.origin = false;
        modes_.autowrap = true;
        modes_.cursorVisible = true;
        modes_.appCursorKeys = false;
        modes_.appKeypad = false;
        pen_ = CellStyle{};
        for (auto &g : g_)
            g = Charset::Ascii;
        gl_ = 0;
        scr().resetMargins();
        SavedCursor &sc = modes_.altScreen ? savedAlt_ : savedPrimary_;
        sc = SavedCursor{};
    }

    std::string Terminal::focusReport(bool focused) const
    {
        if (!modes_.focusEvents)
            return {};
        return focused ? "\x1b[I" : "\x1b[O";
    }

    // ======================================================================
    // Cursor + line primitives
    // ======================================================================

    Scrollback *Terminal::historySink()
    {
        // Only the primary screen, scrolling from its very top, feeds history.
        if (modes_.altScreen || primary_.marginTop() != 0)
            return nullptr;
        return &history_;
    }

    void Terminal::lineFeed()
    {
        Screen &s = scr();
        s.cursor.pendingWrap = false;
        if (s.cursor.row == s.marginBottom())
            s.scrollUp(s.marginTop(), s.marginBottom(), 1, pen_, historySink());
        else if (s.cursor.row < s.rows() - 1)
            ++s.cursor.row;
    }

    void Terminal::reverseIndex()
    {
        Screen &s = scr();
        s.cursor.pendingWrap = false;
        if (s.cursor.row == s.marginTop())
            s.scrollDown(s.marginTop(), s.marginBottom(), 1, pen_);
        else if (s.cursor.row > 0)
            --s.cursor.row;
    }

    void Terminal::carriageReturn()
    {
        Screen &s = scr();
        s.cursor.col = 0;
        s.cursor.pendingWrap = false;
    }

    void Terminal::moveTo(int row, int col)
    {
        Screen &s = scr();
        if (modes_.origin)
        {
            row += s.marginTop();
            row = std::clamp(row, s.marginTop(), s.marginBottom());
        }
        s.cursor.row = std::clamp(row, 0, s.rows() - 1);
        s.cursor.col = std::clamp(col, 0, s.cols() - 1);
        s.cursor.pendingWrap = false;
    }

    void Terminal::moveRel(int drow, int dcol)
    {
        Screen &s = scr();
        int row = s.cursor.row;
        if (drow < 0)
        {
            int limit = (row >= s.marginTop()) ? s.marginTop() : 0;
            row = std::max(limit, row + drow);
        }
        else if (drow > 0)
        {
            int limit = (row <= s.marginBottom()) ? s.marginBottom() : s.rows() - 1;
            row = std::min(limit, row + drow);
        }
        s.cursor.row = row;
        s.cursor.col = std::clamp(s.cursor.col + dcol, 0, s.cols() - 1);
        s.cursor.pendingWrap = false;
    }

    void Terminal::saveCursor()
    {
        SavedCursor &sc = modes_.altScreen ? savedAlt_ : savedPrimary_;
        sc.cursor = scr().cursor;
        sc.pen = pen_;
        sc.origin = modes_.origin;
        sc.autowrap = modes_.autowrap;
        for (int i = 0; i < 4; ++i)
            sc.g[i] = g_[i];
        sc.gl = gl_;
        sc.valid = true;
    }

    void Terminal::restoreCursor()
    {
        SavedCursor &sc = modes_.altScreen ? savedAlt_ : savedPrimary_;
        Screen &s = scr();
        if (!sc.valid)
        {
            s.cursor = Cursor{};
            modes_.origin = false;
            pen_ = CellStyle{};
            return;
        }
        s.cursor = sc.cursor;
        s.clampCursor();
        pen_ = sc.pen;
        modes_.origin = sc.origin;
        modes_.autowrap = sc.autowrap;
        for (int i = 0; i < 4; ++i)
            g_[i] = sc.g[i];
        gl_ = sc.gl;
    }

    void Terminal::switchScreen(bool toAlt)
    {
        if (modes_.altScreen == toAlt)
            return;
        Cursor c = scr().cursor;
        modes_.altScreen = toAlt;
        scr().cursor = c; // the cursor position is shared between buffers
        scr().clampCursor();
    }

    char32_t Terminal::translateCharset(char32_t cp) const
    {
        Charset cs = g_[gl_];
        if (cs == Charset::DecSpecial && cp >= 0x5F && cp <= 0x7E)
            return kDecSpecial[cp - 0x5F];
        if (cs == Charset::Uk && cp == '#')
            return 0x00A3;
        return cp;
    }

    // ======================================================================
    // VtHandler: print / execute
    // ======================================================================

    void Terminal::print(char32_t cp)
    {
        if (cp < 0x80)
            cp = translateCharset(cp);

        int w = charWidth(cp);
        if (w == 0)
            return; // combining marks are not stored (single code point per cell)

        Screen &s = scr();
        const int cols = s.cols();
        lastPrinted_ = cp;

        if (s.cursor.pendingWrap && modes_.autowrap)
        {
            s.line(s.cursor.row).wrapped = true;
            carriageReturn();
            lineFeed();
        }

        if (w == 2 && s.cursor.col == cols - 1)
        {
            if (cols < 2)
                return;
            if (modes_.autowrap)
            {
                s.eraseCells(s.cursor.row, cols - 1, cols, pen_);
                s.line(s.cursor.row).wrapped = true;
                carriageReturn();
                lineFeed();
            }
            else
            {
                s.cursor.col = cols - 2;
            }
        }

        const int row = s.cursor.row;
        const int col = s.cursor.col;

        if (modes_.insert)
            s.insertCells(row, col, w, pen_);

        s.breakWideAt(row, col, pen_);
        if (col + w < cols)
            s.breakWideAt(row, col + w, pen_);

        Cell &c = s.cell(row, col);
        c.ch = cp;
        c.style = pen_;
        c.width = static_cast<uint8_t>(w);
        if (w == 2)
        {
            Cell &sp = s.cell(row, col + 1);
            sp.ch = U' ';
            sp.style = pen_;
            sp.width = 0;
        }

        if (col + w >= cols)
        {
            s.cursor.col = cols - 1;
            s.cursor.pendingWrap = modes_.autowrap;
        }
        else
        {
            s.cursor.col = col + w;
            s.cursor.pendingWrap = false;
        }
    }

    void Terminal::execute(uint8_t c)
    {
        Screen &s = scr();
        switch (c)
        {
        case 0x07: // BEL
            listener_->onBell();
            break;
        case 0x08: // BS
            if (s.cursor.col > 0)
                --s.cursor.col;
            s.cursor.pendingWrap = false;
            break;
        case 0x09: // HT
            s.cursor.col = s.nextTabStop(s.cursor.col);
            s.cursor.pendingWrap = false;
            break;
        case 0x0A: // LF
        case 0x0B: // VT
        case 0x0C: // FF
            lineFeed();
            if (modes_.newline)
                carriageReturn();
            break;
        case 0x0D: // CR
            carriageReturn();
            break;
        case 0x0E: // SO → G1
            gl_ = 1;
            break;
        case 0x0F: // SI → G0
            gl_ = 0;
            break;
        default:
            break; // NUL, ENQ, etc. ignored
        }
    }

    // ======================================================================
    // VtHandler: ESC sequences
    // ======================================================================

    void Terminal::escDispatch(const std::string &im, char f)
    {
        Screen &s = scr();
        if (im.empty())
        {
            switch (f)
            {
            case '7':
                saveCursor();
                break;
            case '8':
                restoreCursor();
                break;
            case 'D': // IND
                lineFeed();
                break;
            case 'E': // NEL
                carriageReturn();
                lineFeed();
                break;
            case 'H': // HTS
                s.setTabStop(s.cursor.col);
                break;
            case 'M': // RI
                reverseIndex();
                break;
            case 'c': // RIS
                fullReset();
                break;
            case '=':
                modes_.appKeypad = true;
                break;
            case '>':
                modes_.appKeypad = false;
                break;
            case 'Z': // DECID
                reply("\x1b[?62;22c");
                break;
            default:
                break;
            }
            return;
        }

        if (im == "#" && f == '8') // DECALN
        {
            Cell e;
            e.ch = U'E';
            s.fillAll(e);
            s.resetMargins();
            s.cursor = Cursor{};
            return;
        }

        if (im.size() == 1 && (im[0] == '(' || im[0] == ')' || im[0] == '*' || im[0] == '+'))
        {
            int idx = im[0] == '(' ? 0 : im[0] == ')' ? 1 : im[0] == '*' ? 2 : 3;
            Charset cs = Charset::Ascii;
            if (f == '0')
                cs = Charset::DecSpecial;
            else if (f == 'A')
                cs = Charset::Uk;
            g_[idx] = cs;
        }
        // ESC % G / ESC % @ (UTF-8 select) and others: nothing to do.
    }

    // ======================================================================
    // VtHandler: CSI
    // ======================================================================

    void Terminal::csiDispatch(const CsiSequence &q)
    {
        Screen &s = scr();
        const CsiParams &p = q.params;
        const char pre = q.prefix;
        const std::string &im = q.intermediates;

        // ---- Sequences with intermediates ----
        if (!im.empty())
        {
            if (im == " " && q.final == 'q' && pre == 0) // DECSCUSR
            {
                int v = p.get(0, 0);
                modes_.cursorBlink = (v == 0 || v % 2 == 1);
                modes_.cursorShape = (v <= 2) ? CursorShape::Block
                                   : (v <= 4) ? CursorShape::Underline
                                              : CursorShape::Bar;
            }
            else if (im == "!" && q.final == 'p') // DECSTR
            {
                softReset();
            }
            else if (im == "$" && q.final == 'p') // DECRQM
            {
                int m = p.get(0, 0);
                if (pre == '?')
                    reply("\x1b[?" + std::to_string(m) + ";" + std::to_string(privateModeState(m)) + "$y");
                else
                {
                    int st = (m == 4) ? (modes_.insert ? 1 : 2) : (m == 20) ? (modes_.newline ? 1 : 2) : 0;
                    reply("\x1b[" + std::to_string(m) + ";" + std::to_string(st) + "$y");
                }
            }
            return;
        }

        // ---- Private-prefixed sequences ----
        if (pre == '?')
        {
            switch (q.final)
            {
            case 'h':
            case 'l':
                for (int i = 0; i < p.count(); ++i)
                    setPrivateMode(p.get(i, 0), q.final == 'h');
                return;
            case 'J': // DECSED — no protected cells, same as ED
            case 'K': // DECSEL
                break;  // fall through to the plain handlers below
            case 'n':   // DECDSR
                if (p.get(0, 0) == 6)
                {
                    int row = s.cursor.row - (modes_.origin ? s.marginTop() : 0) + 1;
                    reply("\x1b[?" + std::to_string(row) + ";" + std::to_string(s.cursor.col + 1) + ";1R");
                }
                return;
            default:
                return; // ?u (kitty query), ?r/?s (save/restore modes), ...
            }
        }
        else if (pre == '>')
        {
            if (q.final == 'c') // DA2: VT220, firmware 10
                reply("\x1b[>1;10;0c");
            return; // >m XTMODKEYS, >u kitty push, ...
        }
        else if (pre != 0)
        {
            return; // '<' / '=' variants unsupported
        }

        const int rows = s.rows();
        const int cols = s.cols();
        Cursor &cur = s.cursor;

        switch (q.final)
        {
        case '@': // ICH
            s.insertCells(cur.row, cur.col, p.getNonZero(0, 1), pen_);
            cur.pendingWrap = false;
            break;
        case 'A': // CUU
            moveRel(-p.getNonZero(0, 1), 0);
            break;
        case 'B': // CUD
        case 'e': // VPR
            moveRel(p.getNonZero(0, 1), 0);
            break;
        case 'C': // CUF
        case 'a': // HPR
            moveRel(0, p.getNonZero(0, 1));
            break;
        case 'D': // CUB
            moveRel(0, -p.getNonZero(0, 1));
            break;
        case 'E': // CNL
            moveRel(p.getNonZero(0, 1), 0);
            cur.col = 0;
            break;
        case 'F': // CPL
            moveRel(-p.getNonZero(0, 1), 0);
            cur.col = 0;
            break;
        case 'G': // CHA
        case '`': // HPA
            cur.col = std::clamp(p.getNonZero(0, 1) - 1, 0, cols - 1);
            cur.pendingWrap = false;
            break;
        case 'H': // CUP
        case 'f': // HVP
            moveTo(p.getNonZero(0, 1) - 1, p.getNonZero(1, 1) - 1);
            break;
        case 'I': // CHT
            for (int i = 0, n = p.getNonZero(0, 1); i < n; ++i)
                cur.col = s.nextTabStop(cur.col);
            cur.pendingWrap = false;
            break;
        case 'J': // ED
            switch (p.get(0, 0))
            {
            case 0:
                s.eraseCells(cur.row, cur.col, cols, pen_);
                s.eraseRows(cur.row + 1, rows, pen_);
                break;
            case 1:
                s.eraseRows(0, cur.row, pen_);
                s.eraseCells(cur.row, 0, cur.col + 1, pen_);
                break;
            case 2:
                s.eraseRows(0, rows, pen_);
                break;
            case 3:
                if (!opts_.preserveScrollbackOnClear && !modes_.altScreen)
                {
                    history_.clear();
                    listener_->onHistoryReset();
                }
                break;
            }
            cur.pendingWrap = false;
            break;
        case 'K': // EL
            switch (p.get(0, 0))
            {
            case 0:
                s.eraseCells(cur.row, cur.col, cols, pen_);
                break;
            case 1:
                s.eraseCells(cur.row, 0, cur.col + 1, pen_);
                break;
            case 2:
                s.eraseCells(cur.row, 0, cols, pen_);
                break;
            }
            cur.pendingWrap = false;
            break;
        case 'L': // IL
            if (cur.row >= s.marginTop() && cur.row <= s.marginBottom())
            {
                s.scrollDown(cur.row, s.marginBottom(), p.getNonZero(0, 1), pen_);
                cur.col = 0;
                cur.pendingWrap = false;
            }
            break;
        case 'M': // DL
            if (cur.row >= s.marginTop() && cur.row <= s.marginBottom())
            {
                s.scrollUp(cur.row, s.marginBottom(), p.getNonZero(0, 1), pen_, nullptr);
                cur.col = 0;
                cur.pendingWrap = false;
            }
            break;
        case 'P': // DCH
            s.deleteCells(cur.row, cur.col, p.getNonZero(0, 1), pen_);
            cur.pendingWrap = false;
            break;
        case 'S': // SU
            s.scrollUp(s.marginTop(), s.marginBottom(), p.getNonZero(0, 1), pen_, historySink());
            break;
        case 'T': // SD (5-param form is mouse highlight tracking — ignore)
            if (p.count() <= 1)
                s.scrollDown(s.marginTop(), s.marginBottom(), p.getNonZero(0, 1), pen_);
            break;
        case 'X': // ECH
            s.eraseCells(cur.row, cur.col, cur.col + p.getNonZero(0, 1), pen_);
            cur.pendingWrap = false;
            break;
        case 'Z': // CBT
            for (int i = 0, n = p.getNonZero(0, 1); i < n; ++i)
                cur.col = s.prevTabStop(cur.col);
            cur.pendingWrap = false;
            break;
        case 'b': // REP
            if (lastPrinted_)
            {
                int n = std::min(p.getNonZero(0, 1), 65535);
                for (int i = 0; i < n; ++i)
                    print(lastPrinted_);
            }
            break;
        case 'c': // DA1: VT220 with ANSI color
            if (p.get(0, 0) == 0)
                reply("\x1b[?62;22c");
            break;
        case 'd': // VPA
            moveTo(p.getNonZero(0, 1) - 1, cur.col);
            break;
        case 'g': // TBC
            if (p.get(0, 0) == 0)
                s.clearTabStop(cur.col);
            else if (p.get(0, 0) == 3)
                s.clearAllTabStops();
            break;
        case 'h':
        case 'l':
            for (int i = 0; i < p.count(); ++i)
                setAnsiMode(p.get(i, 0), q.final == 'h');
            break;
        case 'm':
            sgr(p);
            break;
        case 'n': // DSR
            if (p.get(0, 0) == 5)
                reply("\x1b[0n");
            else if (p.get(0, 0) == 6)
            {
                int row = cur.row - (modes_.origin ? s.marginTop() : 0) + 1;
                reply("\x1b[" + std::to_string(row) + ";" + std::to_string(cur.col + 1) + "R");
            }
            break;
        case 'r': // DECSTBM
            s.setMargins(p.getNonZero(0, 1) - 1, p.getNonZero(1, rows) - 1);
            moveTo(0, 0);
            break;
        case 's': // SCOSC
            saveCursor();
            break;
        case 'u': // SCORC
            restoreCursor();
            break;
        case 't': // XTWINOPS — only the harmless size report
            if (p.get(0, 0) == 18)
                reply("\x1b[8;" + std::to_string(rows) + ";" + std::to_string(cols) + "t");
            break;
        default:
            break;
        }
    }

    // ---------------------------------------------------------------- modes

    void Terminal::setAnsiMode(int mode, bool on)
    {
        if (mode == 4)
            modes_.insert = on;
        else if (mode == 20)
            modes_.newline = on;
    }

    void Terminal::setPrivateMode(int mode, bool on)
    {
        Screen &s = scr();
        switch (mode)
        {
        case 1:
            modes_.appCursorKeys = on;
            break;
        case 5:
            modes_.reverseVideo = on;
            break;
        case 6:
            modes_.origin = on;
            moveTo(0, 0);
            break;
        case 7:
            modes_.autowrap = on;
            if (!on)
                s.cursor.pendingWrap = false;
            break;
        case 9:
            modes_.mouse = on ? MouseTracking::X10 : MouseTracking::None;
            break;
        case 12:
            modes_.cursorBlink = on;
            break;
        case 25:
            modes_.cursorVisible = on;
            break;
        case 66:
            modes_.appKeypad = on;
            break;
        case 1000:
            modes_.mouse = on ? MouseTracking::Normal : MouseTracking::None;
            break;
        case 1002:
            modes_.mouse = on ? MouseTracking::ButtonEvent : MouseTracking::None;
            break;
        case 1003:
            modes_.mouse = on ? MouseTracking::AnyEvent : MouseTracking::None;
            break;
        case 1004:
            modes_.focusEvents = on;
            break;
        case 1005:
            modes_.mouseEncoding = on ? MouseEncoding::Utf8 : MouseEncoding::Default;
            break;
        case 1006:
            modes_.mouseEncoding = on ? MouseEncoding::Sgr : MouseEncoding::Default;
            break;
        case 1015:
            modes_.mouseEncoding = on ? MouseEncoding::Urxvt : MouseEncoding::Default;
            break;
        case 1007:
            modes_.alternateScroll = on;
            break;
        case 47:
            switchScreen(on);
            break;
        case 1047:
            if (on)
                switchScreen(true);
            else if (modes_.altScreen)
            {
                alt_.eraseRows(0, alt_.rows(), CellStyle{});
                switchScreen(false);
            }
            break;
        case 1048:
            if (on)
                saveCursor();
            else
                restoreCursor();
            break;
        case 1049:
            if (on && !modes_.altScreen)
            {
                saveCursor();
                switchScreen(true);
                alt_.eraseRows(0, alt_.rows(), CellStyle{});
                alt_.resetMargins();
            }
            else if (!on && modes_.altScreen)
            {
                switchScreen(false);
                restoreCursor();
            }
            break;
        case 2004:
            modes_.bracketedPaste = on;
            break;
        case 2026:
            modes_.synchronizedOutput = on;
            break;
        default:
            break;
        }
    }

    int Terminal::privateModeState(int mode) const
    {
        auto st = [](bool b) { return b ? 1 : 2; };
        switch (mode)
        {
        case 1: return st(modes_.appCursorKeys);
        case 5: return st(modes_.reverseVideo);
        case 6: return st(modes_.origin);
        case 7: return st(modes_.autowrap);
        case 9: return st(modes_.mouse == MouseTracking::X10);
        case 12: return st(modes_.cursorBlink);
        case 25: return st(modes_.cursorVisible);
        case 47:
        case 1047:
        case 1049: return st(modes_.altScreen);
        case 66: return st(modes_.appKeypad);
        case 1000: return st(modes_.mouse == MouseTracking::Normal);
        case 1002: return st(modes_.mouse == MouseTracking::ButtonEvent);
        case 1003: return st(modes_.mouse == MouseTracking::AnyEvent);
        case 1004: return st(modes_.focusEvents);
        case 1005: return st(modes_.mouseEncoding == MouseEncoding::Utf8);
        case 1006: return st(modes_.mouseEncoding == MouseEncoding::Sgr);
        case 1007: return st(modes_.alternateScroll);
        case 1015: return st(modes_.mouseEncoding == MouseEncoding::Urxvt);
        case 1048: return 2;
        case 2004: return st(modes_.bracketedPaste);
        case 2026: return st(modes_.synchronizedOutput);
        default: return 0;
        }
    }

    // ------------------------------------------------------------------ SGR

    void Terminal::sgr(const CsiParams &p)
    {
        if (p.count() == 0)
        {
            uint32_t link = pen_.link;
            pen_ = CellStyle{};
            pen_.link = link; // SGR 0 does not end a hyperlink
            return;
        }

        // Parse an extended color starting at param i. Supports both
        // "38;5;n" / "38;2;r;g;b" and "38:5:n" / "38:2:[cs]:r:g:b".
        auto extColor = [&](int &i, TermColor &out) -> bool
        {
            if (p.hasSub(i))
            {
                const auto &v = p.sub(i);
                if (v.size() >= 3 && v[1] == 5)
                {
                    out = TermColor::indexed(static_cast<uint8_t>(std::clamp(v[2], 0, 255)));
                    return true;
                }
                if (v.size() >= 5 && v[1] == 2)
                {
                    size_t o = v.size() >= 6 ? 3 : 2; // optional colorspace id
                    auto c = [&](size_t k) { return static_cast<uint8_t>(std::clamp(v[k] < 0 ? 0 : v[k], 0, 255)); };
                    out = TermColor::rgb(c(o), c(o + 1), c(o + 2));
                    return true;
                }
                return false;
            }
            int kind = p.get(i + 1, -1);
            if (kind == 5 && i + 2 < p.count())
            {
                out = TermColor::indexed(static_cast<uint8_t>(std::clamp(p.get(i + 2, 0), 0, 255)));
                i += 2;
                return true;
            }
            if (kind == 2 && i + 4 < p.count())
            {
                out = TermColor::rgb(static_cast<uint8_t>(std::clamp(p.get(i + 2, 0), 0, 255)),
                                     static_cast<uint8_t>(std::clamp(p.get(i + 3, 0), 0, 255)),
                                     static_cast<uint8_t>(std::clamp(p.get(i + 4, 0), 0, 255)));
                i += 4;
                return true;
            }
            return false;
        };

        for (int i = 0; i < p.count(); ++i)
        {
            const int code = p.get(i, 0);
            switch (code)
            {
            case 0:
            {
                uint32_t link = pen_.link;
                pen_ = CellStyle{};
                pen_.link = link;
                break;
            }
            case 1: pen_.set(attr::Bold, true); break;
            case 2: pen_.set(attr::Dim, true); break;
            case 3: pen_.set(attr::Italic, true); break;
            case 4:
            {
                int style = p.hasSub(i) ? p.sub(i)[1] : 1;
                pen_.set(attr::Underline, style != 0 && style != 2);
                pen_.set(attr::DoubleUnderline, style == 2);
                break;
            }
            case 5:
            case 6: pen_.set(attr::Blink, true); break;
            case 7: pen_.set(attr::Inverse, true); break;
            case 8: pen_.set(attr::Hidden, true); break;
            case 9: pen_.set(attr::Strike, true); break;
            case 21: pen_.set(attr::DoubleUnderline, true); break;
            case 22:
                pen_.set(attr::Bold, false);
                pen_.set(attr::Dim, false);
                break;
            case 23: pen_.set(attr::Italic, false); break;
            case 24:
                pen_.set(attr::Underline, false);
                pen_.set(attr::DoubleUnderline, false);
                break;
            case 25: pen_.set(attr::Blink, false); break;
            case 27: pen_.set(attr::Inverse, false); break;
            case 28: pen_.set(attr::Hidden, false); break;
            case 29: pen_.set(attr::Strike, false); break;
            case 53: pen_.set(attr::Overline, true); break;
            case 55: pen_.set(attr::Overline, false); break;
            case 38:
            {
                TermColor c;
                if (extColor(i, c))
                    pen_.fg = c;
                break;
            }
            case 48:
            {
                TermColor c;
                if (extColor(i, c))
                    pen_.bg = c;
                break;
            }
            case 58: // underline color: parse and discard
            {
                TermColor c;
                extColor(i, c);
                break;
            }
            case 39: pen_.fg = TermColor::def(); break;
            case 49: pen_.bg = TermColor::def(); break;
            default:
                if (code >= 30 && code <= 37)
                    pen_.fg = TermColor::indexed(static_cast<uint8_t>(code - 30));
                else if (code >= 40 && code <= 47)
                    pen_.bg = TermColor::indexed(static_cast<uint8_t>(code - 40));
                else if (code >= 90 && code <= 97)
                    pen_.fg = TermColor::indexed(static_cast<uint8_t>(code - 90 + 8));
                else if (code >= 100 && code <= 107)
                    pen_.bg = TermColor::indexed(static_cast<uint8_t>(code - 100 + 8));
                break;
            }
        }
    }

    // ======================================================================
    // VtHandler: OSC / DCS
    // ======================================================================

    void Terminal::oscDispatch(const std::string &payload)
    {
        size_t semi = payload.find(';');
        std::string numStr = payload.substr(0, semi);
        std::string rest = (semi == std::string::npos) ? std::string() : payload.substr(semi + 1);
        if (numStr.empty() || numStr.find_first_not_of("0123456789") != std::string::npos)
            return;
        const int num = std::atoi(numStr.c_str());
        const std::string ST = "\x1b\\";

        switch (num)
        {
        case 0:
        case 2:
            title_ = rest;
            listener_->onTitle(title_);
            break;
        case 4: // palette: idx;spec[;idx;spec...]
        {
            size_t pos = 0;
            while (pos < rest.size())
            {
                size_t a = rest.find(';', pos);
                if (a == std::string::npos)
                    break;
                size_t b = rest.find(';', a + 1);
                int idx = std::atoi(rest.substr(pos, a - pos).c_str());
                std::string spec = rest.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1);
                if (idx >= 0 && idx <= 255)
                {
                    if (spec == "?")
                        reply("\x1b]4;" + std::to_string(idx) + ";" + Palette::formatColorSpec(palette_.indexed(idx)) + ST);
                    else
                    {
                        Rgb c;
                        if (Palette::parseColorSpec(spec, c))
                            palette_.setIndexed(idx, c);
                    }
                }
                if (b == std::string::npos)
                    break;
                pos = b + 1;
            }
            break;
        }
        case 7:
            listener_->onWorkingDirectory(rest);
            break;
        case 8: // hyperlink: params;uri
        {
            size_t s2 = rest.find(';');
            if (s2 == std::string::npos)
                break;
            std::string params = rest.substr(0, s2);
            std::string uri = rest.substr(s2 + 1);
            if (uri.empty())
            {
                pen_.link = 0;
                break;
            }
            std::string idParam;
            size_t idp = params.find("id=");
            if (idp != std::string::npos)
                idParam = params.substr(idp + 3, params.find(':', idp) - (idp + 3));
            pen_.link = links_.intern(uri, idParam);
            break;
        }
        case 9: // iTerm2-style notification
            if (!rest.empty() && rest.find_first_not_of("0123456789;") != std::string::npos)
                listener_->onNotification("", rest);
            break;
        case 10:
        case 11:
        case 12:
        {
            // May chain: "10;?;?" queries fg then bg.
            int which = num;
            size_t pos = 0;
            while (which <= 12)
            {
                size_t e = rest.find(';', pos);
                std::string spec = rest.substr(pos, e == std::string::npos ? std::string::npos : e - pos);
                Rgb cur = which == 10 ? palette_.foreground() : which == 11 ? palette_.background() : palette_.cursor();
                if (spec == "?")
                    reply("\x1b]" + std::to_string(which) + ";" + Palette::formatColorSpec(cur) + ST);
                else
                {
                    Rgb c;
                    if (Palette::parseColorSpec(spec, c))
                    {
                        if (which == 10)
                            palette_.setForeground(c);
                        else if (which == 11)
                            palette_.setBackground(c);
                        else
                            palette_.setCursor(c);
                    }
                }
                if (e == std::string::npos)
                    break;
                pos = e + 1;
                ++which;
            }
            break;
        }
        case 52:
        {
            if (!opts_.allowClipboardWrite)
                break;
            size_t s2 = rest.find(';');
            if (s2 == std::string::npos)
                break;
            std::string target = rest.substr(0, s2);
            std::string data = rest.substr(s2 + 1);
            if (data == "?")
                break; // reading the clipboard is never allowed
            listener_->onClipboardWrite(target.empty() ? "c" : target, base64Decode(data));
            break;
        }
        case 104:
            if (rest.empty())
            {
                for (int i = 0; i < 256; ++i)
                    palette_.resetIndex(i);
            }
            else
            {
                size_t pos = 0;
                while (pos <= rest.size())
                {
                    size_t e = rest.find(';', pos);
                    palette_.resetIndex(std::atoi(rest.substr(pos, e - pos).c_str()));
                    if (e == std::string::npos)
                        break;
                    pos = e + 1;
                }
            }
            break;
        case 110:
        case 111:
        case 112:
        {
            Palette fresh = palette_;
            fresh.resetAll(); // restores theme defaults for fg/bg/cursor
            if (num == 110)
                palette_.setForeground(fresh.foreground());
            else if (num == 111)
                palette_.setBackground(fresh.background());
            else
                palette_.setCursor(fresh.cursor());
            break;
        }
        case 133:
            if (!rest.empty())
                listener_->onPromptMark(rest[0], rest.size() > 2 ? rest.substr(2) : std::string());
            break;
        case 7700: // host command (xell-terminal private namespace)
            listener_->onHostCommand(rest);
            break;
        case 777: // notify;title;body
            if (rest.rfind("notify;", 0) == 0)
            {
                std::string tb = rest.substr(7);
                size_t s2 = tb.find(';');
                listener_->onNotification(tb.substr(0, s2), s2 == std::string::npos ? "" : tb.substr(s2 + 1));
            }
            break;
        default:
            break;
        }
    }

    void Terminal::dcsDispatch(const CsiSequence &header, const std::string &data)
    {
        // DECRQSS: ESC P $ q <setting> ST — answer "not supported" for anything
        // except the few settings programs commonly probe.
        if (header.intermediates == "$" && header.final == 'q')
        {
            const std::string ST = "\x1b\\";
            if (data == "m")
                reply("\x1bP1$r0m" + ST);
            else if (data == "r")
            {
                const Screen &s = screen();
                reply("\x1bP1$r" + std::to_string(s.marginTop() + 1) + ";" +
                      std::to_string(s.marginBottom() + 1) + "r" + ST);
            }
            else if (data == " q")
            {
                int v = modes_.cursorShape == CursorShape::Block ? 1 : modes_.cursorShape == CursorShape::Underline ? 3 : 5;
                if (!modes_.cursorBlink)
                    ++v;
                reply("\x1bP1$r" + std::to_string(v) + " q" + ST);
            }
            else
                reply("\x1bP0$r" + ST);
        }
        // XTGETTCAP (DCS + q) and sixel are not supported: no reply means
        // "unknown" to well-behaved programs.
    }

} // namespace xterm::term
