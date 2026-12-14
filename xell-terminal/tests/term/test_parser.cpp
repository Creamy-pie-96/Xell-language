// Parser tests: byte stream → handler calls (no screen involved).

#include "test_framework.hpp"
#include "term/parser/vt_parser.hpp"
#include "term/input/encoders.hpp"

using namespace xterm::term;

namespace
{
    struct Recorder : VtHandler
    {
        std::string log;
        void print(char32_t cp) override { log += "P(" + utf8Encode(cp) + ")"; }
        void execute(uint8_t c) override { log += "X(" + std::to_string(c) + ")"; }
        void escDispatch(const std::string &im, char f) override { log += "E(" + im + f + ")"; }
        void csiDispatch(const CsiSequence &q) override
        {
            log += "C(";
            if (q.prefix)
                log += q.prefix;
            for (int i = 0; i < q.params.count(); ++i)
            {
                if (i)
                    log += ';';
                const auto &sub = q.params.sub(i);
                for (size_t k = 0; k < sub.size(); ++k)
                {
                    if (k)
                        log += ':';
                    log += sub[k] < 0 ? "_" : std::to_string(sub[k]);
                }
            }
            log += q.intermediates + q.final + ")";
        }
        void oscDispatch(const std::string &p) override { log += "O(" + p + ")"; }
        void dcsDispatch(const CsiSequence &h, const std::string &d) override
        {
            log += "D(" + h.intermediates + h.final + "|" + d + ")";
        }
    };

    std::string parse(const std::string &bytes)
    {
        Recorder r;
        VtParser p(r);
        p.feed(bytes);
        return r.log;
    }
} // namespace

TEST(parser_plain_text_and_controls)
{
    CHECK_EQ(parse("ab\r\n"), std::string("P(a)P(b)X(13)X(10)"));
}

TEST(parser_utf8_and_invalid)
{
    CHECK_EQ(parse("\xc3\xa9"), std::string("P(\xc3\xa9)"));
    CHECK_EQ(parse("\xf0\x9f\x98\x80"), std::string("P(\xf0\x9f\x98\x80)"));
    // stray continuation byte and truncated sequence → U+FFFD
    CHECK_EQ(parse("\x80"), std::string("P(\xef\xbf\xbd)"));
    CHECK_EQ(parse("\xe2\x82" "a"), std::string("P(\xef\xbf\xbd)P(a)"));
}

TEST(parser_csi_params_and_private)
{
    CHECK_EQ(parse("\x1b[H"), std::string("C(H)"));
    CHECK_EQ(parse("\x1b[;5H"), std::string("C(_;5H)"));
    CHECK_EQ(parse("\x1b[?1049;1006h"), std::string("C(?1049;1006h)"));
    CHECK_EQ(parse("\x1b[38:2::10:20:30m"), std::string("C(38:2:_:10:20:30m)"));
    CHECK_EQ(parse("\x1b[2 q"), std::string("C(2 q)"));
    CHECK_EQ(parse("\x1b[?2026$p"), std::string("C(?2026$p)"));
}

TEST(parser_controls_inside_csi_are_executed)
{
    CHECK_EQ(parse("\x1b[1\n;2H"), std::string("X(10)C(1;2H)"));
}

TEST(parser_osc_bel_and_st)
{
    CHECK_EQ(parse("\x1b]0;hello\x07"), std::string("O(0;hello)"));
    CHECK_EQ(parse("\x1b]2;t\x1b\\x"), std::string("O(2;t)P(x)"));
}

TEST(parser_esc_intermediates_and_apc_ignored)
{
    CHECK_EQ(parse("\x1b(0\x1b#8\x1b" "7"), std::string("E((0)E(#8)E(7)"));
    CHECK_EQ(parse("\x1b_Gimage-data\x1b\\ok"), std::string("P(o)P(k)"));
}

TEST(parser_dcs)
{
    CHECK_EQ(parse("\x1bP$qm\x1b\\"), std::string("D($q|m)"));
}

TEST(parser_can_aborts_sequence)
{
    CHECK_EQ(parse("\x1b[12\x18" "a"), std::string("P(a)"));
}

TEST(parser_split_across_feeds)
{
    Recorder r;
    VtParser p(r);
    p.feed("\x1b[3");
    p.feed("1m\xe2");
    p.feed("\x94\x80");
    CHECK_EQ(r.log, std::string("C(31m)P(\xe2\x94\x80)"));
}
