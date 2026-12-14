// Session tests: viewport, selection, snapshot, wheel policy, real PTY.

#include <filesystem>
#include "test_framework.hpp"
#include "term/session/terminal_session.hpp"
#include <chrono>
#include <thread>

using namespace xterm::term;

namespace
{
    std::string snapRow(const Snapshot &s, int r)
    {
        std::string out;
        for (int c = 0; c < s.cols; ++c)
        {
            const ViewCell &v = s.at(r, c);
            if (v.width == 0)
                continue;
            out += utf8Encode(v.ch);
        }
        while (!out.empty() && out.back() == ' ')
            out.pop_back();
        return out;
    }

    void fill(TerminalSession &s, int from, int to)
    {
        std::string out;
        for (int i = from; i <= to; ++i)
            out += std::to_string(i) + "\r\n";
        s.injectOutput(out);
    }
} // namespace

TEST(session_viewport_does_not_drift)
{
    TerminalSession s(3, 10);
    fill(s, 1, 10);           // history: 1..8, screen: 9, 10, ""
    s.scrollLines(2);         // view top = line "7"
    Snapshot a = s.snapshot();
    CHECK_EQ(snapRow(a, 0), std::string("7"));
    CHECK_EQ(a.viewOffset, 2);
    CHECK(!a.cursor.visible);
    fill(s, 11, 20);          // new output must not move what we read
    Snapshot b = s.snapshot();
    CHECK_EQ(snapRow(b, 0), std::string("7"));
    CHECK_EQ(b.viewOffset, 12);
    s.scrollToBottom();
    Snapshot c = s.snapshot();
    CHECK_EQ(c.viewOffset, 0);
    CHECK(c.cursor.visible);
}

TEST(session_typing_returns_to_bottom)
{
    TerminalSession s(3, 10);
    fill(s, 1, 10);
    s.scrollLines(3);
    CHECK(!s.atBottom());
    s.sendText("x"); // no process: bytes go nowhere, but the view snaps back
    CHECK(s.atBottom());
}

TEST(session_wheel_policy)
{
    TerminalSession s(3, 10);
    fill(s, 1, 10);
    s.wheel(1, 0, 0, 0, 3); // plain shell: scroll the viewport
    CHECK_EQ(s.snapshot().viewOffset, 3);
    s.scrollToBottom();

    s.injectOutput("\x1b[?1049h"); // alt screen: no viewport scrolling
    s.wheel(1, 0, 0, 0, 3);
    CHECK_EQ(s.snapshot().viewOffset, 0);
    CHECK(s.snapshot().altScreen);
    CHECK_EQ(s.snapshot().historyLines, 0);
}

TEST(session_selection_text_and_wrap_join)
{
    TerminalSession s(4, 5);
    s.injectOutput("hello world\r\nnext");
    // rows: "hello" (wrapped) " worl" (wrapped) "d" "next"
    s.selectionBegin(0, 0);
    s.selectionExtend(2, 0);
    s.selectionEnd();
    CHECK(s.hasSelection());
    CHECK_EQ(s.selectedText(), std::string("hello world"));
    Snapshot snap = s.snapshot();
    CHECK(snap.at(0, 0).selected);
    CHECK(!snap.at(2, 1).selected);
}

TEST(session_word_selection)
{
    TerminalSession s(2, 30);
    s.injectOutput("cd ~/Downloads/x.tar now");
    s.selectionBegin(0, 6, SelectionUnit::Word);
    s.selectionEnd();
    CHECK_EQ(s.selectedText(), std::string("~/Downloads/x.tar"));
}

TEST(session_click_alone_selects_nothing)
{
    TerminalSession s(2, 10);
    s.injectOutput("abc");
    s.selectionBegin(0, 1);
    s.selectionEnd();
    CHECK(!s.hasSelection());
}

TEST(session_snapshot_resolves_inverse_and_palette)
{
    TerminalSession s(1, 4);
    Palette p;
    p.setDefaults({200, 200, 200}, {10, 10, 10}, {255, 255, 255});
    s.setPalette(p);
    s.injectOutput("\x1b[7mA\x1b[0m\x1b[31mB");
    Snapshot snap = s.snapshot();
    CHECK(snap.at(0, 0).fg == Rgb({10, 10, 10}));
    CHECK(snap.at(0, 0).bg == Rgb({200, 200, 200}));
    CHECK(snap.at(0, 1).fg == p.indexed(1));
}

TEST(session_events_drain)
{
    TerminalSession s(1, 10);
    s.injectOutput("\x1b]0;T1\x07\x07");
    auto ev = s.takeEvents();
    CHECK_EQ(ev.size(), static_cast<size_t>(2));
    CHECK(ev[0].type == SessionEvent::Type::Title);
    CHECK_EQ(ev[0].text, std::string("T1"));
    CHECK(s.takeEvents().empty());
}

#ifndef _WIN32
TEST(session_real_pty_roundtrip)
{
    TerminalSession s(5, 40);
    Profile p;
    p.id = "sh";
    p.spawn.program = "/bin/sh";
    // Ask the terminal for the cursor position; print what came back.
    p.spawn.args = {"-c", "printf 'hi\\n'; stty -echo raw; printf '\\033[6n'; "
                          "dd bs=1 count=6 2>/dev/null | od -c | head -1 >/dev/null; stty sane; printf 'done'; exit 3"};
    CHECK(s.start(p));
    for (int i = 0; i < 200 && s.isRunning(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(!s.isRunning());
    CHECK_EQ(s.exitCode(), 3);
    Snapshot snap = s.snapshot();
    CHECK_EQ(snapRow(snap, 0), std::string("hi"));
    CHECK_EQ(snapRow(snap, 1), std::string("done")); // only reached if the DSR reply arrived
    bool sawExit = false;
    for (auto &e : s.takeEvents())
        sawExit |= e.type == SessionEvent::Type::Exited;
    CHECK(sawExit);
}

TEST(session_pty_gets_term_env_and_cwd)
{
    TerminalSession s(3, 60);
    Profile p;
    p.spawn.program = "/bin/sh";
    p.spawn.args = {"-c", "printf '%s|%s|%s' \"$TERM\" \"$PWD\" \"$MYVAR\""};
    p.spawn.cwd = "/tmp";
    p.spawn.env = {{"MYVAR", "ok"}};
    CHECK(s.start(p));
    for (int i = 0; i < 200 && s.isRunning(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    // /tmp may be a symlink (macOS: /private/tmp); the shell reports the real path.
    std::string tmp = std::filesystem::canonical("/tmp").string();
    CHECK_EQ(snapRow(s.snapshot(), 0), "xterm-256color|" + tmp + "|ok");
}
#else
TEST(session_conpty_roundtrip)
{
    // Real ConPTY: output, environment override and exit code.
    TerminalSession s(5, 60);
    Profile p;
    p.id = "cmd";
    p.spawn.program = "cmd.exe";
    p.spawn.args = {"/d", "/c", "echo hello-%MYVAR% & exit 3"};
    p.spawn.env = {{"MYVAR", "ok"}};
    CHECK(s.start(p));
    for (int i = 0; i < 500 && s.isRunning(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(!s.isRunning());
    CHECK_EQ(s.exitCode(), 3);
    Snapshot snap = s.snapshot();
    bool found = false;
    for (int r = 0; r < snap.rows; ++r)
        found |= snapRow(snap, r).find("hello-ok") != std::string::npos;
    CHECK(found);
}
#endif
