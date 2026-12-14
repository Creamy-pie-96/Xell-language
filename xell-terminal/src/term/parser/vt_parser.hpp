#pragma once

// =============================================================================
// term/parser/vt_parser.hpp — Byte stream → VtHandler calls
// =============================================================================
// A DEC/ECMA-48 state machine (modelled on Paul Williams' VT500 parser),
// specialised for UTF-8. It handles:
//   - UTF-8 decoding (malformed input → U+FFFD)
//   - CSI with private prefixes, ';' params, ':' sub-params, intermediates
//   - ESC sequences with intermediates (charsets, DECALN, ...)
//   - OSC strings terminated by BEL or ST (ESC \)
//   - DCS strings (header + data), SOS/PM/APC strings (consumed, ignored)
//   - CAN/SUB aborts, C0 controls inside sequences
// It keeps no screen state and never writes anywhere but the handler.
// =============================================================================

#include "vt_handler.hpp"
#include <cstddef>
#include <string>

namespace xterm::term
{

    class VtParser
    {
    public:
        explicit VtParser(VtHandler &handler) : h_(handler) {}

        void feed(const char *data, size_t len);
        void feed(const std::string &data) { feed(data.data(), data.size()); }

        /// Drop any half-parsed sequence (used on full reset).
        void reset();

    private:
        enum class State
        {
            Ground,
            Escape,
            EscapeIntermediate,
            CsiEntry,
            CsiParam,
            CsiIntermediate,
            CsiIgnore,
            OscString,
            DcsEntry,
            DcsParam,
            DcsIntermediate,
            DcsPassthrough,
            DcsIgnore,
            IgnoreString, // SOS / PM / APC
        };

        void byte(uint8_t b);
        void ground(uint8_t b);
        void anywhere(uint8_t b, bool &handled);
        void collectParam(uint8_t b);
        void finishParam();
        void beginSequence();
        void dispatchCsi(char final);
        void dispatchOsc();
        void dispatchDcs();

        VtHandler &h_;
        State state_ = State::Ground;

        // UTF-8 decoder
        char32_t cp_ = 0;
        int need_ = 0;
        char32_t min_ = 0;

        // Sequence accumulation
        CsiSequence seq_;
        std::string intermediates_;
        std::vector<int> curParam_; // current param + its sub-params
        long curValue_ = -1;        // value being parsed (-1 = none yet)
        bool hasParams_ = false; // any digit / ';' / ':' seen in this sequence

        std::string str_;       // OSC / DCS payload
        bool strEsc_ = false;   // saw ESC inside a string; waiting for '\'

        static constexpr size_t kMaxParams = 32;
        static constexpr size_t kMaxString = 8u * 1024u * 1024u;
    };

} // namespace xterm::term
