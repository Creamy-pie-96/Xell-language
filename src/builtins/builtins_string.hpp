#pragma once

// =============================================================================
// String builtins — split, join, trim, upper, lower, replace, starts_with,
//                   ends_with, contains, index_of, substr, char_at, repeat,
//                   pad_start, pad_end, reverse, count, is_empty, is_numeric,
//                   is_alpha, lines, to_chars, trim_start, trim_end,
//                   replace_first
// =============================================================================

#include "builtin_registry.hpp"
#include <algorithm>
#include <cctype>

namespace xell
{

    inline void registerStringBuiltins(BuiltinTable &t)
    {
        // split(str, sep) → list of strings
        t["split"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("split", 2, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isString())
                throw TypeError("split() expects two strings", line);

            const std::string &s = args[0].asString();
            const std::string &sep = args[1].asString();
            XList result;

            if (sep.empty())
            {
                // Split into individual UTF-8 codepoints
                for (const auto &cp : utf8Split(s))
                    result.push_back(XObject::makeString(cp));
                return XObject::makeList(std::move(result));
            }

            size_t start = 0, pos;
            while ((pos = s.find(sep, start)) != std::string::npos)
            {
                result.push_back(XObject::makeString(s.substr(start, pos - start)));
                start = pos + sep.size();
            }
            result.push_back(XObject::makeString(s.substr(start)));
            return XObject::makeList(std::move(result));
        };

        // join(list, sep) → string
        t["join"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("join", 2, (int)args.size(), line);
            if (!args[0].isList())
                throw TypeError("join() expects a list as first argument", line);
            if (!args[1].isString())
                throw TypeError("join() expects a string separator as second argument", line);

            XList list;
            {
                auto lk = args[0].lock();
                list = args[0].asList();
            }
            const std::string &sep = args[1].asString();
            std::string result;
            for (size_t i = 0; i < list.size(); ++i)
            {
                if (i > 0)
                    result += sep;
                result += list[i].toString();
            }
            return XObject::makeString(std::move(result));
        };

        // trim(str) → string
        t["trim"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("trim", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("trim() expects a string", line);
            const std::string &s = args[0].asString();
            size_t start = 0, end = s.size();
            while (start < end && std::isspace((unsigned char)s[start]))
                ++start;
            while (end > start && std::isspace((unsigned char)s[end - 1]))
                --end;
            return XObject::makeString(s.substr(start, end - start));
        };

        // trim_start(str) → string
        t["trim_start"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("trim_start", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("trim_start() expects a string", line);
            const std::string &s = args[0].asString();
            size_t start = 0;
            while (start < s.size() && std::isspace((unsigned char)s[start]))
                ++start;
            return XObject::makeString(s.substr(start));
        };

        // trim_end(str) → string
        t["trim_end"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("trim_end", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("trim_end() expects a string", line);
            const std::string &s = args[0].asString();
            size_t end = s.size();
            while (end > 0 && std::isspace((unsigned char)s[end - 1]))
                --end;
            return XObject::makeString(s.substr(0, end));
        };

        // upper(str) → string
        t["upper"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("upper", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("upper() expects a string", line);
            std::string s = args[0].asString();
            std::transform(s.begin(), s.end(), s.begin(),
                           [](unsigned char c)
                           { return std::toupper(c); });
            return XObject::makeString(std::move(s));
        };

        // lower(str) → string
        t["lower"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("lower", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("lower() expects a string", line);
            std::string s = args[0].asString();
            std::transform(s.begin(), s.end(), s.begin(),
                           [](unsigned char c)
                           { return std::tolower(c); });
            return XObject::makeString(std::move(s));
        };

        // replace(str, old, new) → string — replace all occurrences
        t["replace"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 3)
                throw ArityError("replace", 3, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isString() || !args[2].isString())
                throw TypeError("replace() expects three strings", line);
            const std::string &s = args[0].asString();
            const std::string &oldStr = args[1].asString();
            const std::string &newStr = args[2].asString();
            if (oldStr.empty())
                return args[0];

            std::string result;
            size_t start = 0, pos;
            while ((pos = s.find(oldStr, start)) != std::string::npos)
            {
                result += s.substr(start, pos - start);
                result += newStr;
                start = pos + oldStr.size();
            }
            result += s.substr(start);
            return XObject::makeString(std::move(result));
        };

        // replace_first(str, old, new) → string — replace only first occurrence
        t["replace_first"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 3)
                throw ArityError("replace_first", 3, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isString() || !args[2].isString())
                throw TypeError("replace_first() expects three strings", line);
            std::string s = args[0].asString();
            const std::string &oldStr = args[1].asString();
            const std::string &newStr = args[2].asString();
            if (oldStr.empty())
                return args[0];
            size_t pos = s.find(oldStr);
            if (pos != std::string::npos)
                s.replace(pos, oldStr.size(), newStr);
            return XObject::makeString(std::move(s));
        };

        // starts_with(str, prefix) → bool
        t["starts_with"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("starts_with", 2, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isString())
                throw TypeError("starts_with() expects two strings", line);
            const std::string &s = args[0].asString();
            const std::string &prefix = args[1].asString();
            return XObject::makeBool(s.size() >= prefix.size() &&
                                     s.compare(0, prefix.size(), prefix) == 0);
        };

        // ends_with(str, suffix) → bool
        t["ends_with"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("ends_with", 2, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isString())
                throw TypeError("ends_with() expects two strings", line);
            const std::string &s = args[0].asString();
            const std::string &suffix = args[1].asString();
            return XObject::makeBool(s.size() >= suffix.size() &&
                                     s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0);
        };

        // index_of(str_or_list, sub_or_val) → int (-1 if not found)
        // Polymorphic: works on strings and lists
        t["index_of"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("index_of", 2, (int)args.size(), line);
            if (args[0].isString())
            {
                if (!args[1].isString())
                    throw TypeError("index_of() on string expects a string argument", line);
                const std::string &s = args[0].asString();
                const std::string &sub = args[1].asString();
                if (sub.empty())
                    return XObject::makeInt(0);
                size_t pos = s.find(sub);
                if (pos == std::string::npos)
                    return XObject::makeInt(-1);
                return XObject::makeInt(utf8Length(s.substr(0, pos)));
            }
            if (args[0].isList())
            {
                XList list;
                {
                    auto lk = args[0].lock();
                    list = args[0].asList();
                }
                for (size_t i = 0; i < list.size(); ++i)
                    if (list[i].equals(args[1]))
                        return XObject::makeInt((int64_t)i);
                return XObject::makeInt(-1);
            }
            throw TypeError("index_of() expects a string or list as first argument", line);
        };

        // substr(str, start, len) → string (UTF-8 codepoint indexed)
        t["substr"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 3)
                throw ArityError("substr", 3, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("substr() expects a string as first argument", line);
            if (!args[1].isInt() || !args[2].isInt())
                throw TypeError("substr() expects integer start and length", line);
            auto cps = utf8Split(args[0].asString());
            int64_t sz = static_cast<int64_t>(cps.size());
            int64_t start = args[1].asInt();
            int64_t len = args[2].asInt();
            if (start < 0)
                start += sz;
            if (start < 0)
                start = 0;
            if (start >= sz || len <= 0)
                return XObject::makeString("");
            int64_t end = (len > sz - start) ? sz : (start + len);
            std::string out;
            for (int64_t i = start; i < end; ++i)
                out += cps[static_cast<size_t>(i)];
            return XObject::makeString(std::move(out));
        };

        // char_at(str, n) → string (single UTF-8 codepoint)
        t["char_at"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("char_at", 2, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("char_at() expects a string as first argument", line);
            if (!args[1].isInt())
                throw TypeError("char_at() expects an integer index", line);
            auto cps = utf8Split(args[0].asString());
            int64_t sz = static_cast<int64_t>(cps.size());
            int64_t origIdx = args[1].asInt();
            int64_t idx = origIdx < 0 ? origIdx + sz : origIdx;
            if (idx < 0 || idx >= sz)
                throw IndexError("char_at() index " + std::to_string(origIdx) + " out of range (size " +
                                     std::to_string(sz) + ")",
                                 line);
            return XObject::makeString(cps[static_cast<size_t>(idx)]);
        };

        // repeat(str, n) → string
        t["repeat"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("repeat", 2, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("repeat() expects a string as first argument", line);
            if (!args[1].isInt())
                throw TypeError("repeat() expects an integer count", line);
            const std::string &s = args[0].asString();
            int64_t n = args[1].asInt();
            if (n <= 0 || s.empty())
                return XObject::makeString("");
            if (static_cast<uint64_t>(n) > static_cast<uint64_t>(100000000) / s.size() + 1 && static_cast<uint64_t>(n) * s.size() > 100000000ULL)
                throw ValueError("repeat() result too large", line);
            std::string result;
            result.reserve(s.size() * static_cast<size_t>(n));
            for (int64_t i = 0; i < n; ++i)
                result += s;
            return XObject::makeString(std::move(result));
        };

        // pad_start(str, n, ch) → string
        t["pad_start"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 3)
                throw ArityError("pad_start", 3, (int)args.size(), line);
            if (!args[0].isString() || !args[2].isString())
                throw TypeError("pad_start() expects strings for first and third args", line);
            if (!args[1].isInt())
                throw TypeError("pad_start() expects an integer target length", line);
            const std::string &s = args[0].asString();
            int64_t n = args[1].asInt();
            const std::string &ch = args[2].asString();
            int64_t sLen = utf8Length(s);
            if (ch.empty() || sLen >= n)
                return XObject::makeString(s);
            return XObject::makeString(utf8RepeatFill(ch, n - sLen) + s);
        };

        // pad_end(str, n, ch) → string
        t["pad_end"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 3)
                throw ArityError("pad_end", 3, (int)args.size(), line);
            if (!args[0].isString() || !args[2].isString())
                throw TypeError("pad_end() expects strings for first and third args", line);
            if (!args[1].isInt())
                throw TypeError("pad_end() expects an integer target length", line);
            const std::string &s = args[0].asString();
            int64_t n = args[1].asInt();
            const std::string &ch = args[2].asString();
            int64_t sLen = utf8Length(s);
            if (ch.empty() || sLen >= n)
                return XObject::makeString(s);
            return XObject::makeString(s + utf8RepeatFill(ch, n - sLen));
        };

        // reverse(str_or_list) → reversed copy
        // Polymorphic: works on strings (UTF-8 codepoints) and lists
        t["reverse"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("reverse", 1, (int)args.size(), line);
            if (args[0].isString())
            {
                auto cps = utf8Split(args[0].asString());
                std::string out;
                out.reserve(args[0].asString().size());
                for (auto it = cps.rbegin(); it != cps.rend(); ++it)
                    out += *it;
                return XObject::makeString(std::move(out));
            }
            if (args[0].isList())
            {
                XList list;
                {
                    auto lk = args[0].lock();
                    list = args[0].asList();
                }
                std::reverse(list.begin(), list.end());
                return XObject::makeList(std::move(list));
            }
            throw TypeError("reverse() expects a string or list", line);
        };

        // count(str_or_list, sub_or_val) → int
        // Polymorphic: works on strings and lists
        t["count"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("count", 2, (int)args.size(), line);
            if (args[0].isString())
            {
                if (!args[1].isString())
                    throw TypeError("count() on string expects a string argument", line);
                const std::string &s = args[0].asString();
                const std::string &sub = args[1].asString();
                if (sub.empty())
                    return XObject::makeInt(0);
                int64_t cnt = 0;
                size_t pos = 0;
                while ((pos = s.find(sub, pos)) != std::string::npos)
                {
                    ++cnt;
                    pos += sub.size();
                }
                return XObject::makeInt(cnt);
            }
            if (args[0].isList())
            {
                XList list;
                {
                    auto lk = args[0].lock();
                    list = args[0].asList();
                }
                int64_t cnt = 0;
                for (const auto &elem : list)
                    if (elem.equals(args[1]))
                        ++cnt;
                return XObject::makeInt(cnt);
            }
            throw TypeError("count() expects a string or list as first argument", line);
        };

        // is_empty(str_or_list_or_map) → bool
        t["is_empty"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("is_empty", 1, (int)args.size(), line);
            if (args[0].isString())
                return XObject::makeBool(args[0].asString().empty());
            if (args[0].isList())
            {
                auto lk = args[0].lock();
                return XObject::makeBool(args[0].asList().empty());
            }
            if (args[0].isTuple())
                return XObject::makeBool(args[0].asTuple().empty());
            if (args[0].isMap())
            {
                auto lk = args[0].lock();
                return XObject::makeBool(args[0].asMap().size() == 0);
            }
            if (args[0].isSet())
            {
                auto lk = args[0].lock();
                return XObject::makeBool(args[0].asSet().size() == 0);
            }
            if (args[0].isFrozenSet())
                return XObject::makeBool(args[0].asFrozenSet().size() == 0);
            throw TypeError("is_empty() expects a string, list, tuple, map, set, or frozen_set", line);
        };

        // is_numeric(str) → bool
        t["is_numeric"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("is_numeric", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("is_numeric() expects a string", line);
            const std::string &s = args[0].asString();
            if (s.empty())
                return XObject::makeBool(false);
            for (unsigned char c : s)
                if (std::isspace(c))
                    return XObject::makeBool(false);
            size_t start = (s[0] == '+' || s[0] == '-') ? 1 : 0;
            if (start >= s.size())
                return XObject::makeBool(false);
            if (s.size() - start >= 2 && s[start] == '0' && (s[start + 1] == 'x' || s[start + 1] == 'X'))
                return XObject::makeBool(false);
            std::string lower;
            lower.reserve(s.size() - start);
            for (size_t i = start; i < s.size(); i++)
                lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(s[i]))));
            if (lower == "inf" || lower == "infinity" || lower.rfind("nan", 0) == 0)
                return XObject::makeBool(false);
            try
            {
                size_t pos = 0;
                double val = std::stod(s, &pos);
                return XObject::makeBool(pos == s.size() && std::isfinite(val));
            }
            catch (...)
            {
                return XObject::makeBool(false);
            }
        };

        // is_alpha(str) → bool
        t["is_alpha"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("is_alpha", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("is_alpha() expects a string", line);
            const std::string &s = args[0].asString();
            if (s.empty())
                return XObject::makeBool(false);
            for (char c : s)
                if (!std::isalpha((unsigned char)c))
                    return XObject::makeBool(false);
            return XObject::makeBool(true);
        };

        // lines(str) → list of strings
        t["lines"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("lines", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("lines() expects a string", line);
            const std::string &s = args[0].asString();
            if (s.empty())
                return XObject::makeList({});
            XList result;
            std::string current;
            for (size_t i = 0; i < s.size(); ++i)
            {
                if (s[i] == '\r')
                {
                    result.push_back(XObject::makeString(current));
                    current.clear();
                    if (i + 1 < s.size() && s[i + 1] == '\n')
                        ++i; // skip \r\n
                }
                else if (s[i] == '\n')
                {
                    result.push_back(XObject::makeString(current));
                    current.clear();
                }
                else
                {
                    current += s[i];
                }
            }
            result.push_back(XObject::makeString(current)); // last line
            return XObject::makeList(std::move(result));
        };

        // to_chars(str) → list of single-character strings (UTF-8 codepoints)
        t["to_chars"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("to_chars", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("to_chars() expects a string", line);
            XList result;
            for (const auto &cp : utf8Split(args[0].asString()))
                result.push_back(XObject::makeString(cp));
            return XObject::makeList(std::move(result));
        };

        // center(str, width, fill) → centered string
        t["center"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 2 || args.size() > 3)
                throw ArityError("center", args.size() > 3 ? 3 : 2, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isInt())
                throw TypeError("center() expects string and integer", line);
            std::string fill = " ";
            if (args.size() == 3)
            {
                if (!args[2].isString())
                    throw TypeError("center() fill must be a string", line);
                fill = args[2].asString();
                if (fill.empty())
                    throw ValueError("center() fill character cannot be empty", line);
            }
            const std::string &s = args[0].asString();
            int64_t width = args[1].asInt();
            int64_t sLen = utf8Length(s);
            if (width <= sLen)
                return XObject::makeString(s);
            int64_t pad_total = width - sLen;
            int64_t pad_left = pad_total / 2;
            int64_t pad_right = pad_total - pad_left;
            return XObject::makeString(utf8RepeatFill(fill, pad_left) + s + utf8RepeatFill(fill, pad_right));
        };

        // ljust(str, width, fill) — left-justify
        t["ljust"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 2 || args.size() > 3)
                throw ArityError("ljust", args.size() > 3 ? 3 : 2, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isInt())
                throw TypeError("ljust() expects string and integer", line);
            std::string fill = " ";
            if (args.size() == 3)
            {
                if (!args[2].isString())
                    throw TypeError("ljust() fill must be a string", line);
                fill = args[2].asString();
                if (fill.empty())
                    throw ValueError("ljust() fill character cannot be empty", line);
            }
            const std::string &s = args[0].asString();
            int64_t width = args[1].asInt();
            int64_t sLen = utf8Length(s);
            if (width <= sLen)
                return XObject::makeString(s);
            return XObject::makeString(s + utf8RepeatFill(fill, width - sLen));
        };

        // rjust(str, width, fill) — right-justify
        t["rjust"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 2 || args.size() > 3)
                throw ArityError("rjust", args.size() > 3 ? 3 : 2, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isInt())
                throw TypeError("rjust() expects string and integer", line);
            std::string fill = " ";
            if (args.size() == 3)
            {
                if (!args[2].isString())
                    throw TypeError("rjust() fill must be a string", line);
                fill = args[2].asString();
                if (fill.empty())
                    throw ValueError("rjust() fill character cannot be empty", line);
            }
            const std::string &s = args[0].asString();
            int64_t width = args[1].asInt();
            int64_t sLen = utf8Length(s);
            if (width <= sLen)
                return XObject::makeString(s);
            return XObject::makeString(utf8RepeatFill(fill, width - sLen) + s);
        };

        // zfill(str, width) — zero-pad on left
        t["zfill"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("zfill", 2, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isInt())
                throw TypeError("zfill() expects string and integer", line);
            const std::string &s = args[0].asString();
            int64_t width = args[1].asInt();
            int64_t sLen = utf8Length(s);
            if (width <= sLen)
                return XObject::makeString(s);
            int64_t pad = width - sLen;
            if (!s.empty() && (s[0] == '+' || s[0] == '-'))
                return XObject::makeString(std::string(1, s[0]) + std::string(static_cast<size_t>(pad), '0') + s.substr(1));
            return XObject::makeString(std::string(static_cast<size_t>(pad), '0') + s);
        };

        // last_index_of(str, sub) → int (codepoint index, or -1)
        t["last_index_of"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("last_index_of", 2, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isString())
                throw TypeError("last_index_of() expects two strings", line);
            const std::string &s = args[0].asString();
            const std::string &sub = args[1].asString();
            if (sub.empty())
                return XObject::makeInt(utf8Length(s));
            size_t pos = s.rfind(sub);
            if (pos == std::string::npos)
                return XObject::makeInt(-1);
            return XObject::makeInt(utf8Length(s.substr(0, pos)));
        };

        // title(str) → Title Case
        t["title"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("title", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("title() expects a string", line);
            std::string s = args[0].asString();
            bool newWord = true;
            for (char &c : s)
            {
                unsigned char uc = static_cast<unsigned char>(c);
                if (uc >= 0x80)
                {
                    newWord = false;
                }
                else if (std::isalpha(uc))
                {
                    c = static_cast<char>(newWord ? std::toupper(uc) : std::tolower(uc));
                    newWord = false;
                }
                else if (std::isspace(uc) || !std::isalnum(uc))
                {
                    newWord = true;
                }
            }
            return XObject::makeString(std::move(s));
        };

        // capitalize(str) → First char upper, rest lower
        t["capitalize"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("capitalize", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("capitalize() expects a string", line);
            std::string s = args[0].asString();
            for (size_t i = 0; i < s.size(); ++i)
            {
                unsigned char uc = static_cast<unsigned char>(s[i]);
                s[i] = static_cast<char>(i == 0 ? std::toupper(uc) : std::tolower(uc));
            }
            return XObject::makeString(std::move(s));
        };

        auto charClassCheck = [](const char *name, int (*pred)(int)) -> BuiltinFn
        {
            return [name, pred](std::vector<XObject> &args, int line) -> XObject
            {
                if (args.size() != 1)
                    throw ArityError(name, 1, (int)args.size(), line);
                if (!args[0].isString())
                    throw TypeError(std::string(name) + "() expects a string", line);
                const std::string &s = args[0].asString();
                if (s.empty())
                    return XObject::makeBool(false);
                for (unsigned char c : s)
                    if (!pred(c))
                        return XObject::makeBool(false);
                return XObject::makeBool(true);
            };
        };

        t["is_digit"] = charClassCheck("is_digit", ::isdigit);
        t["is_alnum"] = charClassCheck("is_alnum", ::isalnum);
        t["is_space"] = charClassCheck("is_space", ::isspace);

        t["is_upper"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("is_upper", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("is_upper() expects a string", line);
            bool hasCased = false;
            for (unsigned char c : args[0].asString())
            {
                if (std::islower(c))
                    return XObject::makeBool(false);
                if (std::isupper(c))
                    hasCased = true;
            }
            return XObject::makeBool(hasCased);
        };

        t["is_lower"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("is_lower", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("is_lower() expects a string", line);
            bool hasCased = false;
            for (unsigned char c : args[0].asString())
            {
                if (std::isupper(c))
                    return XObject::makeBool(false);
                if (std::islower(c))
                    hasCased = true;
            }
            return XObject::makeBool(hasCased);
        };

        // ord(ch) → Unicode codepoint integer
        t["ord"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("ord", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("ord() expects a single-character string", line);
            auto cps = utf8Split(args[0].asString());
            if (cps.size() != 1)
                throw ValueError("ord() expected a character of length 1, got length " + std::to_string(cps.size()), line);
            return XObject::makeInt(static_cast<int64_t>(utf8DecodeCp(cps[0])));
        };

        // chr(codepoint) → single-character UTF-8 string
        t["chr"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("chr", 1, (int)args.size(), line);
            if (!args[0].isInt())
                throw TypeError("chr() expects an integer codepoint", line);
            int64_t cp = args[0].asInt();
            if (cp < 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
                throw ValueError("chr() codepoint out of valid Unicode range: " + std::to_string(cp), line);
            return XObject::makeString(utf8EncodeCp(cp));
        };

        // remove_prefix(str, prefix) → string
        t["remove_prefix"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("remove_prefix", 2, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isString())
                throw TypeError("remove_prefix() expects two strings", line);
            const std::string &s = args[0].asString();
            const std::string &pre = args[1].asString();
            if (s.size() >= pre.size() && s.compare(0, pre.size(), pre) == 0)
                return XObject::makeString(s.substr(pre.size()));
            return args[0];
        };

        // remove_suffix(str, suffix) → string
        t["remove_suffix"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("remove_suffix", 2, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isString())
                throw TypeError("remove_suffix() expects two strings", line);
            const std::string &s = args[0].asString();
            const std::string &suf = args[1].asString();
            if (s.size() >= suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0)
                return XObject::makeString(s.substr(0, s.size() - suf.size()));
            return args[0];
        };
    }

} // namespace xell
