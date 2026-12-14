// =============================================================================
// term/emulator/palette.cpp
// =============================================================================

#include "palette.hpp"
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace xterm::term
{

    namespace
    {
        // Same ANSI colors the old renderer used, so the look does not change.
        constexpr Rgb kAnsi[16] = {
            {0, 0, 0}, {205, 49, 49}, {13, 188, 121}, {229, 229, 16},
            {36, 114, 200}, {188, 63, 188}, {17, 168, 205}, {204, 204, 204},
            {102, 102, 102}, {241, 76, 76}, {35, 209, 139}, {245, 245, 67},
            {59, 142, 234}, {214, 112, 214}, {41, 184, 219}, {242, 242, 242},
        };

        Rgb computeIndexed(int i)
        {
            if (i >= 16 && i <= 231)
            {
                int idx = i - 16;
                static constexpr uint8_t steps[6] = {0, 95, 135, 175, 215, 255};
                return {steps[idx / 36], steps[(idx / 6) % 6], steps[idx % 6]};
            }
            if (i >= 232)
            {
                uint8_t v = static_cast<uint8_t>(8 + (i - 232) * 10);
                return {v, v, v};
            }
            return kAnsi[i];
        }
    } // namespace

    void Palette::resetIndex(int i)
    {
        i &= 0xFF;
        if (i < 16)
            colors_[static_cast<size_t>(i)] = customAnsi_ ? defaultAnsi_[static_cast<size_t>(i)] : kAnsi[i];
        else
            colors_[static_cast<size_t>(i)] = computeIndexed(i);
    }

    void Palette::resetAll()
    {
        for (int i = 0; i < 256; ++i)
            resetIndex(i);
        fg_ = defFg_;
        bg_ = defBg_;
        cursor_ = defCursor_;
    }

    void Palette::setDefaults(Rgb fg, Rgb bg, Rgb cursor, const std::array<Rgb, 16> *ansi)
    {
        defFg_ = fg;
        defBg_ = bg;
        defCursor_ = cursor;
        if (ansi)
        {
            defaultAnsi_ = *ansi;
            customAnsi_ = true;
        }
        resetAll();
    }

    bool Palette::parseColorSpec(const std::string &spec, Rgb &out)
    {
        auto hexval = [](const std::string &s, int &v) -> bool
        {
            if (s.empty() || s.size() > 4)
                return false;
            v = 0;
            for (char ch : s)
            {
                if (!std::isxdigit(static_cast<unsigned char>(ch)))
                    return false;
                v = v * 16 + (std::isdigit(static_cast<unsigned char>(ch)) ? ch - '0' : (std::tolower(ch) - 'a' + 10));
            }
            // Scale 1..4 hex digits to 8 bits
            int bits = static_cast<int>(s.size()) * 4;
            v = (bits >= 8) ? (v >> (bits - 8)) : (v * 255 / ((1 << bits) - 1));
            return true;
        };

        if (spec.rfind("rgb:", 0) == 0)
        {
            std::string rest = spec.substr(4);
            size_t a = rest.find('/');
            size_t b = (a == std::string::npos) ? a : rest.find('/', a + 1);
            if (a == std::string::npos || b == std::string::npos)
                return false;
            int r, g, bl;
            if (!hexval(rest.substr(0, a), r) || !hexval(rest.substr(a + 1, b - a - 1), g) ||
                !hexval(rest.substr(b + 1), bl))
                return false;
            out = {static_cast<uint8_t>(r), static_cast<uint8_t>(g), static_cast<uint8_t>(bl)};
            return true;
        }
        if (!spec.empty() && spec[0] == '#')
        {
            std::string h = spec.substr(1);
            if (h.size() % 3 != 0 || h.empty() || h.size() > 12)
                return false;
            size_t n = h.size() / 3;
            int r, g, bl;
            if (!hexval(h.substr(0, n), r) || !hexval(h.substr(n, n), g) || !hexval(h.substr(2 * n, n), bl))
                return false;
            out = {static_cast<uint8_t>(r), static_cast<uint8_t>(g), static_cast<uint8_t>(bl)};
            return true;
        }
        return false;
    }

    std::string Palette::formatColorSpec(Rgb c)
    {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "rgb:%02x%02x/%02x%02x/%02x%02x", c.r, c.r, c.g, c.g, c.b, c.b);
        return buf;
    }

} // namespace xterm::term
