// =============================================================================
// term/parser/vt_parser.cpp
// =============================================================================

#include "vt_parser.hpp"

namespace xterm::term
{

    namespace
    {
        constexpr uint8_t ESC = 0x1B;
        constexpr uint8_t BEL = 0x07;
        constexpr uint8_t CAN = 0x18;
        constexpr uint8_t SUB = 0x1A;
        constexpr char32_t REPLACEMENT = 0xFFFD;

        bool isC0(uint8_t b) { return b < 0x20; }
        bool isIntermediate(uint8_t b) { return b >= 0x20 && b <= 0x2F; }
        bool isFinal(uint8_t b) { return b >= 0x40 && b <= 0x7E; }
        bool isParamByte(uint8_t b) { return (b >= '0' && b <= '9') || b == ';' || b == ':'; }
        bool isPrivateMarker(uint8_t b) { return b >= 0x3C && b <= 0x3F; }
    } // namespace

    void VtParser::reset()
    {
        state_ = State::Ground;
        need_ = 0;
        cp_ = 0;
        strEsc_ = false;
        str_.clear();
        beginSequence();
    }

    void VtParser::feed(const char *data, size_t len)
    {
        for (size_t i = 0; i < len; ++i)
            byte(static_cast<uint8_t>(data[i]));
    }

    void VtParser::beginSequence()
    {
        seq_ = CsiSequence{};
        intermediates_.clear();
        curParam_.clear();
        curValue_ = -1;
        hasParams_ = false;
    }

    // ------------------------------------------------------------------ bytes

    void VtParser::byte(uint8_t b)
    {
        // ---- String states (OSC / DCS / SOS / PM / APC) ----
        if (state_ == State::OscString || state_ == State::DcsPassthrough ||
            state_ == State::DcsIgnore || state_ == State::IgnoreString)
        {
            if (strEsc_)
            {
                strEsc_ = false;
                State was = state_;
                if (was == State::OscString)
                    dispatchOsc();
                else if (was == State::DcsPassthrough)
                    dispatchDcs();
                state_ = State::Ground;
                if (b == '\\')
                    return; // proper ST
                // ESC followed by something else: that ESC starts a new sequence
                beginSequence();
                state_ = State::Escape;
                byte(b);
                return;
            }
            if (b == ESC)
            {
                strEsc_ = true;
                return;
            }
            if (b == BEL)
            {
                if (state_ == State::OscString)
                    dispatchOsc();
                else if (state_ == State::DcsPassthrough)
                    dispatchDcs();
                state_ = State::Ground;
                return;
            }
            if (b == CAN || b == SUB)
            {
                state_ = State::Ground;
                return;
            }
            if (state_ != State::IgnoreString && state_ != State::DcsIgnore && str_.size() < kMaxString)
                str_.push_back(static_cast<char>(b));
            return;
        }

        // ---- "Anywhere" transitions ----
        if (b == CAN || b == SUB)
        {
            if (need_ > 0)
            {
                need_ = 0;
                h_.print(REPLACEMENT);
            }
            state_ = State::Ground;
            return;
        }
        if (b == ESC)
        {
            if (need_ > 0)
            {
                need_ = 0;
                h_.print(REPLACEMENT);
            }
            beginSequence();
            state_ = State::Escape;
            return;
        }

        switch (state_)
        {
        case State::Ground:
            ground(b);
            return;

        case State::Escape:
            if (isC0(b))
            {
                h_.execute(b);
                return;
            }
            if (isIntermediate(b))
            {
                intermediates_.push_back(static_cast<char>(b));
                state_ = State::EscapeIntermediate;
                return;
            }
            switch (b)
            {
            case '[':
                state_ = State::CsiEntry;
                return;
            case ']':
                str_.clear();
                state_ = State::OscString;
                return;
            case 'P':
                state_ = State::DcsEntry;
                return;
            case 'X': // SOS
            case '^': // PM
            case '_': // APC (e.g. kitty graphics) — consumed, ignored
                str_.clear();
                state_ = State::IgnoreString;
                return;
            default:
                break;
            }
            if (b >= 0x30 && b <= 0x7E)
                h_.escDispatch(std::string(), static_cast<char>(b));
            state_ = State::Ground;
            return;

        case State::EscapeIntermediate:
            if (isC0(b))
            {
                h_.execute(b);
                return;
            }
            if (isIntermediate(b))
            {
                intermediates_.push_back(static_cast<char>(b));
                return;
            }
            if (b >= 0x30 && b <= 0x7E)
                h_.escDispatch(intermediates_, static_cast<char>(b));
            state_ = State::Ground;
            return;

        case State::CsiEntry:
        case State::CsiParam:
            if (isC0(b))
            {
                h_.execute(b);
                return;
            }
            if (isParamByte(b))
            {
                collectParam(b);
                state_ = State::CsiParam;
                return;
            }
            if (isPrivateMarker(b))
            {
                if (state_ == State::CsiEntry)
                {
                    seq_.prefix = static_cast<char>(b);
                    state_ = State::CsiParam;
                }
                else
                {
                    state_ = State::CsiIgnore;
                }
                return;
            }
            if (isIntermediate(b))
            {
                intermediates_.push_back(static_cast<char>(b));
                state_ = State::CsiIntermediate;
                return;
            }
            if (isFinal(b))
            {
                dispatchCsi(static_cast<char>(b));
                state_ = State::Ground;
                return;
            }
            return; // DEL etc.

        case State::CsiIntermediate:
            if (isC0(b))
            {
                h_.execute(b);
                return;
            }
            if (isIntermediate(b))
            {
                intermediates_.push_back(static_cast<char>(b));
                return;
            }
            if (isFinal(b))
            {
                dispatchCsi(static_cast<char>(b));
                state_ = State::Ground;
                return;
            }
            if (b >= 0x30 && b <= 0x3F)
                state_ = State::CsiIgnore;
            return;

        case State::CsiIgnore:
            if (isC0(b))
            {
                h_.execute(b);
                return;
            }
            if (isFinal(b))
                state_ = State::Ground;
            return;

        case State::DcsEntry:
        case State::DcsParam:
            if (isC0(b))
                return; // ignored inside DCS header
            if (isParamByte(b))
            {
                collectParam(b);
                state_ = State::DcsParam;
                return;
            }
            if (isPrivateMarker(b))
            {
                if (state_ == State::DcsEntry)
                {
                    seq_.prefix = static_cast<char>(b);
                    state_ = State::DcsParam;
                }
                else
                {
                    str_.clear();
                    state_ = State::DcsIgnore;
                }
                return;
            }
            if (isIntermediate(b))
            {
                intermediates_.push_back(static_cast<char>(b));
                state_ = State::DcsIntermediate;
                return;
            }
            if (isFinal(b))
            {
                if (hasParams_)
                    finishParam();
                seq_.intermediates = intermediates_;
                seq_.final = static_cast<char>(b);
                str_.clear();
                state_ = State::DcsPassthrough;
            }
            return;

        case State::DcsIntermediate:
            if (isIntermediate(b))
            {
                intermediates_.push_back(static_cast<char>(b));
                return;
            }
            if (isFinal(b))
            {
                if (hasParams_)
                    finishParam();
                seq_.intermediates = intermediates_;
                seq_.final = static_cast<char>(b);
                str_.clear();
                state_ = State::DcsPassthrough;
                return;
            }
            if (b >= 0x30 && b <= 0x3F)
            {
                str_.clear();
                state_ = State::DcsIgnore;
            }
            return;

        default:
            state_ = State::Ground;
            return;
        }
    }

    // ----------------------------------------------------------------- ground

    void VtParser::ground(uint8_t b)
    {
        if (need_ > 0)
        {
            if ((b & 0xC0) == 0x80)
            {
                cp_ = (cp_ << 6) | (b & 0x3F);
                if (--need_ == 0)
                {
                    bool valid = cp_ >= min_ && cp_ <= 0x10FFFF && !(cp_ >= 0xD800 && cp_ <= 0xDFFF);
                    h_.print(valid ? cp_ : REPLACEMENT);
                }
                return;
            }
            // Truncated sequence: emit replacement, then handle b normally.
            need_ = 0;
            h_.print(REPLACEMENT);
        }

        if (b < 0x20)
        {
            h_.execute(b);
            return;
        }
        if (b == 0x7F)
            return; // DEL is ignored
        if (b < 0x80)
        {
            h_.print(static_cast<char32_t>(b));
            return;
        }
        if (b >= 0xC2 && b <= 0xDF)
        {
            cp_ = b & 0x1F;
            need_ = 1;
            min_ = 0x80;
        }
        else if (b >= 0xE0 && b <= 0xEF)
        {
            cp_ = b & 0x0F;
            need_ = 2;
            min_ = 0x800;
        }
        else if (b >= 0xF0 && b <= 0xF4)
        {
            cp_ = b & 0x07;
            need_ = 3;
            min_ = 0x10000;
        }
        else
        {
            h_.print(REPLACEMENT); // stray continuation or invalid lead byte
        }
    }

    // ------------------------------------------------------------- parameters

    void VtParser::collectParam(uint8_t b)
    {
        hasParams_ = true;
        if (b >= '0' && b <= '9')
        {
            long v = (curValue_ < 0 ? 0 : curValue_) * 10 + (b - '0');
            curValue_ = v > 99999 ? 99999 : v;
            return;
        }
        if (b == ':')
        {
            curParam_.push_back(static_cast<int>(curValue_));
            curValue_ = -1;
            return;
        }
        // ';'
        finishParam();
    }

    void VtParser::finishParam()
    {
        curParam_.push_back(static_cast<int>(curValue_));
        if (seq_.params.items.size() < kMaxParams)
            seq_.params.items.push_back(curParam_);
        curParam_.clear();
        curValue_ = -1;
    }

    // --------------------------------------------------------------- dispatch

    void VtParser::dispatchCsi(char final)
    {
        if (hasParams_)
            finishParam();
        seq_.intermediates = intermediates_;
        seq_.final = final;
        h_.csiDispatch(seq_);
        beginSequence();
    }

    void VtParser::dispatchOsc()
    {
        h_.oscDispatch(str_);
        str_.clear();
    }

    void VtParser::dispatchDcs()
    {
        h_.dcsDispatch(seq_, str_);
        str_.clear();
        beginSequence();
    }

} // namespace xterm::term
