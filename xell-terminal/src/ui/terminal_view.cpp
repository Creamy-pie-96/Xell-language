// =============================================================================
// ui/terminal_view.cpp
// =============================================================================

#include "terminal_view.hpp"
#include "../settings/terminal_settings.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>

namespace xterm
{

    TerminalView::TerminalView(int rows, int cols)
        : session_(std::make_unique<term::TerminalSession>(std::max(1, rows), std::max(1, cols),
                                                           TerminalSettings::instance().engineOptions())),
          rows_(std::max(1, rows)), cols_(std::max(1, cols))
    {
    }

    TerminalView::~TerminalView() { session_->stop(); }

    // ================================================================ lifecycle

    bool TerminalView::start()
    {
        return start(TerminalSettings::instance().defaultProfile());
    }

    bool TerminalView::start(const term::Profile &profile)
    {
        exited_ = false;
        session_->setOptions(TerminalSettings::instance().engineOptions());
        return session_->start(profile);
    }

    void TerminalView::stop() { session_->stop(); }

    std::string TerminalView::foregroundProcessName() const
    {
        std::string n = session_->foregroundProcessName();
        if (!n.empty())
            return n;
        const auto &p = session_->profile();
        if (!p.spawn.program.empty())
            return std::filesystem::path(p.spawn.program).stem().string();
        return p.name;
    }

    void TerminalView::resize(int rows, int cols)
    {
        rows_ = std::max(1, rows);
        cols_ = std::max(1, cols);
        session_->resize(rows_, cols_);
    }

    // ================================================================= keyboard

    InputAction TerminalView::handleKeyDown(const SDL_KeyboardEvent &key)
    {
        TerminalKeyResult r = translateTerminalKey(key, session_->hasSelection());
        switch (r.action)
        {
        case InputAction::COPY:
            copySelection();
            break;
        case InputAction::PASTE:
            pasteClipboard();
            break;
        case InputAction::SELECT_ALL:
            session_->selectAll();
            break;
        case InputAction::SCROLL_PAGE_UP:
            session_->scrollPages(1);
            break;
        case InputAction::SCROLL_PAGE_DOWN:
            session_->scrollPages(-1);
            break;
        case InputAction::SCROLL_TOP:
            session_->scrollToTop();
            break;
        case InputAction::SCROLL_BOTTOM:
            session_->scrollToBottom();
            break;
        case InputAction::SEND_TO_PTY:
            if (!session_->sendKey(r.key))
                return InputAction::NONE;
            break;
        default:
            break; // zoom + NONE: the host decides
        }
        return r.action;
    }

    void TerminalView::handleTextInput(const std::string &utf8)
    {
        if (terminalTextSuppressed(SDL_GetModState()))
            return; // already sent as a Ctrl/Alt combination by handleKeyDown
        session_->sendText(utf8);
    }

    void TerminalView::pasteClipboard()
    {
        if (!SDL_HasClipboardText())
            return;
        if (char *clip = SDL_GetClipboardText())
        {
            if (clip[0])
                session_->sendPaste(clip);
            SDL_free(clip);
        }
    }

    bool TerminalView::copySelection()
    {
        std::string text = session_->selectedText();
        if (text.empty())
            return false;
        SDL_SetClipboardText(text.c_str());
        return true;
    }

    // ==================================================================== mouse

    namespace
    {
        int sdlButtonToTerm(Uint8 b)
        {
            switch (b)
            {
            case SDL_BUTTON_LEFT: return 0;
            case SDL_BUTTON_MIDDLE: return 1;
            case SDL_BUTTON_RIGHT: return 2;
            default: return -1;
            }
        }
    } // namespace

    bool TerminalView::mouseDown(int row, int col, Uint8 button, int clicks, SDL_Keymod mod)
    {
        row = std::clamp(row, 0, rows_ - 1);
        col = std::clamp(col, 0, cols_ - 1);
        const int tb = sdlButtonToTerm(button);
        if (tb < 0)
            return false;

        // The program asked for the mouse (vim, htop, tmux...): forward it.
        // Shift bypasses, so the user can still select text.
        term::MouseEvent ev{term::MouseAction::Press, tb, row, col, toTermMods(mod)};
        if (session_->sendMouse(ev))
        {
            appMouseDown_ = true;
            appMouseButton_ = tb;
            lastMouseRow_ = row;
            lastMouseCol_ = col;
            return true;
        }

        if (button == SDL_BUTTON_MIDDLE)
        {
            pasteClipboard();
            return true;
        }
        if (button != SDL_BUTTON_LEFT)
            return false;

        term::SelectionUnit unit = clicks >= 3   ? term::SelectionUnit::Line
                                   : clicks == 2 ? term::SelectionUnit::Word
                                                 : term::SelectionUnit::Char;
        session_->selectionBegin(row, col, unit);
        selectingWithMouse_ = true;
        return true;
    }

    void TerminalView::mouseMove(int row, int col, bool leftHeld, SDL_Keymod mod)
    {
        if (appMouseDown_ || session_->modes().mouse == term::MouseTracking::AnyEvent)
        {
            int r = std::clamp(row, 0, rows_ - 1);
            int c = std::clamp(col, 0, cols_ - 1);
            if (r == lastMouseRow_ && c == lastMouseCol_)
                return;
            lastMouseRow_ = r;
            lastMouseCol_ = c;
            term::MouseEvent ev{term::MouseAction::Move, appMouseDown_ ? appMouseButton_ : -1, r, c, toTermMods(mod)};
            if (session_->sendMouse(ev) || appMouseDown_)
                return;
        }

        if (!selectingWithMouse_ || !leftHeld)
            return;
        // Dragging past the top/bottom edge scrolls the history.
        if (row < 0)
            session_->scrollLines(1);
        else if (row >= rows_)
            session_->scrollLines(-1);
        session_->selectionExtend(row, col);
    }

    void TerminalView::mouseUp(int row, int col, Uint8 button, SDL_Keymod mod)
    {
        if (appMouseDown_)
        {
            appMouseDown_ = false;
            term::MouseEvent ev{term::MouseAction::Release, sdlButtonToTerm(button),
                                std::clamp(row, 0, rows_ - 1), std::clamp(col, 0, cols_ - 1), toTermMods(mod)};
            session_->sendMouse(ev);
            return;
        }
        if (selectingWithMouse_ && button == SDL_BUTTON_LEFT)
        {
            selectingWithMouse_ = false;
            session_->selectionEnd();
            if (TerminalSettings::instance().data().copyOnSelect)
                copySelection();
        }
    }

    void TerminalView::wheel(float deltaY, int row, int col, SDL_Keymod mod)
    {
        // Touchpads deliver fractional deltas; accumulate whole notches.
        wheelAccum_ += deltaY;
        int notches = static_cast<int>(wheelAccum_);
        if (notches == 0)
            return;
        wheelAccum_ -= static_cast<float>(notches);
        session_->wheel(notches, std::clamp(row, 0, rows_ - 1), std::clamp(col, 0, cols_ - 1), toTermMods(mod));
    }

    // ================================================================ scrolling

    int TerminalView::scrollOffset() const
    {
        return session_->viewOffset();
    }

    int TerminalView::scrollbackSize() const
    {
        return session_->historySize();
    }

    void TerminalView::scrollTo(int offset)
    {
        int sb = scrollbackSize();
        if (sb <= 0)
            return;
        offset = std::clamp(offset, 0, sb);
        session_->scrollToRatio(1.0 - static_cast<double>(offset) / static_cast<double>(sb));
    }

    // =================================================================== events

    bool TerminalView::processEvents()
    {
        bool changed = false;
        for (auto &e : session_->takeEvents())
        {
            switch (e.type)
            {
            case term::SessionEvent::Type::Title:
                title_ = e.text;
                changed = true;
                break;
            case term::SessionEvent::Type::Bell:
                bell_ = true;
                break;
            case term::SessionEvent::Type::Clipboard:
                if (e.extra.find('c') != std::string::npos || e.extra.find('s') != std::string::npos || e.extra.empty())
                    SDL_SetClipboardText(e.text.c_str());
#ifdef SDL_PLATFORM_LINUX
                if (e.extra.find('p') != std::string::npos)
                    SDL_SetPrimarySelectionText(e.text.c_str());
#endif
                break;
            case term::SessionEvent::Type::Exited:
                exited_ = true;
                session_->injectOutput("\r\n\x1b[2m[process exited with code " + std::to_string(e.code) + "]\x1b[0m\r\n");
                changed = true;
                break;
            case term::SessionEvent::Type::HostCommand:
                hostCommands_.push_back(e.text);
                changed = true;
                break;
            default:
                break; // WorkingDir / PromptMark / Notification: available to hosts later
            }
        }
        return changed;
    }

    // ================================================================== drawing

    void TerminalView::setColors(const TerminalViewColors &c)
    {
        colors_ = c;
        term::Palette p;
        auto rgb = [](const Color &x) { return term::Rgb{x.r, x.g, x.b}; };
        if (c.hasAnsi)
        {
            std::array<term::Rgb, 16> ansi;
            for (size_t i = 0; i < 16; ++i)
                ansi[i] = rgb(c.ansi[i]);
            p.setDefaults(rgb(c.fg), rgb(c.bg), rgb(c.cursor), &ansi);
        }
        else
        {
            p.setDefaults(rgb(c.fg), rgb(c.bg), rgb(c.cursor));
        }
        session_->setPalette(p);
    }

    Cell TerminalView::toCell(const term::ViewCell &v, const term::Snapshot &s, const Color &defaultBg) const
    {
        Cell cell;
        cell.ch = (v.width == 0) ? U' ' : v.ch;
        cell.fg = toColor(v.fg);
        cell.bg = (v.bg == s.defaultBg) ? defaultBg : toColor(v.bg);
        if (v.selected)
        {
            // Blend the theme's (usually translucent) selection color over the cell.
            const Color &sel = colors_.selection;
            float a = sel.a == 0 ? 0.5f : static_cast<float>(sel.a) / 255.0f;
            Color base = cell.bg;
            cell.bg = Color::lerp(Color(base.r, base.g, base.b), Color(sel.r, sel.g, sel.b), std::max(a, 0.45f));
        }
        cell.bold = (v.attrs & term::attr::Bold) != 0;
        cell.italic = (v.attrs & term::attr::Italic) != 0;
        cell.underline = (v.attrs & (term::attr::Underline | term::attr::DoubleUnderline)) != 0 || v.link != 0;
        cell.dirty = true;
        return cell;
    }

    void TerminalView::renderInto(std::vector<std::vector<Cell>> &grid, int startRow, Color themeBg, int startCol)
    {
        term::Snapshot s = session_->snapshot();
        drawnVersion_ = s.version;
        for (int r = 0; r < s.rows && startRow + r < static_cast<int>(grid.size()); ++r)
        {
            auto &row = grid[static_cast<size_t>(startRow + r)];
            int avail = std::min(s.cols, static_cast<int>(row.size()) - startCol);
            for (int c = 0; c < avail; ++c)
                row[static_cast<size_t>(startCol + c)] = toCell(s.at(r, c), s, themeBg);
        }
        lastCursorRow_ = s.cursor.row;
        lastCursorCol_ = s.cursor.col;
        lastCursorVisible_ = s.cursor.visible;
        if (s.cursor.visible && startRow + s.cursor.row < static_cast<int>(grid.size()))
        {
            auto &row = grid[static_cast<size_t>(startRow + s.cursor.row)];
            if (startCol + s.cursor.col < static_cast<int>(row.size()))
            {
                Cell &cell = row[static_cast<size_t>(startCol + s.cursor.col)];
                std::swap(cell.fg, cell.bg);
                if (cell.bg.a < 255)
                    cell.bg = toColor(s.cursor.color);
            }
        }
    }

    bool TerminalView::renderToCanvas(ScreenBuffer &canvas)
    {
        term::Snapshot s = session_->snapshot();
        drawnVersion_ = s.version;
        if (canvas.get_rows() != s.rows || canvas.get_cols() != s.cols)
        {
            canvas.resize(s.rows, s.cols);
            canvas.mark_all_dirty();
        }
        const Color defaultBg = toColor(s.defaultBg);
        for (int r = 0; r < s.rows; ++r)
        {
            for (int c = 0; c < s.cols; ++c)
            {
                Cell next = toCell(s.at(r, c), s, defaultBg);
                if (!canvas.cell_at(r, c).visual_equals(next))
                    canvas.set_cell(r, c, next);
            }
        }
        canvas.cursor_row = s.cursor.row;
        canvas.cursor_col = s.cursor.col;
        canvas.cursor_visible = s.cursor.visible;
        lastCursorRow_ = s.cursor.row;
        lastCursorCol_ = s.cursor.col;
        lastCursorVisible_ = s.cursor.visible;
        return s.cursor.visible;
    }

} // namespace xterm
