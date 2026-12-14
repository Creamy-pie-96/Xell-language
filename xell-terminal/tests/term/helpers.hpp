#pragma once

#include "term/emulator/terminal.hpp"
#include "term/input/encoders.hpp"
#include <string>

namespace th
{
    using namespace xterm::term;

    inline std::string lineText(const Line &l)
    {
        std::string s;
        for (int c = 0; c < l.size(); ++c)
        {
            if (l[c].isSpacer())
                continue;
            s += utf8Encode(l[c].ch);
        }
        while (!s.empty() && s.back() == ' ')
            s.pop_back();
        return s;
    }

    /// Visible screen, rows trimmed on the right, joined with '\n', trailing
    /// empty rows dropped.
    inline std::string screenText(const Terminal &t)
    {
        const Screen &s = t.screen();
        std::string out;
        int last = s.rows() - 1;
        while (last > 0 && lineText(s.line(last)).empty())
            --last;
        for (int r = 0; r <= last; ++r)
        {
            out += lineText(s.line(r));
            if (r != last)
                out += '\n';
        }
        return out;
    }

    inline std::string historyText(const Terminal &t)
    {
        std::string out;
        const Scrollback &h = t.history();
        for (int i = 0; i < h.size(); ++i)
        {
            out += lineText(h.at(i));
            if (i + 1 < h.size())
                out += '\n';
        }
        return out;
    }

    struct Capture : TerminalListener
    {
        std::string replies;
        std::string title;
        std::string clipboard;
        std::string cwd;
        std::string marks;
        int bells = 0;
        void onReply(const std::string &b) override { replies += b; }
        void onTitle(const std::string &t) override { title = t; }
        void onBell() override { ++bells; }
        void onClipboardWrite(const std::string &, const std::string &t) override { clipboard = t; }
        void onWorkingDirectory(const std::string &u) override { cwd = u; }
        void onPromptMark(char k, const std::string &) override { marks += k; }
        std::string hostCommands;
        void onHostCommand(const std::string &p) override { hostCommands += p + "|"; }
    };
} // namespace th
