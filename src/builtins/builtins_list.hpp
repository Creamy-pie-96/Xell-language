#pragma once

// =============================================================================
// List builtins — shift, unshift, insert, remove_val, sort, sort_desc,
//                 slice, flatten, unique, first, last, zip, sum, min, max,
//                 avg, size
// =============================================================================
//
// NOTE: push, pop, range, len, contains, index_of, reverse, count
//       are already registered in builtins_collection.hpp / builtins_string.hpp.
//       (index_of, reverse, count are polymorphic string+list in builtins_string)
//
// NOTE: Higher-order functions (map, filter, reduce, any, all) require
//       interpreter access and are registered separately in interpreter.cpp.
// =============================================================================

#include "builtin_registry.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace xell
{

    inline void registerListBuiltins(BuiltinTable &t)
    {
        // shift(list) → remove and return first item
        t["shift"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("shift", 1, (int)args.size(), line);
            if (!args[0].isList())
                throw TypeError("shift() expects a list", line);
            auto lk = args[0].lock();
            auto &list = args[0].asListMut();
            if (list.empty())
                throw IndexError("shift from empty list", line);
            XObject first = list.front();
            list.erase(list.begin());
            return first;
        };

        // unshift(list, val) → insert at beginning
        t["unshift"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("unshift", 2, (int)args.size(), line);
            if (!args[0].isList())
                throw TypeError("unshift() expects a list as first argument", line);
            auto lk = args[0].lock();
            args[0].asListMut().insert(args[0].asListMut().begin(), args[1]);
            return XObject::makeNone();
        };

        // insert(list, i, val) → insert at specific index
        t["insert"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 3)
                throw ArityError("insert", 3, (int)args.size(), line);
            if (!args[0].isList())
                throw TypeError("insert() expects a list as first argument", line);
            if (!args[1].isInt())
                throw TypeError("insert() expects an integer index", line);
            auto lk = args[0].lock();
            auto &list = args[0].asListMut();
            int64_t idx = args[1].asInt();
            int64_t sz = static_cast<int64_t>(list.size());
            if (idx < 0)
                idx += sz;
            if (idx < 0)
                idx = 0;
            if (idx > sz)
                idx = sz;
            list.insert(list.begin() + static_cast<ptrdiff_t>(idx), args[2]);
            return XObject::makeNone();
        };

        // remove_val(list, val) → remove first occurrence of value, returns bool
        t["remove_val"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("remove_val", 2, (int)args.size(), line);
            if (!args[0].isList())
                throw TypeError("remove_val() expects a list as first argument", line);
            auto lk = args[0].lock();
            auto &list = args[0].asListMut();
            for (auto it = list.begin(); it != list.end(); ++it)
            {
                if (it->equals(args[1]))
                {
                    list.erase(it);
                    return XObject::makeBool(true);
                }
            }
            return XObject::makeBool(false);
        };

        // Exact numeric less-than helper (avoids double precision loss for int64)
        auto numLess = [](const XObject &a, const XObject &b) -> bool
        {
            if (a.isInt() && b.isInt())
                return a.asInt() < b.asInt();
            if (a.isInt() && b.isFloat())
            {
                int64_t ia = a.asInt();
                double db = b.asFloat();
                if (std::isnan(db))
                    return true;
                if (db < -9223372036854775808.0)
                    return false;
                if (db >= 9223372036854775808.0)
                    return true;
                double tb = std::trunc(db);
                int64_t ib = static_cast<int64_t>(tb);
                if (ia != ib)
                    return ia < ib;
                return db > tb;
            }
            if (a.isFloat() && b.isInt())
            {
                double da = a.asFloat();
                int64_t ib = b.asInt();
                if (std::isnan(da))
                    return false;
                if (da < -9223372036854775808.0)
                    return true;
                if (da >= 9223372036854775808.0)
                    return false;
                double ta = std::trunc(da);
                int64_t ia = static_cast<int64_t>(ta);
                if (ia != ib)
                    return ia < ib;
                return da < ta;
            }
            double da = a.asNumber();
            double db = b.asNumber();
            if (std::isnan(da) || std::isnan(db))
                return !std::isnan(da) && std::isnan(db);
            return da < db;
        };

        // Strict weak ordering helper for heterogeneous sort() / sort_desc()
        auto lessThan = [numLess](const XObject &a, const XObject &b) -> bool
        {
            bool aNum = a.isNumber();
            bool bNum = b.isNumber();
            if (aNum && bNum)
                return numLess(a, b);
            if (aNum != bNum)
                return aNum; // numbers sort before non-numbers
            if (a.type() != b.type())
                return static_cast<uint8_t>(a.type()) < static_cast<uint8_t>(b.type());
            return a.toString() < b.toString();
        };

        // sort(list) → sort ascending (in-place), returns the list
        t["sort"] = [lessThan](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("sort", 1, (int)args.size(), line);
            if (!args[0].isList())
                throw TypeError("sort() expects a list", line);
            auto lk = args[0].lock();
            auto &list = args[0].asListMut();
            std::sort(list.begin(), list.end(), lessThan);
            return args[0];
        };

        // sort_desc(list) → sort descending (in-place), returns the list
        t["sort_desc"] = [lessThan](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("sort_desc", 1, (int)args.size(), line);
            if (!args[0].isList())
                throw TypeError("sort_desc() expects a list", line);
            auto lk = args[0].lock();
            auto &list = args[0].asListMut();
            std::sort(list.begin(), list.end(), [&](const XObject &a, const XObject &b)
                      { return lessThan(b, a); });
            return args[0];
        };

        // slice(list, start[, end]) → sublist
        t["slice"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 2 || args.size() > 3)
                throw ArityError("slice", args.size() > 3 ? 3 : 2, (int)args.size(), line);
            if (!args[0].isList())
                throw TypeError("slice() expects a list as first argument", line);
            if (!args[1].isInt())
                throw TypeError("slice() expects an integer start index", line);
            if (args.size() == 3 && !args[2].isInt())
                throw TypeError("slice() expects an integer end index", line);

            auto lk = args[0].lock();
            const auto &list = args[0].asList();
            int64_t sz = static_cast<int64_t>(list.size());
            int64_t start = args[1].asInt();
            int64_t end = (args.size() == 3) ? args[2].asInt() : sz;

            if (start < 0)
                start += sz;
            if (end < 0)
                end += sz;
            start = std::max<int64_t>(0, std::min(start, sz));
            end = std::max<int64_t>(0, std::min(end, sz));

            if (start >= end)
                return XObject::makeList(XList{});

            XList result(list.begin() + static_cast<ptrdiff_t>(start),
                         list.begin() + static_cast<ptrdiff_t>(end));
            return XObject::makeList(std::move(result));
        };

        // flatten(list) → flatten one level deep
        t["flatten"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("flatten", 1, (int)args.size(), line);
            if (!args[0].isList())
                throw TypeError("flatten() expects a list", line);
            XList snap;
            {
                auto lk = args[0].lock();
                snap = args[0].asList();
            }
            XList result;
            for (const auto &item : snap)
            {
                if (item.isList())
                {
                    auto lk2 = item.lock();
                    for (const auto &sub : item.asList())
                        result.push_back(sub);
                }
                else
                    result.push_back(item);
            }
            return XObject::makeList(std::move(result));
        };

        // unique(list) → new list with duplicates removed (preserves order)
        t["unique"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("unique", 1, (int)args.size(), line);
            if (!args[0].isList())
                throw TypeError("unique() expects a list", line);
            XList snap;
            {
                auto lk = args[0].lock();
                snap = args[0].asList();
            }
            XList result;
            XSet seenHashable;
            XList seenUnhashable;
            for (const auto &item : snap)
            {
                if (isHashable(item))
                {
                    if (!seenHashable.has(item))
                    {
                        seenHashable.add(item);
                        result.push_back(item);
                    }
                }
                else
                {
                    bool found = false;
                    for (const auto &existing : seenUnhashable)
                        if (existing.equals(item))
                        {
                            found = true;
                            break;
                        }
                    if (!found)
                    {
                        seenUnhashable.push_back(item);
                        result.push_back(item);
                    }
                }
            }
            return XObject::makeList(std::move(result));
        };

        // first(list) → first element
        t["first"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("first", 1, (int)args.size(), line);
            if (!args[0].isList())
                throw TypeError("first() expects a list", line);
            auto lk = args[0].lock();
            const auto &list = args[0].asList();
            if (list.empty())
                throw IndexError("first() on empty list", line);
            return list.front();
        };

        // last(list) → last element
        t["last"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("last", 1, (int)args.size(), line);
            if (!args[0].isList())
                throw TypeError("last() expects a list", line);
            auto lk = args[0].lock();
            const auto &list = args[0].asList();
            if (list.empty())
                throw IndexError("last() on empty list", line);
            return list.back();
        };

        // zip(list1, list2) → list of [a, b] pairs
        t["zip"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("zip", 2, (int)args.size(), line);
            if (!args[0].isList() || !args[1].isList())
                throw TypeError("zip() expects two lists", line);
            XList a, b;
            {
                auto lk1 = args[0].lock();
                a = args[0].asList();
            }
            {
                auto lk2 = args[1].lock();
                b = args[1].asList();
            }
            size_t len = std::min(a.size(), b.size());
            XList result;
            for (size_t i = 0; i < len; ++i)
            {
                XList pair;
                pair.push_back(a[i]);
                pair.push_back(b[i]);
                result.push_back(XObject::makeList(std::move(pair)));
            }
            return XObject::makeList(std::move(result));
        };

        // sum(list) → sum of all numbers
        t["sum"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("sum", 1, (int)args.size(), line);
            if (!args[0].isList())
                throw TypeError("sum() expects a list", line);
            auto lk = args[0].lock();
            const auto &list = args[0].asList();
            // Check if any are floats/complex
            bool hasFloat = false;
            bool hasComplex = false;
            for (const auto &item : list)
            {
                if (!item.isNumeric())
                    throw TypeError("sum() expects a list of numbers", line);
                if (item.isComplex())
                    hasComplex = true;
                else if (item.isFloat())
                    hasFloat = true;
            }
            if (hasComplex)
            {
                double real = 0, imag = 0;
                for (const auto &item : list)
                {
                    if (item.isComplex())
                    {
                        real += item.asComplex().real;
                        imag += item.asComplex().imag;
                    }
                    else
                    {
                        real += item.asNumber();
                    }
                }
                return XObject::makeComplex(real, imag);
            }
            if (hasFloat)
            {
                double total = 0;
                for (const auto &item : list)
                    total += item.asNumber();
                return XObject::makeFloat(total);
            }
            int64_t total = 0;
            for (const auto &item : list)
                total += item.asInt();
            return XObject::makeInt(total);
        };

        // min(list) or min(a, b) → smallest value
        t["min"] = [numLess](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() == 1)
            {
                // min(list)
                if (!args[0].isList())
                    throw TypeError("min() with one argument expects a list", line);
                auto lk = args[0].lock();
                const auto &list = args[0].asList();
                if (list.empty())
                    throw IndexError("min() on empty list", line);
                if (!list[0].isNumber())
                    throw TypeError("min() expects numeric elements", line);
                const XObject *best = &list[0];
                for (size_t i = 1; i < list.size(); ++i)
                {
                    if (!list[i].isNumber())
                        throw TypeError("min() expects numeric elements", line);
                    if (numLess(list[i], *best))
                        best = &list[i];
                }
                return *best;
            }
            if (args.size() == 2)
            {
                // min(a, b)
                if (!args[0].isNumber() || !args[1].isNumber())
                    throw TypeError("min() expects numbers", line);
                return !numLess(args[1], args[0]) ? args[0] : args[1];
            }
            throw ArityError("min", 1, (int)args.size(), line);
        };

        // max(list) or max(a, b) → largest value
        t["max"] = [numLess](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() == 1)
            {
                // max(list)
                if (!args[0].isList())
                    throw TypeError("max() with one argument expects a list", line);
                auto lk = args[0].lock();
                const auto &list = args[0].asList();
                if (list.empty())
                    throw IndexError("max() on empty list", line);
                if (!list[0].isNumber())
                    throw TypeError("max() expects numeric elements", line);
                const XObject *best = &list[0];
                for (size_t i = 1; i < list.size(); ++i)
                {
                    if (!list[i].isNumber())
                        throw TypeError("max() expects numeric elements", line);
                    if (numLess(*best, list[i]))
                        best = &list[i];
                }
                return *best;
            }
            if (args.size() == 2)
            {
                // max(a, b)
                if (!args[0].isNumber() || !args[1].isNumber())
                    throw TypeError("max() expects numbers", line);
                return !numLess(args[0], args[1]) ? args[0] : args[1];
            }
            throw ArityError("max", 1, (int)args.size(), line);
        };

        // avg(list) → average (always returns float)
        t["avg"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("avg", 1, (int)args.size(), line);
            if (!args[0].isList())
                throw TypeError("avg() expects a list", line);
            auto lk = args[0].lock();
            const auto &list = args[0].asList();
            if (list.empty())
                throw IndexError("avg() on empty list", line);
            double total = 0;
            for (const auto &item : list)
            {
                if (!item.isNumber())
                    throw TypeError("avg() expects a list of numbers", line);
                total += item.asNumber();
            }
            return XObject::makeFloat(total / (double)list.size());
        };

        // size(collection) → int — alias for len, works on all collections
        t["size"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("size", 1, (int)args.size(), line);
            auto &obj = args[0];
            if (obj.isString())
                return XObject::makeInt(utf8Length(obj.asString()));
            if (obj.isList())
            {
                auto lk = obj.lock();
                return XObject::makeInt((int64_t)obj.asList().size());
            }
            if (obj.isTuple())
                return XObject::makeInt((int64_t)obj.asTuple().size());
            if (obj.isSet())
            {
                auto lk = obj.lock();
                return XObject::makeInt((int64_t)obj.asSet().size());
            }
            if (obj.isFrozenSet())
                return XObject::makeInt((int64_t)obj.asFrozenSet().size());
            if (obj.isMap())
            {
                auto lk = obj.lock();
                return XObject::makeInt((int64_t)obj.asMap().size());
            }
            if (obj.isBytes())
                return XObject::makeInt((int64_t)obj.asBytes().data.size());
            throw TypeError("size() expects a collection type", line);
        };

        // enumerate(list [, start]) — returns list of [index, value] pairs
        t["enumerate"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 1 || args.size() > 2)
                throw ArityError("enumerate", args.size() > 2 ? 2 : 1, (int)args.size(), line);
            if (!args[0].isList() && !args[0].isTuple())
                throw TypeError("enumerate() expects a list or tuple", line);

            int64_t start = 0;
            if (args.size() == 2)
            {
                if (!args[1].isInt())
                    throw TypeError("enumerate() start must be an integer", line);
                start = args[1].asInt();
            }

            std::vector<XObject> items;
            if (args[0].isList())
            {
                auto lk = args[0].lock();
                items = args[0].asList();
            }
            else
            {
                items.assign(args[0].asTuple().begin(), args[0].asTuple().end());
            }
            std::vector<XObject> result;
            for (size_t i = 0; i < items.size(); i++)
            {
                std::vector<XObject> pair;
                pair.push_back(XObject::makeInt(start + (int64_t)i));
                pair.push_back(items[i]);
                result.push_back(XObject::makeList(std::move(pair)));
            }
            return XObject::makeList(std::move(result));
        };

        // zip_longest(list1, list2 [, fill]) — zip with padding for shorter list
        t["zip_longest"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 2 || args.size() > 3)
                throw ArityError("zip_longest", args.size() > 3 ? 3 : 2, (int)args.size(), line);
            if (!args[0].isList() || !args[1].isList())
                throw TypeError("zip_longest() expects two lists", line);

            XList a, b;
            {
                auto lk1 = args[0].lock();
                a = args[0].asList();
            }
            {
                auto lk2 = args[1].lock();
                b = args[1].asList();
            }
            XObject fill = (args.size() == 3) ? args[2] : XObject::makeNone();

            size_t maxLen = std::max(a.size(), b.size());
            std::vector<XObject> result;
            for (size_t i = 0; i < maxLen; i++)
            {
                std::vector<XObject> pair;
                pair.push_back(i < a.size() ? a[i] : fill);
                pair.push_back(i < b.size() ? b[i] : fill);
                result.push_back(XObject::makeList(std::move(pair)));
            }
            return XObject::makeList(std::move(result));
        };

        // sorted(list) → new sorted ascending list (non-mutating)
        t["sorted"] = [lessThan](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("sorted", 1, (int)args.size(), line);
            if (!args[0].isList() && !args[0].isTuple())
                throw TypeError("sorted() expects a list or tuple", line);
            XList copy;
            if (args[0].isList())
            {
                auto lk = args[0].lock();
                copy = args[0].asList();
            }
            else
            {
                copy.assign(args[0].asTuple().begin(), args[0].asTuple().end());
            }
            std::sort(copy.begin(), copy.end(), lessThan);
            return XObject::makeList(std::move(copy));
        };

        // wipe(collection) → empty a list, set, or map in-place
        t["wipe"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("wipe", 1, (int)args.size(), line);
            if (args[0].isTuple())
                throw ImmutabilityError("cannot modify a tuple — tuples are immutable", line);
            if (args[0].isFrozenSet())
                throw ImmutabilityError("cannot modify a frozen set — frozen sets are immutable", line);
            if (args[0].isList())
            {
                auto lk = args[0].lock();
                args[0].asListMut().clear();
                return XObject::makeNone();
            }
            if (args[0].isSet())
            {
                auto lk = args[0].lock();
                args[0].asSetMut() = XSet{};
                return XObject::makeNone();
            }
            if (args[0].isMap())
            {
                auto lk = args[0].lock();
                args[0].asMapMut() = XMap{};
                return XObject::makeNone();
            }
            throw TypeError("wipe() expects a list, set, or map", line);
        };

        // extend(list1, list2) → append all elements of list2 into list1 in-place
        t["extend"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("extend", 2, (int)args.size(), line);
            if (args[0].isTuple())
                throw ImmutabilityError("cannot modify a tuple — tuples are immutable", line);
            if (!args[0].isList())
                throw TypeError("extend() expects a list as first argument", line);
            if (!args[1].isList() && !args[1].isTuple())
                throw TypeError("extend() expects a list or tuple as second argument", line);
            XList src;
            if (args[1].isList())
            {
                auto lk2 = args[1].lock();
                src = args[1].asList();
            }
            else
            {
                src.assign(args[1].asTuple().begin(), args[1].asTuple().end());
            }
            auto lk1 = args[0].lock();
            auto &dst = args[0].asListMut();
            dst.insert(dst.end(), src.begin(), src.end());
            return XObject::makeNone();
        };
    }

} // namespace xell
