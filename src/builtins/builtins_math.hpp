#pragma once

// =============================================================================
// Math builtins — floor, ceil, round, abs, mod, pow, sqrt, log, log10,
//                 sin, cos, tan, clamp, random, random_int, random_choice,
//                 is_nan, is_inf, to_int, to_float, hex, bin,
//                 PI, E, INF
// =============================================================================

#include "../common/platform_compat.hpp"
#include "builtin_registry.hpp"
#include <cctype>
#include <cmath>
#include <complex>
#include <random>
#include <sstream>
#include <iomanip>
#include <bitset>

namespace xell
{

    inline int64_t safeDoubleToInt64(double d, const char *fnName, int line)
    {
        if (!std::isfinite(d) || d < -9223372036854775808.0 || d >= 9223372036854775808.0)
            throw ConversionError(std::string(fnName) + "() float out of int64 range or non-finite", line);
        return static_cast<int64_t>(d);
    }

    inline int64_t parseStrictIntString(const std::string &s, const char *fnName, int line)
    {
        if (s.empty())
            throw ConversionError(std::string(fnName) + "(): cannot convert '' to int", line);
        size_t i = 0;
        if (s[i] == '+' || s[i] == '-')
            i++;
        if (i >= s.size())
            throw ConversionError(std::string(fnName) + "(): cannot convert '" + s + "' to int", line);
        for (size_t j = i; j < s.size(); j++)
        {
            if (s[j] < '0' || s[j] > '9')
                throw ConversionError(std::string(fnName) + "(): cannot convert '" + s + "' to int", line);
        }
        try
        {
            size_t pos = 0;
            int64_t val = std::stoll(s, &pos, 10);
            if (pos != s.size())
                throw ConversionError(std::string(fnName) + "(): cannot convert '" + s + "' to int", line);
            return val;
        }
        catch (const ConversionError &)
        {
            throw;
        }
        catch (...)
        {
            throw ConversionError(std::string(fnName) + "(): cannot convert '" + s + "' to int", line);
        }
    }

    inline double parseStrictFloatString(const std::string &s, const char *fnName, int line)
    {
        if (s.empty())
            throw ConversionError(std::string(fnName) + "(): cannot convert '' to float", line);
        for (unsigned char c : s)
        {
            if (std::isspace(c))
                throw ConversionError(std::string(fnName) + "(): cannot convert '" + s + "' to float", line);
        }
        size_t start = (s[0] == '+' || s[0] == '-') ? 1 : 0;
        if (start >= s.size())
            throw ConversionError(std::string(fnName) + "(): cannot convert '" + s + "' to float", line);
        if (s.size() - start >= 2 && s[start] == '0' && (s[start + 1] == 'x' || s[start + 1] == 'X'))
            throw ConversionError(std::string(fnName) + "(): cannot convert '" + s + "' to float", line);
        std::string lower;
        lower.reserve(s.size() - start);
        for (size_t i = start; i < s.size(); i++)
            lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(s[i]))));
        if (lower == "inf" || lower == "infinity" || lower.rfind("nan", 0) == 0)
            throw ConversionError(std::string(fnName) + "(): cannot convert '" + s + "' to float", line);
        try
        {
            size_t pos = 0;
            double val = std::stod(s, &pos);
            if (pos != s.size() || !std::isfinite(val))
                throw ConversionError(std::string(fnName) + "(): cannot convert '" + s + "' to float", line);
            return val;
        }
        catch (const ConversionError &)
        {
            throw;
        }
        catch (...)
        {
            throw ConversionError(std::string(fnName) + "(): cannot convert '" + s + "' to float", line);
        }
    }

    inline std::mt19937 &getMathRng()
    {
        static thread_local std::mt19937 rng(std::random_device{}());
        return rng;
    }

    inline void registerMathBuiltins(BuiltinTable &t)
    {
        t["floor"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("floor", 1, (int)args.size(), line);
            if (args[0].isInt())
                return args[0];
            if (!args[0].isNumber())
                throw TypeError("floor() expects a number", line);
            return XObject::makeInt(safeDoubleToInt64(std::floor(args[0].asNumber()), "floor", line));
        };

        t["ceil"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("ceil", 1, (int)args.size(), line);
            if (args[0].isInt())
                return args[0];
            if (!args[0].isNumber())
                throw TypeError("ceil() expects a number", line);
            return XObject::makeInt(safeDoubleToInt64(std::ceil(args[0].asNumber()), "ceil", line));
        };

        // round(x) or round(x, n) — round to n decimal places (half away from zero)
        t["round"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 1 || args.size() > 2)
                throw ArityError("round", args.size() > 2 ? 2 : 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("round() expects a number", line);
            if (args.size() == 1)
            {
                if (args[0].isInt())
                    return args[0];
                return XObject::makeInt(safeDoubleToInt64(std::round(args[0].asNumber()), "round", line));
            }
            // round(x, n) — round to n decimal places
            if (!args[1].isInt())
                throw TypeError("round() precision must be an integer", line);
            int64_t n = args[1].asInt();
            if (args[0].isInt() && n >= 0)
                return args[0];
            double val = args[0].asNumber();
            if (!std::isfinite(val))
                return args[0];
            if (n > 300)
                return args[0];
            if (n < -300)
                return args[0].isInt() ? XObject::makeInt(0) : XObject::makeFloat(0.0);
            double factor = std::pow(10.0, static_cast<double>(n));
            double scaled = val * factor;
            if (!std::isfinite(scaled))
                return XObject::makeFloat(val);
            return XObject::makeFloat(std::round(scaled) / factor);
        };

        t["abs"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("abs", 1, (int)args.size(), line);
            if (args[0].isInt())
            {
                int64_t val = args[0].asInt();
                if (val == std::numeric_limits<int64_t>::min())
                    return XObject::makeFloat(9223372036854775808.0);
                return XObject::makeInt(val < 0 ? -val : val);
            }
            if (args[0].isFloat())
                return XObject::makeFloat(std::fabs(args[0].asFloat()));
            if (args[0].isComplex())
                return XObject::makeFloat(args[0].asComplex().magnitude());
            throw TypeError("abs() expects a number", line);
        };

        t["mod"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("mod", 2, (int)args.size(), line);
            if (!args[0].isNumber() || !args[1].isNumber())
                throw TypeError("mod() expects two numbers", line);
            if (args[0].isInt() && args[1].isInt())
            {
                int64_t a = args[0].asInt();
                int64_t b = args[1].asInt();
                if (b == 0)
                    throw DivisionByZeroError(line);
                if (b == -1)
                    return XObject::makeInt(0);
                return XObject::makeInt(a % b);
            }
            double b = args[1].asNumber();
            if (b == 0.0)
                throw DivisionByZeroError(line);
            return XObject::makeFloat(std::fmod(args[0].asNumber(), b));
        };

        t["pow"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("pow", 2, (int)args.size(), line);
            if (args[0].isComplex() || args[1].isComplex())
            {
                if ((!args[0].isNumber() && !args[0].isComplex()) ||
                    (!args[1].isNumber() && !args[1].isComplex()))
                    throw TypeError("pow() expects two numbers or complex values", line);
                auto toC = [](const XObject &o) -> std::complex<double>
                {
                    if (o.isComplex())
                        return {o.asComplex().real, o.asComplex().imag};
                    return {o.asNumber(), 0.0};
                };
                auto res = std::pow(toC(args[0]), toC(args[1]));
                return XObject::makeComplex(res.real(), res.imag());
            }
            if (!args[0].isNumber() || !args[1].isNumber())
                throw TypeError("pow() expects two numbers", line);
            // If both are int and exponent >= 0, use exponentiation by squaring
            if (args[0].isInt() && args[1].isInt() && args[1].asInt() >= 0)
            {
                int64_t base = args[0].asInt(), exp = args[1].asInt();
                if (exp == 0)
                    return XObject::makeInt(1);
                if (base == 0)
                    return XObject::makeInt(0);
                if (base == 1)
                    return XObject::makeInt(1);
                if (base == -1)
                    return XObject::makeInt((exp % 2 == 0) ? 1 : -1);
                int64_t result = 1;
                int64_t cur = base;
                int64_t e = exp;
                while (e > 0)
                {
                    if (e & 1)
                    {
                        if (xell::checkedMul(result, cur, &result))
                            return XObject::makeFloat(std::pow(static_cast<double>(base), static_cast<double>(exp)));
                    }
                    e >>= 1;
                    if (e > 0)
                    {
                        if (xell::checkedMul(cur, cur, &cur))
                            return XObject::makeFloat(std::pow(static_cast<double>(base), static_cast<double>(exp)));
                    }
                }
                return XObject::makeInt(result);
            }
            return XObject::makeFloat(std::pow(args[0].asNumber(), args[1].asNumber()));
        };

        t["sqrt"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("sqrt", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("sqrt() expects a number", line);
            double val = args[0].asNumber();
            if (std::isnan(val))
                throw ValueError("sqrt() domain error: argument is NaN", line);
            if (val < 0.0)
                return XObject::makeComplex(0.0, std::sqrt(-val));
            return XObject::makeFloat(std::sqrt(val));
        };

        // log(x) — natural logarithm
        t["log"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("log", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("log() expects a number", line);
            double val = args[0].asNumber();
            if (std::isnan(val) || val <= 0.0)
                throw ValueError("log() domain error: argument must be positive", line);
            return XObject::makeFloat(std::log(val));
        };

        // log10(x) — base-10 logarithm
        t["log10"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("log10", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("log10() expects a number", line);
            double val = args[0].asNumber();
            if (std::isnan(val) || val <= 0.0)
                throw ValueError("log10() domain error: argument must be positive", line);
            return XObject::makeFloat(std::log10(val));
        };

        // sin(x) — sine in radians
        t["sin"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("sin", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("sin() expects a number", line);
            return XObject::makeFloat(std::sin(args[0].asNumber()));
        };

        // cos(x) — cosine in radians
        t["cos"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("cos", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("cos() expects a number", line);
            return XObject::makeFloat(std::cos(args[0].asNumber()));
        };

        // tan(x) — tangent in radians
        t["tan"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("tan", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("tan() expects a number", line);
            return XObject::makeFloat(std::tan(args[0].asNumber()));
        };

        // ---- Reciprocal trig ----

        // cot(x) — cotangent = 1/tan(x)
        t["cot"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("cot", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("cot() expects a number", line);
            double tanVal = std::tan(args[0].asNumber());
            if (tanVal == 0.0)
                throw DivisionByZeroError(line);
            return XObject::makeFloat(1.0 / tanVal);
        };

        // sec(x) — secant = 1/cos(x)
        t["sec"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("sec", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("sec() expects a number", line);
            double cosVal = std::cos(args[0].asNumber());
            if (cosVal == 0.0)
                throw DivisionByZeroError(line);
            return XObject::makeFloat(1.0 / cosVal);
        };

        // csc(x) — cosecant = 1/sin(x)
        t["csc"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("csc", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("csc() expects a number", line);
            double sinVal = std::sin(args[0].asNumber());
            if (sinVal == 0.0)
                throw DivisionByZeroError(line);
            return XObject::makeFloat(1.0 / sinVal);
        };

        // ---- Inverse trig ----

        // asin(x) — arc sine
        t["asin"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("asin", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("asin() expects a number", line);
            double val = args[0].asNumber();
            if (std::isnan(val) || val < -1.0 || val > 1.0)
                throw ValueError("asin() domain error: argument must be in [-1, 1]", line);
            return XObject::makeFloat(std::asin(val));
        };

        // acos(x) — arc cosine
        t["acos"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("acos", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("acos() expects a number", line);
            double val = args[0].asNumber();
            if (std::isnan(val) || val < -1.0 || val > 1.0)
                throw ValueError("acos() domain error: argument must be in [-1, 1]", line);
            return XObject::makeFloat(std::acos(val));
        };

        // atan(x) — arc tangent
        t["atan"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("atan", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("atan() expects a number", line);
            return XObject::makeFloat(std::atan(args[0].asNumber()));
        };

        // atan2(y, x) — two-argument arc tangent
        t["atan2"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("atan2", 2, (int)args.size(), line);
            if (!args[0].isNumber() || !args[1].isNumber())
                throw TypeError("atan2() expects two numbers", line);
            return XObject::makeFloat(std::atan2(args[0].asNumber(), args[1].asNumber()));
        };

        // acot(x) — arc cotangent = atan(1/x)
        t["acot"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("acot", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("acot() expects a number", line);
            double val = args[0].asNumber();
            if (val == 0.0)
                return XObject::makeFloat(std::atan(1.0) * 2.0); // PI/2
            return XObject::makeFloat(std::atan(1.0 / val));
        };

        // asec(x) — arc secant = acos(1/x)
        t["asec"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("asec", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("asec() expects a number", line);
            double val = args[0].asNumber();
            if (std::isnan(val) || (val > -1.0 && val < 1.0))
                throw ValueError("asec() domain error: |x| must be >= 1", line);
            return XObject::makeFloat(std::acos(1.0 / val));
        };

        // acsc(x) — arc cosecant = asin(1/x)
        t["acsc"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("acsc", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("acsc() expects a number", line);
            double val = args[0].asNumber();
            if (std::isnan(val) || (val > -1.0 && val < 1.0))
                throw ValueError("acsc() domain error: |x| must be >= 1", line);
            return XObject::makeFloat(std::asin(1.0 / val));
        };

        // ---- Hyperbolic ----

        // sinh(x) — hyperbolic sine
        t["sinh"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("sinh", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("sinh() expects a number", line);
            return XObject::makeFloat(std::sinh(args[0].asNumber()));
        };

        // cosh(x) — hyperbolic cosine
        t["cosh"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("cosh", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("cosh() expects a number", line);
            return XObject::makeFloat(std::cosh(args[0].asNumber()));
        };

        // tanh(x) — hyperbolic tangent
        t["tanh"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("tanh", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("tanh() expects a number", line);
            return XObject::makeFloat(std::tanh(args[0].asNumber()));
        };

        // coth(x) — hyperbolic cotangent = 1/tanh(x)
        t["coth"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("coth", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("coth() expects a number", line);
            double tanhVal = std::tanh(args[0].asNumber());
            if (tanhVal == 0.0)
                throw DivisionByZeroError(line);
            return XObject::makeFloat(1.0 / tanhVal);
        };

        // sech(x) — hyperbolic secant = 1/cosh(x)
        t["sech"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("sech", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("sech() expects a number", line);
            return XObject::makeFloat(1.0 / std::cosh(args[0].asNumber()));
        };

        // csch(x) — hyperbolic cosecant = 1/sinh(x)
        t["csch"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("csch", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("csch() expects a number", line);
            double sinhVal = std::sinh(args[0].asNumber());
            if (sinhVal == 0.0)
                throw DivisionByZeroError(line);
            return XObject::makeFloat(1.0 / sinhVal);
        };

        // ---- Inverse hyperbolic ----

        // asinh(x) — inverse hyperbolic sine
        t["asinh"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("asinh", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("asinh() expects a number", line);
            return XObject::makeFloat(std::asinh(args[0].asNumber()));
        };

        // acosh(x) — inverse hyperbolic cosine
        t["acosh"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("acosh", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("acosh() expects a number", line);
            double val = args[0].asNumber();
            if (std::isnan(val) || val < 1.0)
                throw ValueError("acosh() domain error: argument must be >= 1", line);
            return XObject::makeFloat(std::acosh(val));
        };

        // atanh(x) — inverse hyperbolic tangent
        t["atanh"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("atanh", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("atanh() expects a number", line);
            double val = args[0].asNumber();
            if (std::isnan(val) || val <= -1.0 || val >= 1.0)
                throw ValueError("atanh() domain error: argument must be in (-1, 1)", line);
            return XObject::makeFloat(std::atanh(val));
        };

        // acoth(x) — inverse hyperbolic cotangent = atanh(1/x)
        t["acoth"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("acoth", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("acoth() expects a number", line);
            double val = args[0].asNumber();
            if (std::isnan(val) || (val >= -1.0 && val <= 1.0))
                throw ValueError("acoth() domain error: |x| must be > 1", line);
            return XObject::makeFloat(std::atanh(1.0 / val));
        };

        // asech(x) — inverse hyperbolic secant = acosh(1/x)
        t["asech"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("asech", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("asech() expects a number", line);
            double val = args[0].asNumber();
            if (std::isnan(val) || val <= 0.0 || val > 1.0)
                throw ValueError("asech() domain error: argument must be in (0, 1]", line);
            return XObject::makeFloat(std::acosh(1.0 / val));
        };

        // acsch(x) — inverse hyperbolic cosecant = asinh(1/x)
        t["acsch"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("acsch", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("acsch() expects a number", line);
            double val = args[0].asNumber();
            if (val == 0.0)
                throw DivisionByZeroError(line);
            return XObject::makeFloat(std::asinh(1.0 / val));
        };

        // clamp(x, lo, hi) — constrain between lo and hi
        t["clamp"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 3)
                throw ArityError("clamp", 3, (int)args.size(), line);
            if (!args[0].isNumber() || !args[1].isNumber() || !args[2].isNumber())
                throw TypeError("clamp() expects three numbers", line);
            if (args[0].isInt() && args[1].isInt() && args[2].isInt())
            {
                int64_t x = args[0].asInt();
                int64_t lo = args[1].asInt();
                int64_t hi = args[2].asInt();
                if (lo > hi)
                    throw ValueError("clamp() lower bound must be <= upper bound", line);
                if (x < lo)
                    return args[1];
                if (x > hi)
                    return args[2];
                return args[0];
            }
            double x = args[0].asNumber();
            double lo = args[1].asNumber();
            double hi = args[2].asNumber();
            if (std::isnan(x) || std::isnan(lo) || std::isnan(hi))
                throw ValueError("clamp() cannot operate on NaN", line);
            if (lo > hi)
                throw ValueError("clamp() lower bound must be <= upper bound", line);
            if (x < lo)
                return args[1];
            if (x > hi)
                return args[2];
            return args[0];
        };

        // random() → random float 0.0–1.0
        t["random"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 0)
                throw ArityError("random", 0, (int)args.size(), line);
            std::uniform_real_distribution<double> dist(0.0, 1.0);
            return XObject::makeFloat(dist(getMathRng()));
        };

        // random_int(a, b) → random integer between a and b (inclusive)
        t["random_int"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("random_int", 2, (int)args.size(), line);
            if (!args[0].isNumber() || !args[1].isNumber())
                throw TypeError("random_int() expects two numbers", line);
            int64_t a = args[0].isInt() ? args[0].asInt() : safeDoubleToInt64(args[0].asFloat(), "random_int", line);
            int64_t b = args[1].isInt() ? args[1].asInt() : safeDoubleToInt64(args[1].asFloat(), "random_int", line);
            std::uniform_int_distribution<int64_t> dist(std::min(a, b), std::max(a, b));
            return XObject::makeInt(dist(getMathRng()));
        };

        // random_choice(list) → pick random item from list
        t["random_choice"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("random_choice", 1, (int)args.size(), line);
            if (!args[0].isList())
                throw TypeError("random_choice() expects a list", line);
            const auto &list = args[0].asList();
            if (list.empty())
                throw IndexError("random_choice() on empty list", line);
            std::uniform_int_distribution<size_t> dist(0, list.size() - 1);
            return list[dist(getMathRng())];
        };

        // is_nan(x) → bool
        t["is_nan"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("is_nan", 1, (int)args.size(), line);
            if (args[0].isFloat())
                return XObject::makeBool(std::isnan(args[0].asFloat()));
            if (args[0].isInt())
                return XObject::makeBool(false);
            throw TypeError("is_nan() expects a number", line);
        };

        // is_inf(x) → bool
        t["is_inf"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("is_inf", 1, (int)args.size(), line);
            if (args[0].isFloat())
                return XObject::makeBool(std::isinf(args[0].asFloat()));
            if (args[0].isInt())
                return XObject::makeBool(false);
            throw TypeError("is_inf() expects a number", line);
        };

        // to_int(x) — truncate to integer (alias for int())
        t["to_int"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("to_int", 1, (int)args.size(), line);
            if (args[0].isInt())
                return args[0];
            if (args[0].isFloat())
                return XObject::makeInt(safeDoubleToInt64(args[0].asFloat(), "to_int", line));
            if (args[0].isString())
                return XObject::makeInt(parseStrictIntString(args[0].asString(), "to_int", line));
            if (args[0].isBool())
                return XObject::makeInt(args[0].asBool() ? 1 : 0);
            throw ConversionError("cannot convert " + std::string(xtype_name(args[0].type())) + " to int", line);
        };

        // to_float(x) — parse as float
        t["to_float"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("to_float", 1, (int)args.size(), line);
            if (args[0].isFloat())
                return args[0];
            if (args[0].isInt())
                return XObject::makeFloat(static_cast<double>(args[0].asInt()));
            if (args[0].isString())
                return XObject::makeFloat(parseStrictFloatString(args[0].asString(), "to_float", line));
            if (args[0].isBool())
                return XObject::makeFloat(args[0].asBool() ? 1.0 : 0.0);
            throw ConversionError("cannot convert " + std::string(xtype_name(args[0].type())) + " to float", line);
        };

        auto formatIntBase = [](int64_t val, std::ios_base &(*baseFmt)(std::ios_base &)) -> std::string
        {
            std::ostringstream oss;
            if (val < 0)
            {
                uint64_t uval = -static_cast<uint64_t>(val);
                oss << "-" << baseFmt << uval;
            }
            else
                oss << baseFmt << val;
            return oss.str();
        };

        // hex(n) → string — integer to hex string (no prefix)
        t["hex"] = [formatIntBase](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("hex", 1, (int)args.size(), line);
            if (!args[0].isInt())
                throw TypeError("hex() expects an integer", line);
            return XObject::makeString(formatIntBase(args[0].asInt(), std::hex));
        };

        // bin(n) → string — integer to binary string (no prefix)
        t["bin"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("bin", 1, (int)args.size(), line);
            if (!args[0].isInt())
                throw TypeError("bin() expects an integer", line);
            int64_t val = args[0].asInt();
            if (val == 0)
                return XObject::makeString("0");
            bool negative = val < 0;
            uint64_t uval = negative ? -static_cast<uint64_t>(val) : static_cast<uint64_t>(val);
            std::string result;
            while (uval > 0)
            {
                result = (char)('0' + (uval & 1)) + result;
                uval >>= 1;
            }
            if (negative)
                result = "-" + result;
            return XObject::makeString(std::move(result));
        };

        // log2(x) — logarithm base 2
        t["log2"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("log2", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("log2() expects a number", line);
            double val = args[0].asNumber();
            if (std::isnan(val) || val <= 0)
                throw ValueError("log2() requires positive argument", line);
            return XObject::makeFloat(std::log2(val));
        };

        // factorial(n) — n!
        t["factorial"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("factorial", 1, (int)args.size(), line);
            if (!args[0].isInt())
                throw TypeError("factorial() expects an integer", line);
            int64_t n = args[0].asInt();
            if (n < 0)
                throw ValueError("factorial() requires non-negative argument", line);
            if (n > 20)
                throw ValueError("factorial() overflow for n > 20", line);
            int64_t result = 1;
            for (int64_t i = 2; i <= n; i++)
                result *= i;
            return XObject::makeInt(result);
        };

        // gcd(a, b) — greatest common divisor
        t["gcd"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("gcd", 2, (int)args.size(), line);
            if (!args[0].isInt() || !args[1].isInt())
                throw TypeError("gcd() expects two integers", line);
            int64_t sa = args[0].asInt(), sb = args[1].asInt();
            uint64_t a = sa < 0 ? -static_cast<uint64_t>(sa) : static_cast<uint64_t>(sa);
            uint64_t b = sb < 0 ? -static_cast<uint64_t>(sb) : static_cast<uint64_t>(sb);
            while (b != 0)
            {
                uint64_t temp = b;
                b = a % b;
                a = temp;
            }
            if (a > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()))
                throw ValueError("gcd() integer overflow", line);
            return XObject::makeInt(static_cast<int64_t>(a));
        };

        // lcm(a, b) — least common multiple
        t["lcm"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("lcm", 2, (int)args.size(), line);
            if (!args[0].isInt() || !args[1].isInt())
                throw TypeError("lcm() expects two integers", line);
            int64_t sa = args[0].asInt(), sb = args[1].asInt();
            uint64_t a = sa < 0 ? -static_cast<uint64_t>(sa) : static_cast<uint64_t>(sa);
            uint64_t b = sb < 0 ? -static_cast<uint64_t>(sb) : static_cast<uint64_t>(sb);
            if (a == 0 || b == 0)
                return XObject::makeInt(0);
            uint64_t orig_a = a, orig_b = b;
            while (b != 0)
            {
                uint64_t temp = b;
                b = a % b;
                a = temp;
            }
            uint64_t q = orig_a / a;
            uint64_t prod = 0;
            if (xell::checkedMul(q, orig_b, &prod) || prod > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()))
                throw ValueError("lcm() integer overflow", line);
            return XObject::makeInt(static_cast<int64_t>(prod));
        };

        // exp(x) → e^x
        t["exp"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("exp", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("exp() expects a number", line);
            return XObject::makeFloat(std::exp(args[0].asNumber()));
        };

        // radians(deg) → degrees to radians
        t["radians"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("radians", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("radians() expects a number", line);
            constexpr double pi = 3.14159265358979323846;
            return XObject::makeFloat(args[0].asNumber() * (pi / 180.0));
        };

        // degrees(rad) → radians to degrees
        t["degrees"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("degrees", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("degrees() expects a number", line);
            constexpr double pi = 3.14159265358979323846;
            return XObject::makeFloat(args[0].asNumber() * (180.0 / pi));
        };

        // sign(x) → -1, 0, or 1
        t["sign"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("sign", 1, (int)args.size(), line);
            if (args[0].isInt())
            {
                int64_t v = args[0].asInt();
                return XObject::makeInt(v > 0 ? 1 : (v < 0 ? -1 : 0));
            }
            if (args[0].isFloat())
            {
                double d = args[0].asFloat();
                if (std::isnan(d))
                    return XObject::makeFloat(d);
                return XObject::makeFloat(d > 0.0 ? 1.0 : (d < 0.0 ? -1.0 : 0.0));
            }
            throw TypeError("sign() expects a number", line);
        };

        // trunc(x) → truncate toward zero as int
        t["trunc"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("trunc", 1, (int)args.size(), line);
            if (args[0].isInt())
                return args[0];
            if (!args[0].isNumber())
                throw TypeError("trunc() expects a number", line);
            return XObject::makeInt(safeDoubleToInt64(std::trunc(args[0].asNumber()), "trunc", line));
        };

        // hypot(x, y) → sqrt(x^2 + y^2) without intermediate overflow
        t["hypot"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("hypot", 2, (int)args.size(), line);
            if (!args[0].isNumber() || !args[1].isNumber())
                throw TypeError("hypot() expects two numbers", line);
            return XObject::makeFloat(std::hypot(args[0].asNumber(), args[1].asNumber()));
        };

        // is_finite(x) → bool
        t["is_finite"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("is_finite", 1, (int)args.size(), line);
            if (args[0].isInt())
                return XObject::makeBool(true);
            if (args[0].isFloat())
                return XObject::makeBool(std::isfinite(args[0].asFloat()));
            throw TypeError("is_finite() expects a number", line);
        };

        // oct(n) → octal string (no prefix, matches hex/bin)
        t["oct"] = [formatIntBase](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("oct", 1, (int)args.size(), line);
            if (!args[0].isInt())
                throw TypeError("oct() expects an integer", line);
            return XObject::makeString(formatIntBase(args[0].asInt(), std::oct));
        };

        // random_seed(s) → seed the RNG for current thread
        t["random_seed"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("random_seed", 1, (int)args.size(), line);
            if (!args[0].isInt())
                throw TypeError("random_seed() expects an integer seed", line);
            uint64_t s = static_cast<uint64_t>(args[0].asInt());
            getMathRng().seed(static_cast<uint32_t>(s ^ (s >> 32)));
            return XObject::makeNone();
        };

        // shuffle(list) → shuffle list in-place, returns none
        t["shuffle"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("shuffle", 1, (int)args.size(), line);
            if (!args[0].isList())
                throw TypeError("shuffle() expects a list", line);
            auto lk = args[0].lock();
            auto &lst = args[0].asListMut();
            std::shuffle(lst.begin(), lst.end(), getMathRng());
            return XObject::makeNone();
        };

        // sample(list, k) → k unique random elements from list
        t["sample"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("sample", 2, (int)args.size(), line);
            if (!args[0].isList())
                throw TypeError("sample() expects a list as first argument", line);
            if (!args[1].isInt())
                throw TypeError("sample() k must be an integer", line);
            int64_t k = args[1].asInt();
            XList copy;
            {
                auto lk = args[0].lock();
                copy = args[0].asList();
            }
            if (k < 0 || static_cast<size_t>(k) > copy.size())
                throw ValueError("sample() k out of range (0.." + std::to_string(copy.size()) + ")", line);
            std::shuffle(copy.begin(), copy.end(), getMathRng());
            copy.resize(static_cast<size_t>(k));
            return XObject::makeList(std::move(copy));
        };
    }

} // namespace xell
