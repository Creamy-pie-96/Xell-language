#pragma once

// =============================================================================
// term/emulator/palette.hpp — 256-color palette + default fg/bg/cursor
// =============================================================================
// The UI installs colors from its theme with setFromTheme-style calls; the
// running program may change/query them (OSC 4/10/11/12/104/110/111/112).
// =============================================================================

#include "../grid/cell.hpp"
#include <array>
#include <cstdint>
#include <string>

namespace xterm::term
{

    struct Rgb
    {
        uint8_t r = 0, g = 0, b = 0;
        bool operator==(const Rgb &o) const { return r == o.r && g == o.g && b == o.b; }
        bool operator!=(const Rgb &o) const { return !(*this == o); }
    };

    class Palette
    {
    public:
        Palette() { resetAll(); }

        void resetAll();
        void resetIndex(int i);

        Rgb indexed(int i) const { return colors_[static_cast<size_t>(i & 0xFF)]; }
        void setIndexed(int i, Rgb c) { colors_[static_cast<size_t>(i & 0xFF)] = c; }

        Rgb foreground() const { return fg_; }
        Rgb background() const { return bg_; }
        Rgb cursor() const { return cursor_; }
        void setForeground(Rgb c) { fg_ = c; }
        void setBackground(Rgb c) { bg_ = c; }
        void setCursor(Rgb c) { cursor_ = c; }

        /// Theme defaults (what OSC 104/110/111/112 reset back to).
        void setDefaults(Rgb fg, Rgb bg, Rgb cursor, const std::array<Rgb, 16> *ansi = nullptr);

        /// Resolve a cell color. `isFg` picks the default for Kind::Default.
        Rgb resolve(const TermColor &c, bool isFg) const
        {
            switch (c.kind)
            {
            case TermColor::Kind::Indexed:
                return indexed(c.index);
            case TermColor::Kind::Rgb:
                return {c.r, c.g, c.b};
            default:
                return isFg ? fg_ : bg_;
            }
        }

        /// Parse "rgb:R/G/B" (1-4 hex digits each) or "#RRGGBB"/"#RGB".
        static bool parseColorSpec(const std::string &spec, Rgb &out);
        /// Format as "rgb:rrrr/gggg/bbbb" (xterm's reply format).
        static std::string formatColorSpec(Rgb c);

    private:
        std::array<Rgb, 256> colors_{};
        std::array<Rgb, 16> defaultAnsi_{};
        Rgb fg_, bg_, cursor_;
        Rgb defFg_{204, 204, 204};
        Rgb defBg_{18, 18, 18};
        Rgb defCursor_{255, 255, 255};
        bool customAnsi_ = false;
    };

} // namespace xterm::term
