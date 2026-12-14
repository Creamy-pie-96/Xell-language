#pragma once

// =============================================================================
// Builtin Registry — central type definitions for Xell built-in functions
// =============================================================================
//
// Every built-in module (io, math, collection, …) registers its functions into
// a  BuiltinTable  (unordered_map<string, BuiltinFn>).
//
// To add a new category of builtins:
//   1. Create  src/builtins/builtins_<category>.hpp
//   2. Write a free function:
//          void registerXxxBuiltins(BuiltinTable &t, <optional captures>);
//   3. Call it from  register_all.hpp → registerAllBuiltins().
//
// =============================================================================

#include "../interpreter/xobject.hpp"
#include "../lib/errors/error.hpp"
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace xell
{

    /// Signature every built-in function must match.
    using BuiltinFn = std::function<XObject(std::vector<XObject> &args, int line)>;

    /// The table the interpreter owns; modules insert into it.
    using BuiltinTable = std::unordered_map<std::string, BuiltinFn>;

    // ---- Keyword arguments for builtins ---------------------------------------
    // The interpreter publishes a call's `name: value` arguments here while the
    // builtin runs. A builtin that accepts keywords reads them with
    // BuiltinKwargs::take(); keywords left untaken are an error after the call
    // (so a typo like `timout: 5` is never silently ignored).
    struct BuiltinKwargs
    {
        using List = std::vector<std::pair<std::string, XObject>>;

        static const List *&current()
        {
            static thread_local const List *p = nullptr;
            return p;
        }
        static bool &taken()
        {
            static thread_local bool t = false;
            return t;
        }

        /// The keyword arguments of the running builtin call (empty if none),
        /// marking them as consumed. Throws on unknown names or duplicates.
        static std::vector<std::pair<std::string, XObject>> take(const std::string &fn,
                                                                 const std::vector<std::string> &allowed, int line)
        {
            taken() = true;
            std::vector<std::pair<std::string, XObject>> out;
            if (!current())
                return out;
            for (const auto &kv : *current())
            {
                bool ok = false;
                for (const auto &a : allowed)
                    ok = ok || a == kv.first;
                if (!ok)
                {
                    std::string list;
                    for (const auto &a : allowed)
                        list += (list.empty() ? "" : ", ") + a;
                    throw TypeError(fn + "() got an unexpected keyword argument '" + kv.first + "' (allowed: " + list + ")",
                                    line);
                }
                for (const auto &seen : out)
                    if (seen.first == kv.first)
                        throw TypeError(fn + "() got keyword argument '" + kv.first + "' twice", line);
                out.push_back(kv);
            }
            return out;
        }

        /// Scope set by the interpreter around one builtin call.
        struct Scope
        {
            const List *prev;
            bool prevTaken;
            Scope(const List *kw) : prev(current()), prevTaken(taken())
            {
                current() = kw;
                taken() = false;
            }
            /// After a successful call: keywords given but never read.
            void check(const std::string &fn, int line) const
            {
                if (current() && !current()->empty() && !taken())
                    throw TypeError(fn + "() does not take keyword arguments (got '" + current()->front().first + "')",
                                    line);
            }
            ~Scope()
            {
                current() = prev;
                taken() = prevTaken;
            }
        };
    };

    // ---- Shared UTF-8 codepoint helpers -------------------------------------

    inline size_t utf8CpLenAt(const std::string &s, size_t i)
    {
        unsigned char c = static_cast<unsigned char>(s[i]);
        size_t len = 1;
        if ((c & 0x80) == 0)
            len = 1;
        else if ((c & 0xE0) == 0xC0)
            len = 2;
        else if ((c & 0xF0) == 0xE0)
            len = 3;
        else if ((c & 0xF8) == 0xF0)
            len = 4;
        if (i + len > s.size())
            len = 1;
        return len;
    }

    inline int64_t utf8Length(const std::string &s)
    {
        int64_t count = 0;
        for (size_t i = 0; i < s.size();)
        {
            i += utf8CpLenAt(s, i);
            count++;
        }
        return count;
    }

    inline std::vector<std::string> utf8Split(const std::string &s)
    {
        std::vector<std::string> cps;
        for (size_t i = 0; i < s.size();)
        {
            size_t len = utf8CpLenAt(s, i);
            cps.push_back(s.substr(i, len));
            i += len;
        }
        return cps;
    }

    inline std::string utf8RepeatFill(const std::string &fill, int64_t targetCps)
    {
        if (targetCps <= 0 || fill.empty())
            return "";
        auto fcps = utf8Split(fill);
        if (fcps.empty())
            return "";
        std::string out;
        out.reserve(static_cast<size_t>(targetCps) * fill.size() / fcps.size() + 4);
        for (int64_t i = 0; i < targetCps; ++i)
            out += fcps[static_cast<size_t>(i) % fcps.size()];
        return out;
    }

    inline uint32_t utf8DecodeCp(const std::string &cp)
    {
        if (cp.empty())
            return 0;
        unsigned char b0 = static_cast<unsigned char>(cp[0]);
        if (cp.size() == 1)
            return b0;
        if (cp.size() == 2)
            return ((b0 & 0x1Fu) << 6) | (static_cast<unsigned char>(cp[1]) & 0x3Fu);
        if (cp.size() == 3)
            return ((b0 & 0x0Fu) << 12) | ((static_cast<unsigned char>(cp[1]) & 0x3Fu) << 6) | (static_cast<unsigned char>(cp[2]) & 0x3Fu);
        if (cp.size() >= 4)
            return ((b0 & 0x07u) << 18) | ((static_cast<unsigned char>(cp[1]) & 0x3Fu) << 12) | ((static_cast<unsigned char>(cp[2]) & 0x3Fu) << 6) | (static_cast<unsigned char>(cp[3]) & 0x3Fu);
        return b0;
    }

    inline std::string utf8EncodeCp(int64_t cp)
    {
        std::string out;
        if (cp < 0x80)
        {
            out.push_back(static_cast<char>(cp));
        }
        else if (cp < 0x800)
        {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
        else if (cp < 0x10000)
        {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
        else
        {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
        return out;
    }

} // namespace xell
