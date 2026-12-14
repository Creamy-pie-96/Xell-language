// Resize / reflow tests.

#include "test_framework.hpp"
#include "helpers.hpp"

using namespace xterm::term;
using th::historyText;
using th::screenText;

TEST(reflow_narrow_then_wide_roundtrip)
{
    Terminal t(4, 10);
    t.feed("0123456789AB\r\n$ ");
    CHECK_EQ(screenText(t), std::string("0123456789\nAB\n$"));
    t.resize(4, 5);
    CHECK_EQ(screenText(t), std::string("01234\n56789\nAB\n$"));
    t.resize(4, 20);
    CHECK_EQ(screenText(t), std::string("0123456789AB\n$"));
    CHECK_EQ(t.screen().cursor.row, 1);
    CHECK_EQ(t.screen().cursor.col, 2);
}

TEST(reflow_pushes_overflow_into_history)
{
    Terminal t(2, 6);
    t.feed("abcdef\r\nxy");
    t.resize(2, 3); // "abc" "def" "xy" → 3 rows, screen has 2
    CHECK_EQ(historyText(t), std::string("abc"));
    CHECK_EQ(screenText(t), std::string("def\nxy"));
}

TEST(reflow_height_only_keeps_prompt_at_bottom)
{
    Terminal t(3, 10);
    t.feed("a\r\nb\r\nc\r\nd\r\n$ ");
    CHECK_EQ(historyText(t), std::string("a\nb"));
    t.resize(5, 10); // grow: pull lines back from history
    CHECK_EQ(screenText(t), std::string("a\nb\nc\nd\n$"));
    CHECK_EQ(t.history().size(), 0);
    CHECK_EQ(t.screen().cursor.row, 4);
    t.resize(2, 10); // shrink: push from the top
    CHECK_EQ(screenText(t), std::string("d\n$"));
    CHECK_EQ(t.screen().cursor.row, 1);
}

TEST(reflow_wide_chars_not_split)
{
    Terminal t(3, 4);
    t.feed("a\xe4\xb8\xad\xe4\xb8\xad"); // a中中 = 5 cols → "a中" + "中"
    t.resize(3, 3);
    // "a中" fits exactly in 3, then "中"
    CHECK_EQ(screenText(t), std::string("a\xe4\xb8\xad\n\xe4\xb8\xad"));
}

TEST(alt_screen_resize_does_not_touch_history)
{
    Terminal t(3, 10);
    t.feed("x\r\n\x1b[?1049h");
    t.resize(5, 8);
    CHECK(t.modes().altScreen);
    CHECK_EQ(t.screen().rows(), 5);
    t.feed("\x1b[?1049l");
    CHECK_EQ(screenText(t), std::string("x"));
}
