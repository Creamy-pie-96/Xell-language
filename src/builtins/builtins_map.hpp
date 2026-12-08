#pragma once

// =============================================================================
// Map builtins — delete_key, get, merge, entries, from_entries
// =============================================================================
//
// NOTE: keys, values, has, set, contains, is_empty, size, remove
//       are already registered in builtins_collection / builtins_list /
//       builtins_string. This file adds map-specific operations only.
// =============================================================================

#include "builtin_registry.hpp"

namespace xell
{

    inline void registerMapBuiltins(BuiltinTable &t)
    {
        // delete_key(map, key) → remove a key, returns the removed value or none
        // Note: named delete_key to avoid conflict with C++ "delete" keyword.
        // The 'remove' builtin already handles map key removal.
        t["delete_key"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("delete_key", 2, (int)args.size(), line);
            if (!args[0].isMap())
                throw TypeError("delete_key() expects a map as first argument", line);
            if (!isHashable(args[1]))
                throw HashError("cannot hash mutable type '" +
                                    std::string(xtype_name(args[1].type())) + "'",
                                line);
            auto lk = args[0].lock();
            auto &map = args[0].asMapMut();
            const XObject *val = map.get(args[1]);
            XObject result = val ? val->clone() : XObject::makeNone();
            map.remove(args[1]);
            return result;
        };

        // get(map, key[, default]) → get value or default if missing
        t["get"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 2 || args.size() > 3)
                throw ArityError("get", args.size() > 3 ? 3 : 2, (int)args.size(), line);
            if (!args[0].isMap())
                throw TypeError("get() expects a map as first argument", line);
            if (!isHashable(args[1]))
                throw HashError("cannot hash mutable type '" +
                                    std::string(xtype_name(args[1].type())) + "'",
                                line);
            auto lk = args[0].lock();
            const auto &map = args[0].asMap();
            const XObject *val = map.get(args[1]);
            if (val)
                return *val;
            return args.size() == 3 ? args[2] : XObject::makeNone();
        };

        // merge(map1, map2) → new map with all keys from both, map2 wins on conflict
        t["merge"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("merge", 2, (int)args.size(), line);
            if (!args[0].isMap() || !args[1].isMap())
                throw TypeError("merge() expects two maps", line);
            std::vector<std::pair<XObject, XObject>> e1, e2;
            {
                auto lk1 = args[0].lock();
                e1 = args[0].asMap().entries();
            }
            {
                auto lk2 = args[1].lock();
                e2 = args[1].asMap().entries();
            }
            XMap result;
            for (const auto &kv : e1)
                result.set(kv.first, kv.second);
            for (const auto &kv : e2)
                result.set(kv.first, kv.second);
            return XObject::makeMap(std::move(result));
        };

        // entries(map) → list of [key, value] pairs
        t["entries"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("entries", 1, (int)args.size(), line);
            if (!args[0].isMap())
                throw TypeError("entries() expects a map", line);
            auto lk = args[0].lock();
            XList result;
            for (auto it = args[0].asMap().begin(); it.valid(); it.next())
            {
                XList pair;
                pair.push_back(it.key());
                pair.push_back(it.value());
                result.push_back(XObject::makeList(std::move(pair)));
            }
            return XObject::makeList(std::move(result));
        };

        // from_entries(list) → build map from list of [key, value] pairs
        t["from_entries"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("from_entries", 1, (int)args.size(), line);
            if (!args[0].isList())
                throw TypeError("from_entries() expects a list of [key, value] pairs", line);
            XList items;
            {
                auto lk = args[0].lock();
                items = args[0].asList();
            }
            XMap result;
            for (const auto &item : items)
            {
                XObject k, v;
                if (item.isList())
                {
                    auto lk2 = item.lock();
                    const auto &pair = item.asList();
                    if (pair.size() != 2)
                        throw TypeError("from_entries() each element must be a [key, value] pair", line);
                    k = pair[0];
                    v = pair[1];
                }
                else if (item.isTuple())
                {
                    const auto &pair = item.asTuple();
                    if (pair.size() != 2)
                        throw TypeError("from_entries() each element must be a [key, value] pair", line);
                    k = pair[0];
                    v = pair[1];
                }
                else
                {
                    throw TypeError("from_entries() each element must be a [key, value] pair", line);
                }
                if (!isHashable(k))
                    throw HashError("map key must be hashable, got " +
                                        std::string(xtype_name(k.type())),
                                    line);
                result.set(k, v);
            }
            return XObject::makeMap(std::move(result));
        };

        // update(map1, map2) → merge map2 into map1 in-place, returns none
        t["update"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("update", 2, (int)args.size(), line);
            if (!args[0].isMap() || !args[1].isMap())
                throw TypeError("update() expects two maps", line);
            std::vector<std::pair<XObject, XObject>> e2;
            {
                auto lk2 = args[1].lock();
                e2 = args[1].asMap().entries();
            }
            auto lk1 = args[0].lock();
            auto &m1 = args[0].asMapMut();
            for (const auto &kv : e2)
                m1.set(kv.first, kv.second);
            return XObject::makeNone();
        };

        // set_default(map, key[, default]) → get key if present, else set to default (none) and return it
        t["set_default"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 2 || args.size() > 3)
                throw ArityError("set_default", args.size() > 3 ? 3 : 2, (int)args.size(), line);
            if (!args[0].isMap())
                throw TypeError("set_default() expects a map as first argument", line);
            if (!isHashable(args[1]))
                throw HashError("map key must be hashable, got " +
                                    std::string(xtype_name(args[1].type())),
                                line);
            XObject defVal = (args.size() == 3) ? args[2] : XObject::makeNone();
            auto lk = args[0].lock();
            auto &m = args[0].asMapMut();
            const XObject *existing = m.get(args[1]);
            if (existing)
                return *existing;
            m.set(args[1], defVal);
            return defVal;
        };
    }

} // namespace xell
