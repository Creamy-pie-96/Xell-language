#pragma once

// =============================================================================
// Type builtins — type, str, int, float, num, complex, real, imag, conjugate
// =============================================================================

#include "builtin_registry.hpp"
#include "builtins_math.hpp"
#include <cmath>

namespace xell
{

    inline void registerTypeBuiltins(BuiltinTable &t)
    {
        t["type"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("type", 1, (int)args.size(), line);
            // For instances, return the struct/class name instead of "instance"
            if (args[0].isInstance())
                return XObject::makeString(args[0].asInstance().typeName);
            if (args[0].isStructDef())
            {
                const XStructDef &def = args[0].asStructDef();
                return XObject::makeString(def.isClass ? "class" : "struct");
            }
            return XObject::makeString(xtype_name(args[0].type()));
        };

        // typeof is an alias for type
        t["typeof"] = t["type"];

        t["str"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("str", 1, (int)args.size(), line);
            return XObject::makeString(args[0].toString());
        };

        // int() — convert to integer
        t["int"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("int", 1, (int)args.size(), line);
            if (args[0].isInt())
                return args[0];
            if (args[0].isFloat())
                return XObject::makeInt(safeDoubleToInt64(args[0].asFloat(), "int", line));
            if (args[0].isString())
                return XObject::makeInt(parseStrictIntString(args[0].asString(), "int", line));
            if (args[0].isBool())
                return XObject::makeInt(args[0].asBool() ? 1 : 0);
            throw ConversionError("cannot convert " + std::string(xtype_name(args[0].type())) + " to int", line);
        };

        // float() — convert to float
        t["float"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("float", 1, (int)args.size(), line);
            if (args[0].isFloat())
                return args[0];
            if (args[0].isInt())
                return XObject::makeFloat(static_cast<double>(args[0].asInt()));
            if (args[0].isString())
                return XObject::makeFloat(parseStrictFloatString(args[0].asString(), "float", line));
            if (args[0].isBool())
                return XObject::makeFloat(args[0].asBool() ? 1.0 : 0.0);
            throw ConversionError("cannot convert " + std::string(xtype_name(args[0].type())) + " to float", line);
        };

        // num() — backward compat: converts to float (same as float())
        t["num"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("num", 1, (int)args.size(), line);
            if (args[0].isNumber())
                return args[0];
            if (args[0].isString())
            {
                const std::string &s = args[0].asString();
                if (s.find('.') == std::string::npos &&
                    s.find('e') == std::string::npos &&
                    s.find('E') == std::string::npos)
                {
                    return XObject::makeInt(parseStrictIntString(s, "num", line));
                }
                return XObject::makeFloat(parseStrictFloatString(s, "num", line));
            }
            if (args[0].isBool())
                return XObject::makeInt(args[0].asBool() ? 1 : 0);
            throw ConversionError("cannot convert " + std::string(xtype_name(args[0].type())) + " to number", line);
        };

        // complex(real, imag) — create a complex number
        t["complex"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() == 1)
            {
                // complex(num) → complex with imag=0
                if (!args[0].isNumeric())
                    throw TypeError("complex() expects a number", line);
                if (args[0].isComplex())
                    return args[0];
                return XObject::makeComplex(args[0].asNumber(), 0.0);
            }
            if (args.size() == 2)
            {
                if (!args[0].isNumber() || !args[1].isNumber())
                    throw TypeError("complex() expects two numbers (real, imag)", line);
                return XObject::makeComplex(args[0].asNumber(), args[1].asNumber());
            }
            throw ArityError("complex", 2, (int)args.size(), line);
        };

        // real(complex) — get real part
        t["real"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("real", 1, (int)args.size(), line);
            if (args[0].isComplex())
                return XObject::makeFloat(args[0].asComplex().real);
            if (args[0].isNumber())
                return XObject::makeFloat(args[0].asNumber());
            throw TypeError("real() expects a number or complex", line);
        };

        // imag(complex) — get imaginary part
        t["imag"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("imag", 1, (int)args.size(), line);
            if (args[0].isComplex())
                return XObject::makeFloat(args[0].asComplex().imag);
            if (args[0].isNumber())
                return XObject::makeFloat(0.0);
            throw TypeError("imag() expects a number or complex", line);
        };

        // conjugate(complex) — complex conjugate
        t["conjugate"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("conjugate", 1, (int)args.size(), line);
            if (args[0].isComplex())
                return XObject::makeComplex(args[0].asComplex().conjugate());
            if (args[0].isNumber())
                return XObject::makeFloat(args[0].asNumber()); // conjugate of real = itself
            throw TypeError("conjugate() expects a number or complex", line);
        };

        // magnitude(complex) — absolute value / magnitude
        t["magnitude"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("magnitude", 1, (int)args.size(), line);
            if (args[0].isComplex())
                return XObject::makeFloat(args[0].asComplex().magnitude());
            if (args[0].isNumber())
                return XObject::makeFloat(std::fabs(args[0].asNumber()));
            throw TypeError("magnitude() expects a number or complex", line);
        };
    }

} // namespace xell
