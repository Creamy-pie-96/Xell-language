// =============================================================================
// term/session/terminal_session.cpp
// =============================================================================

#include "terminal_session.hpp"
#include <algorithm>
#include <climits>

namespace xterm::term
{

    using Clock = std::chrono::steady_clock;

    namespace
    {
        constexpr auto kSyncHoldMax = std::chrono::milliseconds(150);

        bool selPointLess(int64_t l1, int c1, int64_t l2, int c2)
        {
            return l1 < l2 || (l1 == l2 && c1 < c2);
        }

        bool isWordChar(char32_t c)
        {
            if (c > 0x7F)
                return true; // letters of other scripts
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
                return true;
            switch (c)
            {
            case '_': case '-': case '.': case '/': case '~': case ':':
            case '@': case '%': case '+': case '=': case '?': case '&': case '#':
                return true;
            default:
                return false;
            }
        }

        Rgb mix(Rgb a, Rgb b, float t)
        {
            auto m = [t](uint8_t x, uint8_t y)
            { return static_cast<uint8_t>(static_cast<float>(x) + (static_cast<float>(y) - static_cast<float>(x)) * t + 0.5f); };
            return {m(a.r, b.r), m(a.g, b.g), m(a.b, b.b)};
        }

        /// Text of cells [from, to] of a line (spacers skipped).
        std::string cellsText(const Line &l, int from, int to)
        {
            std::string s;
            to = std::min(to, l.size() - 1);
            for (int c = std::max(0, from); c <= to; ++c)
            {
                const Cell &cell = l[c];
                if (cell.isSpacer())
                    continue;
                s += utf8Encode(cell.ch ? cell.ch : U' ');
            }
            return s;
        }

        void rtrimSpaces(std::string &s)
        {
            while (!s.empty() && s.back() == ' ')
                s.pop_back();
        }
    } // namespace

    // ======================================================================
    // Listener: emulator → session (called with mutex_ held, from feed())
    // ======================================================================

    class TerminalSession::Listener final : public TerminalListener
    {
    public:
        explicit Listener(TerminalSession &s) : s_(s) {}

        void onReply(const std::string &bytes) override { s_.pendingReplies_ += bytes; }
        void onTitle(const std::string &t) override { push(SessionEvent::Type::Title, t); }
        void onBell() override { push(SessionEvent::Type::Bell, {}); }
        void onClipboardWrite(const std::string &target, const std::string &text) override
        {
            push(SessionEvent::Type::Clipboard, text, target);
        }
        void onWorkingDirectory(const std::string &uri) override { push(SessionEvent::Type::WorkingDir, uri); }
        void onPromptMark(char kind, const std::string &args) override
        {
            push(SessionEvent::Type::PromptMark, std::string(1, kind), args);
        }
        void onHostCommand(const std::string &payload) override
        {
            push(SessionEvent::Type::HostCommand, payload, {});
        }
        void onNotification(const std::string &title, const std::string &body) override
        {
            push(SessionEvent::Type::Notification, body, title);
        }
        void onHistoryReset() override { s_.hasSel_ = false; s_.selecting_ = false; }

    private:
        void push(SessionEvent::Type t, std::string text, std::string extra = {})
        {
            if (s_.events_.size() > 1000)
                return; // UI is not draining; do not grow without bound
            s_.events_.push_back(SessionEvent{t, std::move(text), std::move(extra), 0});
        }
        TerminalSession &s_;
    };

    // ======================================================================
    // Lifecycle
    // ======================================================================

    TerminalSession::TerminalSession(int rows, int cols, TerminalOptions opts)
        : term_(rows, cols, opts), listener_(std::make_unique<Listener>(*this))
    {
        term_.setListener(listener_.get());
    }

    TerminalSession::~TerminalSession()
    {
        stop();
        term_.setListener(nullptr);
    }

    void TerminalSession::setWakeCallback(std::function<void()> cb)
    {
        std::lock_guard<std::mutex> lk(wakeMutex_);
        wake_ = std::move(cb);
    }

    void TerminalSession::notify()
    {
        std::function<void()> cb;
        {
            std::lock_guard<std::mutex> lk(wakeMutex_);
            cb = wake_;
        }
        if (cb)
            cb();
    }

    bool TerminalSession::start(const Profile &profile)
    {
        stop();
        profile_ = profile;
        SpawnOptions so = profile.spawn;
        {
            std::lock_guard<std::mutex> lk(mutex_);
            so.rows = term_.rows();
            so.cols = term_.cols();
        }
        pty_ = createPty();
        if (!pty_->spawn(so))
        {
            pty_.reset();
            injectOutput("\x1b[31mxell-terminal: failed to start '" + so.program + "'\x1b[0m\r\n");
            return false;
        }
        exitCode_.store(-1);
        stopRequested_.store(false);
        running_.store(true);
        reader_ = std::thread([this] { readerLoop(); });
        return true;
    }

    void TerminalSession::stop()
    {
        stopRequested_.store(true);
        if (reader_.joinable())
            reader_.join();
        if (pty_)
            pty_->kill();
        running_.store(false);
    }

    void TerminalSession::readerLoop()
    {
        while (!stopRequested_.load())
        {
            std::string data = pty_->read(50);
            if (!data.empty())
            {
                bytesIn_.fetch_add(data.size(), std::memory_order_relaxed);
                linesIn_.fetch_add(static_cast<uint64_t>(std::count(data.begin(), data.end(), '\n')), std::memory_order_relaxed);
                std::string replies;
                bool hold = false;
                {
                    std::lock_guard<std::mutex> lk(mutex_);
                    term_.feed(data);
                    replies.swap(pendingReplies_);
                    bool sync = term_.modes().synchronizedOutput;
                    if (sync && !syncWasOn_)
                        syncSince_ = Clock::now();
                    syncWasOn_ = sync;
                    hold = sync && (Clock::now() - syncSince_) < kSyncHoldMax;
                }
                version_.fetch_add(1);
                if (!replies.empty())
                    writeOut(replies);
                if (!hold)
                    notify();
                continue;
            }

            if (!pty_->isAlive())
            {
                // The program ended, but its last output may still be in
                // flight (ConPTY in particular delivers it after the process
                // exits). Drain until the pipe stays quiet.
                for (int quiet = 0, rounds = 0; quiet < 3 && rounds < 40; ++rounds)
                {
                    std::string rest = pty_->read(50);
                    if (rest.empty())
                    {
                        ++quiet;
                        continue;
                    }
                    quiet = 0;
                    bytesIn_.fetch_add(rest.size(), std::memory_order_relaxed);
                    std::string replies;
                    {
                        std::lock_guard<std::mutex> lk(mutex_);
                        term_.feed(rest);
                        replies.swap(pendingReplies_);
                    }
                    version_.fetch_add(1);
                }
                int code = pty_->exitCode();
                exitCode_.store(code);
                running_.store(false);
                {
                    std::lock_guard<std::mutex> lk(mutex_);
                    events_.push_back(SessionEvent{SessionEvent::Type::Exited, {}, {}, code});
                }
                version_.fetch_add(1);
                notify();
                return;
            }

            // Idle: release a picture held back by a program that never
            // finished its synchronized update.
            bool release = false;
            {
                std::lock_guard<std::mutex> lk(mutex_);
                release = syncWasOn_ && (Clock::now() - syncSince_) >= kSyncHoldMax;
            }
            if (release)
                notify();
        }
    }

    void TerminalSession::writeOut(const std::string &bytes)
    {
        if (bytes.empty())
            return;
        std::lock_guard<std::mutex> lk(writeMutex_);
        if (pty_ && running_.load())
            pty_->write(bytes);
    }

    // ======================================================================
    // Size
    // ======================================================================

    void TerminalSession::resize(int rows, int cols)
    {
        rows = std::max(1, rows);
        cols = std::max(1, cols);
        {
            std::lock_guard<std::mutex> lk(mutex_);
            if (rows == term_.rows() && cols == term_.cols())
                return;
            int64_t offset = follow_ ? 0 : bottomTopAbs() - viewTopAbs();
            term_.resize(rows, cols);
            hasSel_ = false;
            selecting_ = false;
            if (offset > 0)
            {
                pinnedTop_ = std::max(firstAbs(), bottomTopAbs() - offset);
                follow_ = false;
            }
            haveFrozen_ = false;
        }
        version_.fetch_add(1);
        std::lock_guard<std::mutex> lk(writeMutex_);
        if (pty_)
            pty_->resize(rows, cols);
    }

    int TerminalSession::rows() const
    {
        std::lock_guard<std::mutex> lk(mutex_);
        return term_.rows();
    }

    int TerminalSession::cols() const
    {
        std::lock_guard<std::mutex> lk(mutex_);
        return term_.cols();
    }

    // ======================================================================
    // Input
    // ======================================================================

    bool TerminalSession::sendKey(const KeyEvent &ev)
    {
        std::string bytes;
        {
            std::lock_guard<std::mutex> lk(mutex_);
            bytes = encodeKey(ev, term_.modes());
            if (!bytes.empty())
            {
                follow_ = true;
                hasSel_ = false;
            }
        }
        if (bytes.empty())
            return false;
        version_.fetch_add(1);
        writeOut(bytes);
        return true;
    }

    void TerminalSession::sendText(const std::string &utf8)
    {
        if (utf8.empty())
            return;
        {
            std::lock_guard<std::mutex> lk(mutex_);
            follow_ = true;
            hasSel_ = false;
        }
        version_.fetch_add(1);
        writeOut(utf8);
    }

    void TerminalSession::sendPaste(const std::string &utf8)
    {
        std::string bytes;
        {
            std::lock_guard<std::mutex> lk(mutex_);
            bytes = encodePaste(utf8, term_.modes());
            follow_ = true;
        }
        version_.fetch_add(1);
        writeOut(bytes);
    }

    void TerminalSession::sendRaw(const std::string &bytes) { writeOut(bytes); }

    void TerminalSession::sendFocus(bool focused)
    {
        std::string bytes;
        {
            std::lock_guard<std::mutex> lk(mutex_);
            bytes = term_.focusReport(focused);
        }
        writeOut(bytes);
    }

    bool TerminalSession::sendMouse(const MouseEvent &ev)
    {
        std::string bytes;
        {
            std::lock_guard<std::mutex> lk(mutex_);
            const Modes &m = term_.modes();
            if (!m.mouseReporting() || (ev.modifiers & mods::Shift))
                return false;
            bytes = encodeMouse(ev, m);
        }
        writeOut(bytes);
        return true;
    }

    void TerminalSession::wheel(int notches, int row, int col, uint8_t modifiers, int linesPerNotch)
    {
        if (notches == 0)
            return;
        std::string bytes;
        {
            std::lock_guard<std::mutex> lk(mutex_);
            const Modes &m = term_.modes();
            const bool forceView = (modifiers & mods::Shift) != 0;
            const int n = std::abs(notches);

            if (m.mouseReporting() && !forceView)
            {
                MouseEvent ev;
                ev.action = notches > 0 ? MouseAction::WheelUp : MouseAction::WheelDown;
                ev.row = row;
                ev.col = col;
                ev.modifiers = modifiers;
                for (int i = 0; i < n; ++i)
                    bytes += encodeMouse(ev, m);
            }
            else if (m.altScreen && m.alternateScroll && !forceView)
            {
                KeyEvent k;
                k.key = notches > 0 ? Key::Up : Key::Down;
                std::string one = encodeKey(k, m);
                for (int i = 0; i < n * linesPerNotch; ++i)
                    bytes += one;
            }
            else
            {
                scrollLinesLocked(notches * linesPerNotch);
            }
        }
        version_.fetch_add(1);
        writeOut(bytes);
    }

    // ======================================================================
    // Viewport
    // ======================================================================

    int64_t TerminalSession::firstAbs() const
    {
        return static_cast<int64_t>(term_.history().dropped());
    }

    int64_t TerminalSession::bottomTopAbs() const
    {
        return firstAbs() + term_.history().size();
    }

    int64_t TerminalSession::viewTopAbs() const
    {
        if (follow_ || term_.modes().altScreen)
            return bottomTopAbs();
        return std::clamp(pinnedTop_, firstAbs(), bottomTopAbs());
    }

    const Line *TerminalSession::lineAbs(int64_t abs) const
    {
        const int64_t bottom = bottomTopAbs();
        if (abs >= bottom)
        {
            int64_t r = abs - bottom;
            const Screen &s = term_.screen();
            return r < s.rows() ? &s.line(static_cast<int>(r)) : nullptr;
        }
        const int64_t first = firstAbs();
        if (abs >= first)
            return &term_.history().at(static_cast<int>(abs - first));
        return nullptr;
    }

    void TerminalSession::scrollLinesLocked(int delta)
    {
        if (term_.modes().altScreen)
            return;
        int64_t top = viewTopAbs() - delta;
        top = std::clamp(top, firstAbs(), bottomTopAbs());
        follow_ = (top >= bottomTopAbs());
        pinnedTop_ = top;
    }

    void TerminalSession::scrollLines(int delta)
    {
        {
            std::lock_guard<std::mutex> lk(mutex_);
            scrollLinesLocked(delta);
        }
        version_.fetch_add(1);
    }

    void TerminalSession::scrollPages(int delta)
    {
        {
            std::lock_guard<std::mutex> lk(mutex_);
            scrollLinesLocked(delta * std::max(1, term_.rows() - 1));
        }
        version_.fetch_add(1);
    }

    void TerminalSession::scrollToBottom()
    {
        {
            std::lock_guard<std::mutex> lk(mutex_);
            follow_ = true;
        }
        version_.fetch_add(1);
    }

    void TerminalSession::scrollToTop()
    {
        {
            std::lock_guard<std::mutex> lk(mutex_);
            if (!term_.modes().altScreen && term_.history().size() > 0)
            {
                follow_ = false;
                pinnedTop_ = firstAbs();
            }
        }
        version_.fetch_add(1);
    }

    void TerminalSession::scrollToRatio(double ratio)
    {
        {
            std::lock_guard<std::mutex> lk(mutex_);
            if (term_.modes().altScreen)
                return;
            ratio = std::clamp(ratio, 0.0, 1.0);
            int64_t span = bottomTopAbs() - firstAbs();
            int64_t top = firstAbs() + static_cast<int64_t>(static_cast<double>(span) * ratio + 0.5);
            follow_ = top >= bottomTopAbs();
            pinnedTop_ = top;
        }
        version_.fetch_add(1);
    }

    bool TerminalSession::atBottom() const
    {
        std::lock_guard<std::mutex> lk(mutex_);
        return viewTopAbs() >= bottomTopAbs();
    }

    int TerminalSession::viewOffset() const
    {
        std::lock_guard<std::mutex> lk(mutex_);
        return static_cast<int>(bottomTopAbs() - viewTopAbs());
    }

    int TerminalSession::historySize() const
    {
        std::lock_guard<std::mutex> lk(mutex_);
        return term_.modes().altScreen ? 0 : term_.history().size();
    }

    // ======================================================================
    // Selection
    // ======================================================================

    TerminalSession::SelPoint TerminalSession::viewToAbs(int row, int col) const
    {
        row = std::clamp(row, 0, term_.rows() - 1);
        col = std::clamp(col, 0, term_.cols() - 1);
        return {viewTopAbs() + row, col};
    }

    TerminalSession::SelPoint TerminalSession::wordStart(SelPoint p) const
    {
        const Line *l = lineAbs(p.line);
        if (!l)
            return p;
        int c = std::min(p.col, l->size() - 1);
        if (c > 0 && (*l)[c].isSpacer())
            --c;
        if (!isWordChar((*l)[c].ch))
            return {p.line, c};
        while (c > 0)
        {
            int prev = c - 1;
            if ((*l)[prev].isSpacer() && prev > 0)
                --prev;
            if (!isWordChar((*l)[prev].ch))
                break;
            c = prev;
        }
        return {p.line, c};
    }

    TerminalSession::SelPoint TerminalSession::wordEnd(SelPoint p) const
    {
        const Line *l = lineAbs(p.line);
        if (!l)
            return p;
        int c = std::min(p.col, l->size() - 1);
        if (c > 0 && (*l)[c].isSpacer())
            --c;
        if (!isWordChar((*l)[c].ch))
            return {p.line, (*l)[c].isWide() ? c + 1 : c};
        while (c + 1 < l->size())
        {
            int next = c + 1;
            if ((*l)[next].isSpacer())
            {
                c = next;
                continue;
            }
            if (!isWordChar((*l)[next].ch))
                break;
            c = next;
        }
        return {p.line, c};
    }

    void TerminalSession::selectionBegin(int row, int col, SelectionUnit unit)
    {
        {
            std::lock_guard<std::mutex> lk(mutex_);
            SelPoint p = viewToAbs(row, col);
            selUnit_ = unit;
            selecting_ = true;
            switch (unit)
            {
            case SelectionUnit::Word:
                unitStart_ = wordStart(p);
                unitEnd_ = wordEnd(p);
                hasSel_ = true;
                break;
            case SelectionUnit::Line:
                unitStart_ = {p.line, 0};
                unitEnd_ = {p.line, term_.cols() - 1};
                hasSel_ = true;
                break;
            default:
                unitStart_ = unitEnd_ = p;
                hasSel_ = false; // a click alone selects nothing
                break;
            }
            selFrom_ = unitStart_;
            selTo_ = unitEnd_;
        }
        version_.fetch_add(1);
    }

    void TerminalSession::selectionExtend(int row, int col)
    {
        {
            std::lock_guard<std::mutex> lk(mutex_);
            if (!selecting_)
                return;
            SelPoint p = viewToAbs(row, col);
            if (selPointLess(p.line, p.col, unitStart_.line, unitStart_.col))
            {
                SelPoint s = selUnit_ == SelectionUnit::Word ? wordStart(p)
                             : selUnit_ == SelectionUnit::Line ? SelPoint{p.line, 0}
                                                               : p;
                selFrom_ = s;
                selTo_ = unitEnd_;
            }
            else
            {
                SelPoint e = selUnit_ == SelectionUnit::Word ? wordEnd(p)
                             : selUnit_ == SelectionUnit::Line ? SelPoint{p.line, term_.cols() - 1}
                                                               : p;
                selFrom_ = unitStart_;
                selTo_ = e;
            }
            if (selUnit_ == SelectionUnit::Char)
                hasSel_ = !(selFrom_.line == selTo_.line && selFrom_.col == selTo_.col);
        }
        version_.fetch_add(1);
    }

    void TerminalSession::selectionEnd()
    {
        std::lock_guard<std::mutex> lk(mutex_);
        selecting_ = false;
    }

    void TerminalSession::selectionClear()
    {
        {
            std::lock_guard<std::mutex> lk(mutex_);
            hasSel_ = false;
            selecting_ = false;
        }
        version_.fetch_add(1);
    }

    void TerminalSession::selectAll()
    {
        {
            std::lock_guard<std::mutex> lk(mutex_);
            int64_t first = term_.modes().altScreen ? bottomTopAbs() : firstAbs();
            int64_t last = bottomTopAbs() + term_.rows() - 1;
            while (last > first)
            {
                const Line *l = lineAbs(last);
                if (l && l->usedLength() > 0)
                    break;
                --last;
            }
            selFrom_ = {first, 0};
            selTo_ = {last, term_.cols() - 1};
            hasSel_ = true;
            selecting_ = false;
        }
        version_.fetch_add(1);
    }

    bool TerminalSession::hasSelection() const
    {
        std::lock_guard<std::mutex> lk(mutex_);
        return hasSel_;
    }

    bool TerminalSession::selecting() const
    {
        std::lock_guard<std::mutex> lk(mutex_);
        return selecting_;
    }

    bool TerminalSession::cellSelected(int64_t abs, int col) const
    {
        if (!hasSel_)
            return false;
        if (abs < selFrom_.line || abs > selTo_.line)
            return false;
        if (abs == selFrom_.line && col < selFrom_.col)
            return false;
        if (abs == selTo_.line && col > selTo_.col)
            return false;
        return true;
    }

    std::string TerminalSession::selectedText() const
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (!hasSel_)
            return {};
        std::string out;
        for (int64_t abs = selFrom_.line; abs <= selTo_.line; ++abs)
        {
            const Line *l = lineAbs(abs);
            if (!l)
                continue;
            int from = (abs == selFrom_.line) ? selFrom_.col : 0;
            int to = (abs == selTo_.line) ? selTo_.col : l->size() - 1;
            std::string seg = cellsText(*l, from, to);
            const bool joinNext = l->wrapped && abs != selTo_.line && to >= l->size() - 1;
            if (!joinNext)
                rtrimSpaces(seg);
            out += seg;
            if (abs != selTo_.line && !joinNext)
                out += '\n';
        }
        return out;
    }

    std::string TerminalSession::linkAt(int row, int col) const
    {
        std::lock_guard<std::mutex> lk(mutex_);
        SelPoint p = viewToAbs(row, col);
        const Line *l = lineAbs(p.line);
        if (!l || p.col >= l->size())
            return {};
        return term_.links().uri((*l)[p.col].style.link);
    }

    std::string TerminalSession::rowText(int row) const
    {
        std::lock_guard<std::mutex> lk(mutex_);
        SelPoint p = viewToAbs(row, 0);
        const Line *l = lineAbs(p.line);
        if (!l)
            return {};
        std::string s = cellsText(*l, 0, l->size() - 1);
        rtrimSpaces(s);
        return s;
    }

    std::vector<std::string> TerminalSession::recentLines(int maxLines) const
    {
        std::lock_guard<std::mutex> lk(mutex_);
        std::vector<std::string> out;
        int64_t first = term_.modes().altScreen ? bottomTopAbs() : firstAbs();
        for (int64_t abs = bottomTopAbs() + term_.rows() - 1; abs >= first && static_cast<int>(out.size()) < maxLines; --abs)
        {
            const Line *l = lineAbs(abs);
            if (!l)
                continue;
            std::string s = cellsText(*l, 0, l->size() - 1);
            rtrimSpaces(s);
            if (!s.empty())
                out.push_back(std::move(s));
        }
        std::reverse(out.begin(), out.end());
        return out;
    }

    // ======================================================================
    // Snapshot
    // ======================================================================

    Snapshot TerminalSession::snapshot() const
    {
        std::lock_guard<std::mutex> lk(mutex_);
        const Modes &m = term_.modes();

        if (m.synchronizedOutput && haveFrozen_ && (Clock::now() - syncSince_) < kSyncHoldMax)
            return frozen_;

        const Palette &pal = term_.palette();
        const Screen &scr = term_.screen();
        const int rows = scr.rows();
        const int cols = scr.cols();
        const int64_t top = viewTopAbs();
        const int64_t bottom = bottomTopAbs();

        Snapshot s;
        s.rows = rows;
        s.cols = cols;
        s.cells.resize(static_cast<size_t>(rows) * static_cast<size_t>(cols));
        s.defaultFg = pal.foreground();
        s.defaultBg = pal.background();
        s.altScreen = m.altScreen;
        s.mouseReporting = m.mouseReporting();
        s.historyLines = m.altScreen ? 0 : term_.history().size();
        s.viewOffset = static_cast<int>(bottom - top);
        s.version = version_.load();

        const Cell blank;
        for (int r = 0; r < rows; ++r)
        {
            const int64_t abs = top + r;
            const Line *line = lineAbs(abs);
            for (int c = 0; c < cols; ++c)
            {
                const Cell &cell = (line && c < line->size()) ? (*line)[c] : blank;
                ViewCell &v = s.cells[static_cast<size_t>(r * cols + c)];
                v.ch = cell.ch;
                v.width = cell.width;
                v.attrs = cell.style.attrs;
                v.link = cell.style.link;
                Rgb fg = pal.resolve(cell.style.fg, true);
                Rgb bg = pal.resolve(cell.style.bg, false);
                if (cell.style.has(attr::Dim))
                    fg = mix(fg, bg, 0.45f);
                if (cell.style.has(attr::Inverse) != m.reverseVideo)
                    std::swap(fg, bg);
                if (cell.style.has(attr::Hidden))
                    fg = bg;
                v.fg = fg;
                v.bg = bg;
                v.selected = cellSelected(abs, c);
            }
        }

        s.cursor.row = scr.cursor.row;
        s.cursor.col = scr.cursor.col;
        s.cursor.visible = m.cursorVisible && top == bottom;
        s.cursor.blink = m.cursorBlink;
        s.cursor.shape = m.cursorShape;
        s.cursor.color = pal.cursor();

        if (!m.synchronizedOutput)
        {
            frozen_ = s;
            haveFrozen_ = true;
        }
        return s;
    }

    // ======================================================================
    // Events / misc
    // ======================================================================

    std::vector<SessionEvent> TerminalSession::takeEvents()
    {
        std::lock_guard<std::mutex> lk(mutex_);
        std::vector<SessionEvent> out;
        out.swap(events_);
        return out;
    }

    std::string TerminalSession::title() const
    {
        std::lock_guard<std::mutex> lk(mutex_);
        return term_.title();
    }

    Modes TerminalSession::modes() const
    {
        std::lock_guard<std::mutex> lk(mutex_);
        return term_.modes();
    }

    void TerminalSession::setPalette(const Palette &p)
    {
        {
            std::lock_guard<std::mutex> lk(mutex_);
            term_.palette() = p;
            haveFrozen_ = false;
        }
        version_.fetch_add(1);
    }

    void TerminalSession::setOptions(const TerminalOptions &o)
    {
        std::lock_guard<std::mutex> lk(mutex_);
        term_.setOptions(o);
    }

    void TerminalSession::injectOutput(const std::string &bytes)
    {
        {
            std::lock_guard<std::mutex> lk(mutex_);
            term_.feed(bytes);
            pendingReplies_.clear(); // replies to our own text must not reach the program
        }
        version_.fetch_add(1);
        notify();
    }

    bool TerminalSession::hasForegroundChild() const
    {
        return pty_ && running_.load() && pty_->hasForegroundChild();
    }

    std::string TerminalSession::foregroundProcessName() const
    {
        if (!pty_ || !running_.load())
            return {};
        return pty_->foregroundProcessName();
    }

    int TerminalSession::childPid() const
    {
        return pty_ ? pty_->childPid() : -1;
    }

} // namespace xterm::term
