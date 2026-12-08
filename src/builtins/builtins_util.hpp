#pragma once

// =============================================================================
// Utility builtins — assert, format
// =============================================================================

#include "builtin_registry.hpp"
#include <sstream>
#include <iomanip>
#include <cmath>
#include <unordered_set>

namespace xell
{

    inline std::string applyFormatSpec(const XObject &val, const std::string &fmtPart, int line)
    {
        if (fmtPart.empty())
            return val.toString();

        size_t idx = 0;
        char fill = ' ';
        char align = '>';
        int width = 0;
        int precision = -1;
        char type = '\0';

        if (fmtPart.size() >= 2 &&
            (fmtPart[1] == '<' || fmtPart[1] == '>' || fmtPart[1] == '^'))
        {
            fill = fmtPart[0];
            align = fmtPart[1];
            idx = 2;
        }
        else if (!fmtPart.empty() &&
                 (fmtPart[0] == '<' || fmtPart[0] == '>' || fmtPart[0] == '^'))
        {
            align = fmtPart[0];
            idx = 1;
        }

        bool zeroPad = false;
        if (idx == 0 && idx < fmtPart.size() && fmtPart[idx] == '0')
        {
            zeroPad = true;
            fill = '0';
            align = '>';
        }

        while (idx < fmtPart.size() && std::isdigit((unsigned char)fmtPart[idx]))
        {
            if (width > 100000)
                throw ValueError("format width too large in '" + fmtPart + "'", line);
            width = width * 10 + (fmtPart[idx] - '0');
            idx++;
        }

        if (idx < fmtPart.size() && fmtPart[idx] == '.')
        {
            idx++;
            precision = 0;
            while (idx < fmtPart.size() && std::isdigit((unsigned char)fmtPart[idx]))
            {
                if (precision > 10000)
                    throw ValueError("format precision too large in '" + fmtPart + "'", line);
                precision = precision * 10 + (fmtPart[idx] - '0');
                idx++;
            }
        }

        if (idx < fmtPart.size())
            type = fmtPart[idx++];

        if (idx != fmtPart.size())
            throw ValueError("invalid format specifier '" + fmtPart + "'", line);

        std::string rendered;

        if (type == 'd' || type == 'i')
        {
            if (!val.isNumeric() || val.isComplex())
                throw TypeError("integer format specifier requires an int or float", line);
            if (val.isInt())
            {
                rendered = std::to_string(val.asInt());
            }
            else
            {
                double d = val.asFloat();
                if (!std::isfinite(d) || d < -9223372036854775808.0 || d >= 9223372036854775808.0)
                    throw ValueError("format() float out of int64 range for :d/:i", line);
                rendered = std::to_string(static_cast<int64_t>(d));
            }
        }
        else if (type == 'f' || (type == '\0' && precision >= 0 && val.isNumeric()))
        {
            if (!val.isNumeric())
                throw TypeError("float format specifier requires a numeric value", line);
            std::ostringstream oss;
            oss << std::fixed << std::setprecision(precision >= 0 ? precision : 6);
            if (val.isComplex())
            {
                auto c = val.asComplex();
                oss << "(" << c.real;
                if (c.imag >= 0)
                    oss << "+";
                oss << c.imag << "i)";
            }
            else
            {
                oss << val.asNumber();
            }
            rendered = oss.str();
        }
        else if (type == '\0' || type == 's')
        {
            rendered = val.toString();
            if (precision >= 0 && (int)rendered.size() > precision)
                rendered.resize(static_cast<size_t>(precision));
        }
        else
        {
            throw ValueError("unknown format type '" + std::string(1, type) + "' in '" + fmtPart + "'", line);
        }

        if ((int)rendered.size() >= width)
            return rendered;

        int pad = width - (int)rendered.size();
        std::string padding((size_t)pad, fill);

        if (align == '<')
            return rendered + padding;
        if (align == '^')
        {
            int left = pad / 2;
            int right = pad - left;
            return std::string((size_t)left, fill) + rendered + std::string((size_t)right, fill);
        }

        if (zeroPad && !rendered.empty() && (rendered[0] == '+' || rendered[0] == '-'))
            return rendered.substr(0, 1) + padding + rendered.substr(1);
        return padding + rendered;
    }

    inline void registerUtilBuiltins(BuiltinTable &t)
    {
        t["assert"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.empty() || args.size() > 2)
                throw ArityError("assert", 1, (int)args.size(), line);
            if (!args[0].truthy())
            {
                std::string msg = args.size() == 2 ? args[1].toString() : "assertion failed";
                throw AssertionError(msg, line);
            }
            return XObject::makeNone();
        };

        // format(template, args...) — Python-style string formatting
        // Supports: {} for positional, {0} for indexed, {:.2f} for format specs
        t["format"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.empty())
                throw ArityError("format", 1, 0, line);
            if (!args[0].isString())
                throw TypeError("format() first argument must be a string", line);

            const std::string &tmpl = args[0].asString();
            std::string result;
            size_t argIdx = 1; // next positional argument index (1-based in args vector)
            size_t i = 0;

            while (i < tmpl.size())
            {
                if (tmpl[i] == '{')
                {
                    if (i + 1 < tmpl.size() && tmpl[i + 1] == '{')
                    {
                        result += '{'; // escaped {{
                        i += 2;
                        continue;
                    }

                    // Find closing }
                    size_t j = tmpl.find('}', i + 1);
                    if (j == std::string::npos)
                    {
                        result += tmpl.substr(i);
                        break;
                    }

                    std::string spec = tmpl.substr(i + 1, j - i - 1);
                    i = j + 1;

                    // Parse: optional index, optional :format
                    size_t colonPos = spec.find(':');
                    std::string indexPart = (colonPos != std::string::npos) ? spec.substr(0, colonPos) : spec;
                    std::string fmtPart = (colonPos != std::string::npos) ? spec.substr(colonPos + 1) : "";

                    // Determine which argument to use
                    size_t targetIdx;
                    if (indexPart.empty())
                    {
                        targetIdx = argIdx++;
                    }
                    else
                    {
                        for (unsigned char c : indexPart)
                        {
                            if (!std::isdigit(c))
                                throw ValueError("format() invalid placeholder index '" + indexPart + "'", line);
                        }
                        try
                        {
                            size_t pos = 0;
                            unsigned long parsed = std::stoul(indexPart, &pos);
                            if (pos != indexPart.size())
                                throw ValueError("format() invalid placeholder index '" + indexPart + "'", line);
                            if (parsed >= args.size() - 1)
                                throw ValueError("format() missing argument for placeholder index " +
                                                     indexPart,
                                                 line);
                            targetIdx = static_cast<size_t>(parsed) + 1; // 0-based to 1-based
                        }
                        catch (const ValueError &)
                        {
                            throw;
                        }
                        catch (...)
                        {
                            throw ValueError("format() invalid placeholder index '" + indexPart + "'", line);
                        }
                    }

                    if (targetIdx >= args.size())
                        throw ValueError("format() missing argument for placeholder index " +
                                             std::to_string(targetIdx - 1),
                                         line);

                    const XObject &val = args[targetIdx];

                    result += applyFormatSpec(val, fmtPart, line);
                }
                else if (tmpl[i] == '}' && i + 1 < tmpl.size() && tmpl[i + 1] == '}')
                {
                    result += '}'; // escaped }}
                    i += 2;
                }
                else
                {
                    result += tmpl[i++];
                }
            }

            return XObject::makeString(result);
        };

        // repr(x) → unambiguous string representation (quotes & escapes strings/bytes)
        t["repr"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("repr", 1, (int)args.size(), line);
            auto escapeStr = [](const std::string &s) -> std::string
            {
                std::string out = "\"";
                for (unsigned char c : s)
                {
                    if (c == '\\') out += "\\\\";
                    else if (c == '"') out += "\\\"";
                    else if (c == '\n') out += "\\n";
                    else if (c == '\r') out += "\\r";
                    else if (c == '\t') out += "\\t";
                    else if (c < 0x20 || c == 0x7f)
                    {
                        static const char hex[] = "0123456789abcdef";
                        out += "\\x";
                        out += hex[(c >> 4) & 0x0f];
                        out += hex[c & 0x0f];
                    }
                    else out += static_cast<char>(c);
                }
                out += "\"";
                return out;
            };
            std::unordered_set<const void *> visiting;
            auto reprRec = [&](auto &self, const XObject &v) -> std::string
            {
                if (v.isString())
                    return escapeStr(v.asString());
                if (v.isList())
                {
                    const void *id = v.rawData();
                    if (id && !visiting.insert(id).second)
                        return "[...]";
                    XList snap;
                    {
                        auto lk = v.lock();
                        snap = v.asList();
                    }
                    std::string out = "[";
                    for (size_t i = 0; i < snap.size(); ++i)
                    {
                        if (i > 0) out += ", ";
                        out += self(self, snap[i]);
                    }
                    out += "]";
                    if (id) visiting.erase(id);
                    return out;
                }
                if (v.isTuple())
                {
                    const void *id = v.rawData();
                    if (id && !visiting.insert(id).second)
                        return "(...)";
                    const auto &tup = v.asTuple();
                    std::string out = "(";
                    for (size_t i = 0; i < tup.size(); ++i)
                    {
                        if (i > 0) out += ", ";
                        out += self(self, tup[i]);
                    }
                    if (tup.size() == 1) out += ",";
                    out += ")";
                    if (id) visiting.erase(id);
                    return out;
                }
                if (v.isSet() || v.isFrozenSet())
                {
                    const void *id = v.rawData();
                    if (id && !visiting.insert(id).second)
                        return v.isFrozenSet() ? "iSet(...)" : "{...}";
                    std::vector<XObject> elems;
                    if (v.isSet())
                    {
                        auto lk = v.lock();
                        elems = v.asSet().elements();
                    }
                    else
                    {
                        elems = v.asFrozenSet().elements();
                    }
                    std::string out = v.isFrozenSet() ? "iSet(" : "{";
                    for (size_t i = 0; i < elems.size(); ++i)
                    {
                        if (i > 0) out += ", ";
                        out += self(self, elems[i]);
                    }
                    out += v.isFrozenSet() ? ")" : "}";
                    if (id) visiting.erase(id);
                    return out;
                }
                if (v.isMap())
                {
                    const void *id = v.rawData();
                    if (id && !visiting.insert(id).second)
                        return "{...}";
                    std::vector<std::pair<XObject, XObject>> entries;
                    {
                        auto lk = v.lock();
                        entries = v.asMap().entries();
                    }
                    std::string out = "{";
                    for (size_t i = 0; i < entries.size(); ++i)
                    {
                        if (i > 0) out += ", ";
                        out += self(self, entries[i].first) + ": " + self(self, entries[i].second);
                    }
                    out += "}";
                    if (id) visiting.erase(id);
                    return out;
                }
                return v.toString();
            };
            return XObject::makeString(reprRec(reprRec, args[0]));
        };
    }

} // namespace xell
