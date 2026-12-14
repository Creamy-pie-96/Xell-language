// Emulator tests: escape sequences → screen / history / modes / replies.

#include "test_framework.hpp"
#include "helpers.hpp"

using namespace xterm::term;
using th::historyText;
using th::screenText;

TEST(emu_print_and_wrap)
{
    Terminal t(3, 5);
    t.feed("abcdefg");
    CHECK_EQ(screenText(t), std::string("abcde\nfg"));
    CHECK(t.screen().line(0).wrapped);
    CHECK(!t.screen().line(1).wrapped);
}

TEST(emu_pending_wrap_does_not_scroll_early)
{
    Terminal t(2, 3);
    t.feed("abc"); // cursor stays on last column with pending wrap
    CHECK_EQ(t.screen().cursor.row, 0);
    CHECK_EQ(t.screen().cursor.col, 2);
    t.feed("\r\n");
    CHECK_EQ(t.screen().cursor.row, 1);
    CHECK(!t.screen().line(0).wrapped);
}

TEST(emu_scroll_into_history)
{
    Terminal t(2, 10);
    t.feed("1\r\n2\r\n3\r\n4");
    CHECK_EQ(screenText(t), std::string("3\n4"));
    CHECK_EQ(historyText(t), std::string("1\n2"));
}

TEST(emu_alt_screen_1049_keeps_history_clean)
{
    Terminal t(3, 10);
    t.feed("shell$ vim\r\n");
    t.feed("\x1b[?1049h");
    CHECK(t.modes().altScreen);
    CHECK_EQ(screenText(t), std::string(""));
    for (int i = 0; i < 10; ++i)
        t.feed("line\r\n");
    CHECK_EQ(t.history().size(), 0); // alt screen never feeds history
    t.feed("\x1b[?1049l");
    CHECK(!t.modes().altScreen);
    CHECK_EQ(screenText(t), std::string("shell$ vim"));
    CHECK_EQ(t.screen().cursor.row, 1); // cursor restored
}

TEST(emu_decstbm_scroll_region)
{
    Terminal t(4, 10);
    t.feed("top\r\nA\r\nB\r\nstatus");
    t.feed("\x1b[2;3r");   // region rows 2..3
    t.feed("\x1b[3;1H\n"); // LF at bottom margin scrolls only the region
    CHECK_EQ(screenText(t), std::string("top\nB\n\nstatus"));
    CHECK_EQ(t.history().size(), 0); // region not at top → no history
}

TEST(emu_insert_delete_lines_respect_region)
{
    Terminal t(4, 5);
    t.feed("1\r\n2\r\n3\r\n4");
    t.feed("\x1b[1;3r\x1b[1;1H\x1b[L");
    CHECK_EQ(screenText(t), std::string("\n1\n2\n4"));
    t.feed("\x1b[M");
    CHECK_EQ(screenText(t), std::string("1\n2\n\n4"));
}

TEST(emu_erase_display_variants)
{
    Terminal t(3, 5);
    t.feed("aaaaa\r\nbbbbb\r\nccccc");
    t.feed("\x1b[2;3H\x1b[0J");
    CHECK_EQ(screenText(t), std::string("aaaaa\nbb"));
    t.feed("\x1b[1J");
    CHECK_EQ(screenText(t), std::string(""));
}

TEST(emu_ed3_preserves_history_by_default)
{
    Terminal t(2, 5);
    t.feed("1\r\n2\r\n3\r\n4");
    t.feed("\x1b[H\x1b[2J\x1b[3J");
    CHECK_EQ(t.history().size(), 2);

    TerminalOptions o;
    o.preserveScrollbackOnClear = false;
    Terminal t2(2, 5, o);
    t2.feed("1\r\n2\r\n3\r\n4\x1b[3J");
    CHECK_EQ(t2.history().size(), 0);
}

TEST(emu_private_modes_all_params_applied)
{
    Terminal t(5, 20);
    t.feed("\x1b[?1000;1006;2004;1h");
    CHECK(t.modes().mouse == MouseTracking::Normal);
    CHECK(t.modes().mouseEncoding == MouseEncoding::Sgr);
    CHECK(t.modes().bracketedPaste);
    CHECK(t.modes().appCursorKeys);
    t.feed("\x1b[?1000;2004l");
    CHECK(t.modes().mouse == MouseTracking::None);
    CHECK(!t.modes().bracketedPaste);
}

TEST(emu_dsr_da_decrqm_replies)
{
    Terminal t(5, 20);
    th::Capture cap;
    t.setListener(&cap);
    t.feed("\x1b[3;7H\x1b[6n");
    CHECK_EQ(cap.replies, std::string("\x1b[3;7R"));
    cap.replies.clear();
    t.feed("\x1b[5n");
    CHECK_EQ(cap.replies, std::string("\x1b[0n"));
    cap.replies.clear();
    t.feed("\x1b[c");
    CHECK_EQ(cap.replies, std::string("\x1b[?62;22c"));
    cap.replies.clear();
    t.feed("\x1b[?2026$p");
    CHECK_EQ(cap.replies, std::string("\x1b[?2026;2$y"));
    cap.replies.clear();
    t.feed("\x1b[?9999$p");
    CHECK_EQ(cap.replies, std::string("\x1b[?9999;0$y"));
    t.setListener(nullptr);
}

TEST(emu_osc_color_query)
{
    Terminal t(5, 20);
    th::Capture cap;
    t.setListener(&cap);
    t.palette().setDefaults({255, 255, 255}, {0x12, 0x34, 0x56}, {255, 255, 255});
    t.feed("\x1b]11;?\x07");
    CHECK_EQ(cap.replies, std::string("\x1b]11;rgb:1212/3434/5656\x1b\\"));
    t.setListener(nullptr);
}

TEST(emu_wide_chars)
{
    Terminal t(2, 6);
    t.feed("a\xe4\xb8\xad" "b"); // a 中 b
    const Screen &s = t.screen();
    CHECK_EQ(s.cell(0, 1).width, 2);
    CHECK(s.cell(0, 2).isSpacer());
    CHECK_EQ(s.cell(0, 3).ch, U'b');
    CHECK_EQ(s.cursor.col, 4);
    // overwrite the spacer → the whole wide char is cleared
    t.feed("\x1b[1;3HX");
    CHECK_EQ(s.cell(0, 1).ch, U' ');
    CHECK_EQ(s.cell(0, 1).width, 1);
    CHECK_EQ(s.cell(0, 2).ch, U'X');
}

TEST(emu_wide_char_wraps_at_last_column)
{
    Terminal t(2, 4);
    t.feed("abc\xf0\x9f\x98\x80"); // emoji does not fit in col 3
    CHECK_EQ(screenText(t), std::string("abc\n\xf0\x9f\x98\x80"));
    CHECK(t.screen().line(0).wrapped);
}

TEST(emu_dec_line_drawing)
{
    Terminal t(1, 5);
    t.feed("\x1b(0lqk\x1b(Bq");
    CHECK_EQ(screenText(t), std::string("\xe2\x94\x8c\xe2\x94\x80\xe2\x94\x90q"));
}

TEST(emu_sgr_colors_and_reset)
{
    Terminal t(1, 10);
    t.feed("\x1b[1;31;48;2;1;2;3mX\x1b[38;5;200mY\x1b[0mZ");
    const Screen &s = t.screen();
    CHECK(s.cell(0, 0).style.has(attr::Bold));
    CHECK(s.cell(0, 0).style.fg == TermColor::indexed(1));
    CHECK(s.cell(0, 0).style.bg == TermColor::rgb(1, 2, 3));
    CHECK(s.cell(0, 1).style.fg == TermColor::indexed(200));
    CHECK(s.cell(0, 2).style.fg == TermColor::def());
    CHECK(!s.cell(0, 2).style.has(attr::Bold));
}

TEST(emu_title_cwd_clipboard_marks)
{
    Terminal t(2, 10);
    th::Capture cap;
    t.setListener(&cap);
    t.feed("\x1b]2;my title\x07\x1b]7;file://host/tmp\x07\x1b]52;c;aGVsbG8=\x07\x1b]133;A\x07\x1b]133;B\x07\x07");
    CHECK_EQ(cap.title, std::string("my title"));
    CHECK_EQ(cap.cwd, std::string("file://host/tmp"));
    CHECK_EQ(cap.clipboard, std::string("hello"));
    CHECK_EQ(cap.marks, std::string("AB"));
    CHECK_EQ(cap.bells, 1);
    t.setListener(nullptr);
}

TEST(emu_hyperlinks)
{
    Terminal t(1, 20);
    t.feed("\x1b]8;;https://x.dev\x1b\\link\x1b]8;;\x1b\\ no");
    uint32_t id = t.screen().cell(0, 0).style.link;
    CHECK(id != 0);
    CHECK_EQ(t.links().uri(id), std::string("https://x.dev"));
    CHECK_EQ(t.screen().cell(0, 5).style.link, 0u);
}

TEST(emu_origin_mode_and_cursor_report)
{
    Terminal t(10, 10);
    th::Capture cap;
    t.setListener(&cap);
    t.feed("\x1b[3;6r\x1b[?6h\x1b[1;1HX\x1b[6n");
    CHECK_EQ(t.screen().cell(2, 0).ch, U'X');
    CHECK_EQ(cap.replies, std::string("\x1b[1;2R"));
    t.setListener(nullptr);
}

TEST(emu_rep_and_tabs)
{
    Terminal t(1, 20);
    t.feed("a\x1b[3b\tz");
    CHECK_EQ(screenText(t), std::string("aaaa    z"));
}

TEST(emu_insert_mode)
{
    Terminal t(1, 10);
    t.feed("abc\x1b[1;2H\x1b[4hX\x1b[4l");
    CHECK_EQ(screenText(t), std::string("aXbc"));
}

TEST(emu_fuzz_random_bytes_and_resizes_do_not_crash)
{
    // Deterministic xorshift so failures are reproducible.
    uint32_t x = 0x12345678u;
    auto rnd = [&x]() { x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; };
    const char *pieces[] = {"\x1b[", "\x1b]", "\x1b[?1049h", "\x1b[?1049l", "\x1b[2;5r", ";", "m", "H", "J", "K",
                            "L", "M", "@", "P", "X", "\r\n", "\xe4\xb8\xad", "\xf0\x9f\x98\x80", "\x07", "\x1b\\",
                            "\x1b(0", "q", "\t", "\x08", "\x1b" "D", "\x1b" "M", "\x1b[4h", "\x1b[?6h", "\x1b[b"};
    Terminal t(10, 20);
    th::Capture cap;
    t.setListener(&cap);
    for (int round = 0; round < 3000; ++round)
    {
        std::string s;
        int n = static_cast<int>(rnd() % 12);
        for (int i = 0; i < n; ++i)
        {
            if (rnd() % 3 == 0)
                s += static_cast<char>(rnd() & 0xFF);
            else if (rnd() % 2 == 0)
                s += std::to_string(rnd() % 120);
            else
                s += pieces[rnd() % (sizeof(pieces) / sizeof(pieces[0]))];
        }
        t.feed(s);
        if (rnd() % 50 == 0)
            t.resize(1 + static_cast<int>(rnd() % 30), 1 + static_cast<int>(rnd() % 60));
        const Screen &sc = t.screen();
        CHECK(sc.cursor.row >= 0 && sc.cursor.row < sc.rows());
        CHECK(sc.cursor.col >= 0 && sc.cursor.col < sc.cols());
    }
    t.setListener(nullptr);
}

TEST(emu_osc_7700_host_command_passthrough)
{
    Terminal t(5, 20);
    th::Capture cap;
    t.setListener(&cap);
    t.feed("ab\x1b]7700;ide\x1b\\cd\x1b]7700;open;x y\x07");
    CHECK_EQ(cap.hostCommands, std::string("ide|open;x y|"));
    CHECK_EQ(th::screenText(t), std::string("abcd"));
}
