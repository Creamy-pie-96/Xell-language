#pragma once

// =============================================================================
// term/grid/cell.hpp — The atom of the terminal grid
// =============================================================================
// Colors are stored *unresolved* (default / palette index / RGB) so the UI can
// re-theme without re-parsing output. Resolution to real RGB happens when a
// Snapshot is taken (see term/session/snapshot.hpp).
// =============================================================================

#include <cstdint>

namespace xterm::term
{

    struct TermColor
    {
        enum class Kind : uint8_t
        {
            Default,
            Indexed,
            Rgb,
        };

        Kind kind = Kind::Default;
        uint8_t index = 0; // valid when kind == Indexed (0..255)
        uint8_t r = 0, g = 0, b = 0;

        static constexpr TermColor def() { return {}; }
        static constexpr TermColor indexed(uint8_t i) { return {Kind::Indexed, i, 0, 0, 0}; }
        static constexpr TermColor rgb(uint8_t r, uint8_t g, uint8_t b) { return {Kind::Rgb, 0, r, g, b}; }

        bool operator==(const TermColor &o) const
        {
            if (kind != o.kind)
                return false;
            if (kind == Kind::Indexed)
                return index == o.index;
            if (kind == Kind::Rgb)
                return r == o.r && g == o.g && b == o.b;
            return true;
        }
        bool operator!=(const TermColor &o) const { return !(*this == o); }
    };

    /// SGR attribute bits.
    namespace attr
    {
        constexpr uint16_t Bold = 1u << 0;
        constexpr uint16_t Dim = 1u << 1;
        constexpr uint16_t Italic = 1u << 2;
        constexpr uint16_t Underline = 1u << 3;
        constexpr uint16_t Blink = 1u << 4;
        constexpr uint16_t Inverse = 1u << 5;
        constexpr uint16_t Hidden = 1u << 6;
        constexpr uint16_t Strike = 1u << 7;
        constexpr uint16_t DoubleUnderline = 1u << 8;
        constexpr uint16_t Overline = 1u << 9;
    }

    /// Everything about how a cell looks, except the character itself.
    struct CellStyle
    {
        TermColor fg;
        TermColor bg;
        uint16_t attrs = 0;
        uint32_t link = 0; // OSC 8 hyperlink id (0 = none), see LinkTable

        bool has(uint16_t a) const { return (attrs & a) != 0; }
        void set(uint16_t a, bool on) { attrs = on ? (attrs | a) : (attrs & ~a); }

        bool operator==(const CellStyle &o) const
        {
            return fg == o.fg && bg == o.bg && attrs == o.attrs && link == o.link;
        }
        bool operator!=(const CellStyle &o) const { return !(*this == o); }
    };

    struct Cell
    {
        char32_t ch = U' ';
        CellStyle style;
        /// 1 = normal, 2 = first half of a wide (CJK/emoji) char,
        /// 0 = second half (spacer) of a wide char — never drawn on its own.
        uint8_t width = 1;

        bool isSpacer() const { return width == 0; }
        bool isWide() const { return width == 2; }

        /// A blank cell carrying only a background (used by erase ops: BCE).
        static Cell blank(const CellStyle &eraseStyle)
        {
            Cell c;
            c.style.bg = eraseStyle.bg;
            return c;
        }

        bool isBlank() const
        {
            return ch == U' ' && width == 1 && style.bg.kind == TermColor::Kind::Default &&
                   !style.has(attr::Inverse) && !style.has(attr::Underline) && style.link == 0;
        }
    };

} // namespace xterm::term
