#pragma once

// =============================================================================
// Casting builtins — Int, Float, String, Complex, Bool, List, Tuple, Set,
//                    iSet, ~List, ~Tuple, ~Set, ~iSet, number, auto
// =============================================================================
//
// Provides type-casting functions for Xell. Regular versions convert values
// to the target container type (elements stay as strings when coming from a
// string). Smart-cast (~) versions auto-detect the best type for each element.
//
// String splitting for container conversion uses comma ',' and '.' as separators.
// =============================================================================

#include "builtin_registry.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>

namespace xell
{

    // ========================================================================
    // Helpers
    // ========================================================================

    /// Trim leading/trailing whitespace from a string
    static inline std::string trimStr(const std::string &s)
    {
        size_t start = s.find_first_not_of(" \t\n\r");
        if (start == std::string::npos)
            return "";
        size_t end = s.find_last_not_of(" \t\n\r");
        return s.substr(start, end - start + 1);
    }

    /// Split a string by comma separators, respecting nesting and quotes
    static inline std::vector<std::string> splitForContainer(const std::string &s)
    {
        std::vector<std::string> result;
        std::string current;
        int bracketDepth = 0; // track [] {} () <> nesting
        char quote = '\0';

        for (size_t i = 0; i < s.size(); i++)
        {
            char c = s[i];
            if (quote != '\0')
            {
                if (c == '\\' && i + 1 < s.size())
                {
                    current += c;
                    current += s[++i];
                    continue;
                }
                if (c == quote)
                    quote = '\0';
                current += c;
                continue;
            }
            if (c == '"' || c == '\'')
            {
                quote = c;
                current += c;
                continue;
            }
            if (c == '[' || c == '(' || c == '{' || c == '<')
                bracketDepth++;
            else if (c == ']' || c == ')' || c == '}' || c == '>')
            {
                if (bracketDepth > 0)
                    bracketDepth--;
            }

            // Only split on comma at top level (not inside nested structures)
            if ((c == ',') && bracketDepth == 0)
            {
                std::string trimmed = trimStr(current);
                if (!trimmed.empty())
                    result.push_back(trimmed);
                current.clear();
            }
            else
            {
                current += c;
            }
        }
        std::string trimmed = trimStr(current);
        if (!trimmed.empty())
            result.push_back(trimmed);
        return result;
    }

    /// Parse an integer string with support for decimal, 0x/0X, 0o/0O, 0b/0B.
    static inline bool parseIntegerString(const std::string &raw, int64_t &out)
    {
        std::string s = trimStr(raw);
        if (s.empty())
            return false;

        bool hasSign = (s[0] == '+' || s[0] == '-');
        size_t digitsStart = hasSign ? 1 : 0;
        if (digitsStart >= s.size())
            return false;

        int base = 10;
        if (digitsStart + 1 < s.size() && s[digitsStart] == '0')
        {
            char p = s[digitsStart + 1];
            if (p == 'x' || p == 'X')
            {
                base = 16;
                s.erase(digitsStart, 2);
            }
            else if (p == 'o' || p == 'O')
            {
                base = 8;
                s.erase(digitsStart, 2);
            }
            else if (p == 'b' || p == 'B')
            {
                base = 2;
                s.erase(digitsStart, 2);
            }
        }

        if (hasSign && s.size() == 1)
            return false;
        if (!hasSign && s.empty())
            return false;
        if (digitsStart < s.size() && std::isspace(static_cast<unsigned char>(s[digitsStart])))
            return false;

        try
        {
            size_t pos = 0;
            long long v = std::stoll(s, &pos, base);
            if (pos != s.size())
                return false;
            out = static_cast<int64_t>(v);
            return true;
        }
        catch (...)
        {
            return false;
        }
    }

    /// Parse a real number string (int or float) into double.
    static inline bool parseRealNumberString(const std::string &raw, double &out)
    {
        int64_t i;
        if (parseIntegerString(raw, i))
        {
            out = static_cast<double>(i);
            return true;
        }

        std::string s = trimStr(raw);
        if (s.empty())
            return false;
        try
        {
            size_t pos = 0;
            double d = std::stod(s, &pos);
            if (pos != s.size())
                return false;
            out = d;
            return true;
        }
        catch (...)
        {
            return false;
        }
    }

    /// Parse complex forms like "i", "3i", "2+3i", "2-3i", "10.11+2i".
    static inline bool parseComplexString(const std::string &raw, XComplex &out)
    {
        std::string s = trimStr(raw);
        if (s == "i" || s == "I")
        {
            out = XComplex{0.0, 1.0};
            return true;
        }
        if (s.size() < 2)
            return false;
        char last = s.back();
        if (last != 'i' && last != 'I')
            return false;

        std::string body = s.substr(0, s.size() - 1);
        if (body.empty())
            return false;

        // Pure imaginary: "3i", "-2.5i", "+i", "-i"
        {
            std::string imagPart = body;
            if (imagPart == "+")
                imagPart = "1";
            else if (imagPart == "-")
                imagPart = "-1";

            double imagOnly = 0.0;
            if (parseRealNumberString(imagPart, imagOnly))
            {
                out = XComplex{0.0, imagOnly};
                return true;
            }
        }

        // Real + imaginary: find split at last +/- not part of exponent.
        size_t splitAt = std::string::npos;
        for (size_t i = 1; i < body.size(); ++i)
        {
            char c = body[i];
            if ((c == '+' || c == '-') && body[i - 1] != 'e' && body[i - 1] != 'E')
                splitAt = i;
        }
        if (splitAt == std::string::npos)
            return false;

        std::string realPart = body.substr(0, splitAt);
        std::string imagPart = body.substr(splitAt);
        if (imagPart == "+")
            imagPart = "1";
        else if (imagPart == "-")
            imagPart = "-1";

        double real = 0.0;
        double imag = 0.0;
        if (!parseRealNumberString(realPart, real) || !parseRealNumberString(imagPart, imag))
            return false;

        out = XComplex{real, imag};
        return true;
    }

    /// Parse number/complex string. Returns int, float, or complex.
    static inline bool parseNumericValue(const std::string &raw, XObject &out)
    {
        XComplex c;
        if (parseComplexString(raw, c))
        {
            out = XObject::makeComplex(c);
            return true;
        }

        int64_t i;
        if (parseIntegerString(raw, i))
        {
            out = XObject::makeInt(i);
            return true;
        }

        double d;
        if (parseRealNumberString(raw, d))
        {
            out = XObject::makeFloat(d);
            return true;
        }

        return false;
    }

    /// Auto-cast a string to the best XObject type
    static inline XObject autocastValue(const std::string &s, int line)
    {
        std::string value = trimStr(s);

        // Boolean
        if (value == "true")
            return XObject::makeBool(true);
        if (value == "false")
            return XObject::makeBool(false);
        if (value == "none")
            return XObject::makeNone();

        // Try int/float/complex
        if (!value.empty() && (value[0] == '-' || value[0] == '+' || value[0] == '.' ||
                               (value[0] >= '0' && value[0] <= '9') || value == "i" || value == "I"))
        {
            XObject numeric;
            if (parseNumericValue(value, numeric))
            {
                return numeric;
            }
        }

        // Try nested container detection: [1,2,3] → list
        if (value.size() >= 2 && value.front() == '[' && value.back() == ']')
        {
            std::string inner = value.substr(1, value.size() - 2);
            auto parts = splitForContainer(inner);
            XList list;
            for (const auto &part : parts)
                list.push_back(autocastValue(part, line));
            return XObject::makeList(std::move(list));
        }

        // Try tuple: (1,2,3)
        if (value.size() >= 2 && value.front() == '(' && value.back() == ')')
        {
            std::string inner = value.substr(1, value.size() - 2);
            auto parts = splitForContainer(inner);
            XTuple tup;
            for (const auto &part : parts)
                tup.push_back(autocastValue(part, line));
            return XObject::makeTuple(std::move(tup));
        }

        // Try map or set: {k: v, ...} or {1,2,3}
        if (value.size() >= 2 && value.front() == '{' && value.back() == '}')
        {
            std::string inner = value.substr(1, value.size() - 2);
            auto parts = splitForContainer(inner);
            auto findTopColon = [](const std::string &p) -> size_t
            {
                int depth = 0;
                char q = '\0';
                for (size_t i = 0; i < p.size(); ++i)
                {
                    char c = p[i];
                    if (q != '\0')
                    {
                        if (c == '\\' && i + 1 < p.size())
                        {
                            ++i;
                            continue;
                        }
                        if (c == q)
                            q = '\0';
                        continue;
                    }
                    if (c == '"' || c == '\'')
                        q = c;
                    else if (c == '[' || c == '(' || c == '{')
                        depth++;
                    else if ((c == ']' || c == ')' || c == '}') && depth > 0)
                        depth--;
                    else if (c == ':' && depth == 0)
                        return i;
                }
                return std::string::npos;
            };
            bool isMapSyntax = !parts.empty() && findTopColon(parts[0]) != std::string::npos;
            if (isMapSyntax)
            {
                XMap map;
                for (const auto &part : parts)
                {
                    size_t colonPos = findTopColon(part);
                    if (colonPos == std::string::npos)
                        throw ConversionError("auto(): invalid map entry '" + part + "'", line);
                    std::string kStr = trimStr(part.substr(0, colonPos));
                    std::string vStr = trimStr(part.substr(colonPos + 1));
                    XObject k = autocastValue(kStr, line);
                    XObject v = autocastValue(vStr, line);
                    if (!isHashable(k))
                        throw HashError("auto() map key must be hashable, got " +
                                            std::string(xtype_name(k.type())),
                                        line);
                    map.set(k, v);
                }
                return XObject::makeMap(std::move(map));
            }
            XSet set;
            for (const auto &part : parts)
            {
                XObject val = autocastValue(part, line);
                if (!isHashable(val))
                    throw HashError("auto() set elements must be hashable, got " +
                                        std::string(xtype_name(val.type())),
                                    line);
                set.add(val);
            }
            return XObject::makeSet(std::move(set));
        }

        // Default: keep as string
        return XObject::makeString(value);
    }

    /// Convert an XObject to a list of elements (for container conversions)
    static inline std::vector<XObject> toElementList(const XObject &obj, int line)
    {
        if (obj.isList())
        {
            auto lk = obj.lock();
            return obj.asList();
        }
        if (obj.isTuple())
        {
            auto &tup = obj.asTuple();
            return std::vector<XObject>(tup.begin(), tup.end());
        }
        if (obj.isSet())
        {
            auto lk = obj.lock();
            return obj.asSet().elements();
        }
        if (obj.isFrozenSet())
            return obj.asFrozenSet().elements();
        if (obj.isString())
        {
            auto parts = splitForContainer(obj.asString());
            std::vector<XObject> result;
            for (const auto &p : parts)
                result.push_back(XObject::makeString(p));
            return result;
        }
        if (obj.isGenerator())
        {
            auto &gen = const_cast<XObject &>(obj).asGeneratorMut();
            std::vector<XObject> result;
            std::vector<std::string> dummyOut;
            while (true)
            {
                XObject val = XObject::makeNone();
                if (gen.state->advance(dummyOut, val))
                    break;
                result.push_back(std::move(val));
            }
            return result;
        }
        // Single value → wrap in a single-element vector
        return {obj};
    }

    /// Smart-cast version: convert elements to best types
    static inline std::vector<XObject> toElementListSmart(const XObject &obj, int line)
    {
        if (obj.isString())
        {
            auto parts = splitForContainer(obj.asString());
            std::vector<XObject> result;
            for (const auto &p : parts)
                result.push_back(autocastValue(p, line));
            return result;
        }
        if (obj.isList())
        {
            std::vector<XObject> result;
            for (const auto &elem : obj.asList())
            {
                if (elem.isString())
                    result.push_back(autocastValue(elem.asString(), line));
                else
                    result.push_back(elem);
            }
            return result;
        }
        if (obj.isTuple())
        {
            std::vector<XObject> result;
            for (const auto &elem : obj.asTuple())
            {
                if (elem.isString())
                    result.push_back(autocastValue(elem.asString(), line));
                else
                    result.push_back(elem);
            }
            return result;
        }
        if (obj.isSet())
        {
            std::vector<XObject> result;
            for (const auto &elem : obj.asSet().elements())
            {
                if (elem.isString())
                    result.push_back(autocastValue(elem.asString(), line));
                else
                    result.push_back(elem);
            }
            return result;
        }
        if (obj.isFrozenSet())
        {
            std::vector<XObject> result;
            for (const auto &elem : obj.asFrozenSet().elements())
            {
                if (elem.isString())
                    result.push_back(autocastValue(elem.asString(), line));
                else
                    result.push_back(elem);
            }
            return result;
        }
        return {obj};
    }

    // ========================================================================
    // Registration
    // ========================================================================

    inline void registerCastingBuiltins(BuiltinTable &t)
    {
        // ---- Capitalized aliases for existing type converters ----

        // Int() — alias for int()
        auto safeDoubleToInt = [](double d, int line) -> int64_t
        {
            if (!std::isfinite(d) || d < -9223372036854775808.0 || d >= 9223372036854775808.0)
                throw ConversionError("cannot convert out-of-range/non-finite float to Int", line);
            return static_cast<int64_t>(d);
        };
        t["Int"] = [safeDoubleToInt](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("Int", 1, (int)args.size(), line);
            if (args[0].isInt())
                return args[0];
            if (args[0].isFloat())
                return XObject::makeInt(safeDoubleToInt(args[0].asFloat(), line));
            if (args[0].isString())
            {
                XObject parsed;
                if (!parseNumericValue(args[0].asString(), parsed))
                    throw ConversionError("cannot convert '" + args[0].asString() + "' to Int", line);
                if (parsed.isInt())
                    return parsed;
                if (parsed.isFloat())
                    return XObject::makeInt(safeDoubleToInt(parsed.asFloat(), line));
                if (parsed.isComplex())
                {
                    if (parsed.asComplex().imag != 0.0)
                        throw ConversionError("cannot convert complex with non-zero imaginary part to Int", line);
                    return XObject::makeInt(safeDoubleToInt(parsed.asComplex().real, line));
                }
                throw ConversionError("cannot convert '" + args[0].asString() + "' to Int", line);
            }
            if (args[0].isBool())
                return XObject::makeInt(args[0].asBool() ? 1 : 0);
            if (args[0].isComplex())
            {
                if (args[0].asComplex().imag != 0.0)
                    throw ConversionError("cannot convert complex with non-zero imaginary part to Int", line);
                return XObject::makeInt(safeDoubleToInt(args[0].asComplex().real, line));
            }
            throw ConversionError("cannot convert " + std::string(xtype_name(args[0].type())) + " to Int", line);
        };

        // Float() — alias for float()
        t["Float"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("Float", 1, (int)args.size(), line);
            if (args[0].isFloat())
                return args[0];
            if (args[0].isInt())
                return XObject::makeFloat(static_cast<double>(args[0].asInt()));
            if (args[0].isString())
            {
                XObject parsed;
                if (!parseNumericValue(args[0].asString(), parsed))
                    throw ConversionError("cannot convert '" + args[0].asString() + "' to Float", line);
                if (parsed.isInt())
                    return XObject::makeFloat(static_cast<double>(parsed.asInt()));
                if (parsed.isFloat())
                    return parsed;
                if (parsed.isComplex())
                {
                    if (parsed.asComplex().imag != 0.0)
                        throw ConversionError("cannot convert complex with non-zero imaginary part to Float", line);
                    return XObject::makeFloat(parsed.asComplex().real);
                }
                throw ConversionError("cannot convert '" + args[0].asString() + "' to Float", line);
            }
            if (args[0].isBool())
                return XObject::makeFloat(args[0].asBool() ? 1.0 : 0.0);
            if (args[0].isComplex())
            {
                if (args[0].asComplex().imag != 0.0)
                    throw ConversionError("cannot convert complex with non-zero imaginary part to Float", line);
                return XObject::makeFloat(args[0].asComplex().real);
            }
            throw ConversionError("cannot convert " + std::string(xtype_name(args[0].type())) + " to Float", line);
        };

        // String() — alias for str()
        t["String"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("String", 1, (int)args.size(), line);
            return XObject::makeString(args[0].toString());
        };

        // Complex() — convert to complex (1 or 2 args)
        t["Complex"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() == 1)
            {
                if (args[0].isComplex())
                    return args[0];
                if (args[0].isNumeric())
                    return XObject::makeComplex(args[0].asNumber(), 0.0);
                if (args[0].isString())
                {
                    // Try parsing complex from string
                    XObject result;
                    if (!parseNumericValue(args[0].asString(), result))
                        throw ConversionError("cannot convert '" + args[0].asString() + "' to Complex", line);
                    if (result.isComplex())
                        return result;
                    if (result.isNumeric())
                        return XObject::makeComplex(result.asNumber(), 0.0);
                    throw ConversionError("cannot convert '" + args[0].asString() + "' to Complex", line);
                }
                if (args[0].isBool())
                    return XObject::makeComplex(args[0].asBool() ? 1.0 : 0.0, 0.0);
                throw ConversionError("cannot convert " + std::string(xtype_name(args[0].type())) + " to Complex", line);
            }
            if (args.size() == 2)
            {
                if (!args[0].isNumber() || !args[1].isNumber())
                    throw TypeError("Complex() expects two numbers (real, imag)", line);
                return XObject::makeComplex(args[0].asNumber(), args[1].asNumber());
            }
            throw ArityError("Complex", 2, (int)args.size(), line);
        };

        // Bool() — convert to bool
        t["Bool"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("Bool", 1, (int)args.size(), line);
            return XObject::makeBool(args[0].truthy());
        };

        // number() — alias for num(), auto-detect int or float from string
        t["number"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("number", 1, (int)args.size(), line);
            if (args[0].isNumber())
                return args[0];
            if (args[0].isComplex())
                return args[0]; // complex is numeric
            if (args[0].isString())
            {
                XObject parsed;
                if (parseNumericValue(args[0].asString(), parsed))
                    return parsed;
                throw ConversionError("cannot convert '" + args[0].asString() + "' to number", line);
            }
            if (args[0].isBool())
                return XObject::makeInt(args[0].asBool() ? 1 : 0);
            throw ConversionError("cannot convert " + std::string(xtype_name(args[0].type())) + " to number", line);
        };

        // auto() — auto-cast to the best type
        t["auto"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("auto", 1, (int)args.size(), line);
            // If already a non-string type, return as-is
            if (!args[0].isString())
                return args[0];
            return autocastValue(args[0].asString(), line);
        };

        // ---- Container casting functions ----

        // List() — convert to list
        t["List"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("List", 1, (int)args.size(), line);
            auto elems = toElementList(args[0], line);
            return XObject::makeList(XList(std::move(elems)));
        };

        // Tuple() — convert to tuple
        t["Tuple"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("Tuple", 1, (int)args.size(), line);
            auto elems = toElementList(args[0], line);
            return XObject::makeTuple(XTuple(std::move(elems)));
        };

        // Set() — convert to set
        t["Set"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("Set", 1, (int)args.size(), line);
            auto elems = toElementList(args[0], line);
            XSet s;
            for (auto &elem : elems)
            {
                if (!isHashable(elem))
                    throw HashError("set elements must be hashable, got " +
                                        std::string(xtype_name(elem.type())),
                                    line);
                s.add(elem);
            }
            return XObject::makeSet(std::move(s));
        };

        // iSet() — convert to immutable/frozen set
        t["iSet"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("iSet", 1, (int)args.size(), line);
            auto elems = toElementList(args[0], line);
            XSet s;
            for (auto &elem : elems)
            {
                if (!isHashable(elem))
                    throw HashError("frozen set elements must be hashable, got " +
                                        std::string(xtype_name(elem.type())),
                                    line);
                s.add(elem);
            }
            return XObject::makeFrozenSet(std::move(s));
        };

        // ---- Smart-cast container functions (auto-cast elements) ----

        // ~List() — convert to list with auto-cast elements
        t["~List"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("~List", 1, (int)args.size(), line);
            auto elems = toElementListSmart(args[0], line);
            return XObject::makeList(XList(std::move(elems)));
        };

        // ~Tuple() — convert to tuple with auto-cast elements
        t["~Tuple"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("~Tuple", 1, (int)args.size(), line);
            auto elems = toElementListSmart(args[0], line);
            return XObject::makeTuple(XTuple(std::move(elems)));
        };

        // ~Set() — convert to set with auto-cast elements
        t["~Set"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("~Set", 1, (int)args.size(), line);
            auto elems = toElementListSmart(args[0], line);
            XSet s;
            for (auto &elem : elems)
            {
                if (!isHashable(elem))
                    throw HashError("set elements must be hashable, got " +
                                        std::string(xtype_name(elem.type())),
                                    line);
                s.add(elem);
            }
            return XObject::makeSet(std::move(s));
        };

        // ~iSet() — convert to frozen set with auto-cast elements
        t["~iSet"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("~iSet", 1, (int)args.size(), line);
            auto elems = toElementListSmart(args[0], line);
            XSet s;
            for (auto &elem : elems)
            {
                if (!isHashable(elem))
                    throw HashError("frozen set elements must be hashable, got " +
                                        std::string(xtype_name(elem.type())),
                                    line);
                s.add(elem);
            }
            return XObject::makeFrozenSet(std::move(s));
        };

        // Map() — convert to map (from map or list/tuple of [k, v] pairs)
        t["Map"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() == 0)
                return XObject::makeMap();
            if (args.size() != 1)
                throw ArityError("Map", 1, (int)args.size(), line);
            if (args[0].isMap())
            {
                auto lk = args[0].lock();
                XMap copy;
                for (auto it = args[0].asMap().begin(); it.valid(); it.next())
                    copy.set(it.key(), it.value());
                return XObject::makeMap(std::move(copy));
            }
            if (args[0].isString())
            {
                if (trimStr(args[0].asString()) == "{}")
                    return XObject::makeMap();
                XObject parsed = autocastValue(args[0].asString(), line);
                if (parsed.isMap())
                    return parsed;
                throw ConversionError("cannot convert '" + args[0].asString() + "' to Map", line);
            }
            if (args[0].isList() || args[0].isTuple())
            {
                auto items = toElementList(args[0], line);
                XMap result;
                for (const auto &item : items)
                {
                    XObject k, v;
                    if (item.isList())
                    {
                        auto lk = item.lock();
                        if (item.asList().size() != 2)
                            throw ConversionError("Map() each entry must be a 2-element pair", line);
                        k = item.asList()[0];
                        v = item.asList()[1];
                    }
                    else if (item.isTuple())
                    {
                        if (item.asTuple().size() != 2)
                            throw ConversionError("Map() each entry must be a 2-element pair", line);
                        k = item.asTuple()[0];
                        v = item.asTuple()[1];
                    }
                    else
                    {
                        throw ConversionError("Map() expects a list of [key, value] pairs", line);
                    }
                    if (!isHashable(k))
                        throw HashError("Map() key must be hashable, got " +
                                            std::string(xtype_name(k.type())),
                                        line);
                    result.set(k, v);
                }
                return XObject::makeMap(std::move(result));
            }
            throw TypeError("Map() expects a map, string, or list of pairs", line);
        };
    }

} // namespace xell
