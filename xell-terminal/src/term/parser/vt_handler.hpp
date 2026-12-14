#pragma once

// =============================================================================
// term/parser/vt_handler.hpp — What the parser reports, and to whom
// =============================================================================
// The parser turns bytes into these calls. Anything that wants to interpret
// terminal output (the emulator, a test recorder, a logger) implements
// VtHandler. The parser itself never touches a screen.
// =============================================================================

#include <cstdint>
#include <string>
#include <vector>

namespace xterm::term
{

    /// CSI parameters. Each parameter may carry ':'-separated sub-parameters
    /// (e.g. SGR 4:3 or 38:2::R:G:B). An omitted value is stored as -1.
    struct CsiParams
    {
        std::vector<std::vector<int>> items;

        int count() const { return static_cast<int>(items.size()); }

        /// Parameter i (main value), or `def` if missing/omitted/zero-when-zeroIsDefault.
        int get(int i, int def) const
        {
            if (i < 0 || i >= count() || items[static_cast<size_t>(i)].empty())
                return def;
            int v = items[static_cast<size_t>(i)][0];
            return v < 0 ? def : v;
        }

        /// Like get(), but 0 also means "default" (cursor movement counts etc.).
        int getNonZero(int i, int def) const
        {
            int v = get(i, def);
            return v == 0 ? def : v;
        }

        bool hasSub(int i) const
        {
            return i >= 0 && i < count() && items[static_cast<size_t>(i)].size() > 1;
        }

        const std::vector<int> &sub(int i) const { return items[static_cast<size_t>(i)]; }
    };

    struct CsiSequence
    {
        char prefix = 0;           // private marker: '?', '>', '<', '=' or 0
        std::string intermediates; // e.g. " " for DECSCUSR, "$" for DECRQM, "!" for DECSTR
        char final = 0;
        CsiParams params;
    };

    class VtHandler
    {
    public:
        virtual ~VtHandler() = default;

        /// A printable Unicode code point (already UTF-8 decoded).
        virtual void print(char32_t cp) = 0;
        /// A C0 control byte (BEL, BS, HT, LF, VT, FF, CR, SO, SI...).
        virtual void execute(uint8_t control) = 0;
        /// ESC <intermediates> <final>, e.g. ESC 7, ESC ( 0, ESC # 8.
        virtual void escDispatch(const std::string &intermediates, char final) = 0;
        virtual void csiDispatch(const CsiSequence &seq) = 0;
        /// Operating System Command payload, without ESC ] and terminator.
        virtual void oscDispatch(const std::string &payload) = 0;
        /// Device Control String: header (params+intermediates+final) and data.
        virtual void dcsDispatch(const CsiSequence &header, const std::string &data) { (void)header; (void)data; }
    };

} // namespace xterm::term
