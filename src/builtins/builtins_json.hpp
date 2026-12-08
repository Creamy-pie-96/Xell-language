#pragma once

// =============================================================================
// JSON / Data builtins — JSON, CSV, TOML, YAML parsing & serialization
// =============================================================================
//
// JSON:  json_parse, json_stringify, json_pretty, json_read, json_write
// CSV:   csv_parse, csv_read, csv_write
// TOML:  toml_read
// YAML:  yaml_read
//
// All parsers are hand-written recursive descent — no external dependencies.
// JSON parser handles: strings, numbers, bools, null, arrays, objects, nested
//                      structures, all escape sequences (\", \\, \/, \b, \f,
//                      \n, \r, \t, \uXXXX).
// CSV parser handles:  quoted fields with embedded commas/newlines/quotes,
//                      custom separators, first row as headers → list of maps.
// TOML parser handles: key=value, [sections], strings, ints, floats, bools,
//                      inline tables, arrays, multiline strings.
// YAML parser handles: indent-based hierarchy, key: value, lists (- item),
//                      nested maps, scalars, multiline strings.
//
// =============================================================================

#include "builtin_registry.hpp"
#include "../lib/errors/error.hpp"
#include "../common/json.hpp"
#include <string>
#include <vector>
#include <fstream>
#include <sstream>
#include <cctype>
#include <cstdint>
#include <cmath>
#include <algorithm>
#include <functional>
#include <unordered_set>

namespace xell
{

    // =========================================================================
    //  Internal: JSON converters and data format parsers
    // =========================================================================

    namespace json_internal
    {

        inline XObject jsonToXObject(const json::Value &val)
        {
            switch (val.type())
            {
            case json::Type::Null:
                return XObject::makeNone();
            case json::Type::Bool:
                return XObject::makeBool(val.asBool());
            case json::Type::Int:
                return XObject::makeInt(val.asInt());
            case json::Type::Float:
                return XObject::makeFloat(val.asFloat());
            case json::Type::String:
                return XObject::makeString(val.asString());
            case json::Type::Array:
            {
                std::vector<XObject> list;
                list.reserve(val.asArray().size());
                for (const auto &elem : val.asArray())
                {
                    list.push_back(jsonToXObject(elem));
                }
                return XObject::makeList(std::move(list));
            }
            case json::Type::Object:
            {
                XMap map;
                for (const auto &[k, v] : val.asObject())
                {
                    map.set(k, jsonToXObject(v));
                }
                return XObject::makeMap(std::move(map));
            }
            }
            return XObject::makeNone();
        }

        inline json::Value xobjectToJson(const XObject &obj, std::unordered_set<const void *> &visited, int line)
        {
            bool isContainer = obj.isList() || obj.isTuple() || obj.isMap() || obj.isSet() || obj.isFrozenSet() || obj.isInstance();
            if (isContainer)
            {
                if (visited.count(obj.rawData()))
                {
                    throw ValueError("circular reference", line);
                }
                visited.insert(obj.rawData());
            }
            struct Guard {
                std::unordered_set<const void *> &s;
                const void *p;
                ~Guard() { if (p) s.erase(p); }
            } guard{visited, isContainer ? obj.rawData() : nullptr};

            switch (obj.type())
            {
            case XType::NONE:
                return json::Value(nullptr);
            case XType::BOOL:
                return json::Value(obj.asBool());
            case XType::INT:
                return json::Value(obj.asInt());
            case XType::FLOAT:
            {
                double d = obj.asFloat();
                if (std::isnan(d) || std::isinf(d))
                {
                    throw ValueError("Cannot serialize NaN or Infinity to JSON", line);
                }
                return json::Value(d);
            }
            case XType::STRING:
                return json::Value(obj.asString());
            case XType::LIST:
            {
                XList snap;
                {
                    auto lk = obj.lock();
                    snap = obj.asList();
                }
                json::Array arr;
                for (const auto &elem : snap)
                {
                    arr.push_back(xobjectToJson(elem, visited, line));
                }
                return json::Value(std::move(arr));
            }
            case XType::TUPLE:
            {
                json::Array arr;
                for (const auto &elem : obj.asTuple())
                {
                    arr.push_back(xobjectToJson(elem, visited, line));
                }
                return json::Value(std::move(arr));
            }
            case XType::MAP:
            {
                std::vector<std::pair<XObject, XObject>> entries;
                {
                    auto lk = obj.lock();
                    const auto &m = obj.asMap();
                    entries.reserve(m.size());
                    for (auto it = m.begin(); it.valid(); it.next())
                        entries.emplace_back(it.key(), it.value());
                }
                json::Object map;
                for (const auto &kv : entries)
                {
                    std::string key = kv.first.isString() ? kv.first.asString() : kv.first.toString();
                    map[key] = xobjectToJson(kv.second, visited, line);
                }
                return json::Value(std::move(map));
            }
            case XType::SET:
            case XType::FROZEN_SET:
            {
                json::Array arr;
                XList elems;
                if (obj.isSet())
                {
                    auto lk = obj.lock();
                    elems = obj.asSet().elements();
                }
                else
                {
                    elems = obj.asFrozenSet().elements();
                }
                for (const auto &elem : elems)
                {
                    arr.push_back(xobjectToJson(elem, visited, line));
                }
                return json::Value(std::move(arr));
            }
            default:
                return json::Value(obj.toString());
            }
        }

        // =====================================================================
        //  CSV Parser — full RFC 4180 compliant
        // =====================================================================

        struct CsvParser
        {
            std::string src;
            size_t pos;
            char sep;
            int errLine;

            CsvParser(const std::string &s, char separator, int line = 0)
                : src(s), pos(0), sep(separator), errLine(line) {}

            bool atEnd() const { return pos >= src.size(); }

            // Parse a single field (handles quoted fields with embedded commas/newlines/quotes)
            std::string parseField()
            {
                if (pos < src.size() && src[pos] == '"')
                {
                    // Quoted field
                    ++pos; // skip opening quote
                    std::string result;
                    bool closed = false;
                    while (pos < src.size())
                    {
                        if (src[pos] == '"')
                        {
                            if (pos + 1 < src.size() && src[pos + 1] == '"')
                            {
                                // Escaped quote ""
                                result += '"';
                                pos += 2;
                            }
                            else
                            {
                                // End of quoted field
                                ++pos;
                                closed = true;
                                break;
                            }
                        }
                        else
                        {
                            result += src[pos++];
                        }
                    }
                    if (!closed)
                        throw ValueError("csv_parse(): unterminated quoted field", errLine);
                    while (pos < src.size() && (src[pos] == ' ' || src[pos] == '\t') && sep != src[pos])
                        ++pos;
                    if (pos < src.size() && src[pos] != sep && src[pos] != '\n' && src[pos] != '\r')
                        throw ValueError("csv_parse(): unexpected character after closing quote", errLine);
                    return result;
                }
                else
                {
                    // Unquoted field — read until separator or newline
                    std::string result;
                    while (pos < src.size() && src[pos] != sep &&
                           src[pos] != '\n' && src[pos] != '\r')
                    {
                        result += src[pos++];
                    }
                    return result;
                }
            }

            // Parse one row → vector of field strings
            std::vector<std::string> parseRow()
            {
                std::vector<std::string> fields;
                fields.push_back(parseField());
                while (pos < src.size() && src[pos] == sep)
                {
                    ++pos; // skip separator
                    fields.push_back(parseField());
                }
                // Skip end-of-line
                if (pos < src.size() && src[pos] == '\r')
                    ++pos;
                if (pos < src.size() && src[pos] == '\n')
                    ++pos;
                return fields;
            }

            // Parse all rows
            std::vector<std::vector<std::string>> parseAll()
            {
                std::vector<std::vector<std::string>> rows;
                while (!atEnd())
                {
                    // Skip trailing blank lines
                    if (src[pos] == '\n' || src[pos] == '\r')
                    {
                        if (src[pos] == '\r')
                            ++pos;
                        if (pos < src.size() && src[pos] == '\n')
                            ++pos;
                        continue;
                    }
                    rows.push_back(parseRow());
                }
                return rows;
            }
        };

        // =====================================================================
        //  TOML Parser — covers key=value, [sections], basic types
        // =====================================================================

        struct TomlParser
        {
            std::string src;
            int errLine;
            std::vector<std::string> lines;

            TomlParser(const std::string &s, int line) : src(s), errLine(line)
            {
                // Collapse multiline strings ("""...""" and '''...''') into single-line escaped strings
                std::string normalized;
                normalized.reserve(s.size());
                for (size_t i = 0; i < s.size();)
                {
                    if (i + 2 < s.size() && ((s[i] == '"' && s[i + 1] == '"' && s[i + 2] == '"') ||
                                             (s[i] == '\'' && s[i + 1] == '\'' && s[i + 2] == '\'')))
                    {
                        char q = s[i];
                        i += 3;
                        if (i < s.size() && s[i] == '\r')
                            i++;
                        if (i < s.size() && s[i] == '\n')
                            i++;
                        normalized += '"';
                        while (i < s.size())
                        {
                            if (i + 2 < s.size() && s[i] == q && s[i + 1] == q && s[i + 2] == q)
                            {
                                i += 3;
                                break;
                            }
                            char c = s[i++];
                            if (c == '\n')
                                normalized += "\\n";
                            else if (c == '\r')
                                normalized += "\\r";
                            else if (c == '\t')
                                normalized += "\\t";
                            else if (q == '"' && c == '\\' && i < s.size())
                            {
                                normalized += '\\';
                                normalized += s[i++];
                            }
                            else if (q == '"' && c == '"')
                                normalized += "\\\"";
                            else if (q == '\'' && (c == '\\' || c == '"'))
                            {
                                normalized += '\\';
                                normalized += c;
                            }
                            else
                                normalized += c;
                        }
                        normalized += '"';
                    }
                    else
                    {
                        normalized += s[i++];
                    }
                }
                // Split into lines
                std::istringstream iss(normalized);
                std::string l;
                while (std::getline(iss, l))
                    lines.push_back(l);
            }

            static std::string trim(const std::string &s)
            {
                size_t start = s.find_first_not_of(" \t\r\n");
                if (start == std::string::npos)
                    return "";
                size_t end = s.find_last_not_of(" \t\r\n");
                return s.substr(start, end - start + 1);
            }

            static size_t findEqualsOutsideQuotes(const std::string &s)
            {
                char quote = '\0';
                for (size_t i = 0; i < s.size(); ++i)
                {
                    char c = s[i];
                    if (quote != '\0')
                    {
                        if (quote == '"' && c == '\\' && i + 1 < s.size())
                        {
                            ++i;
                            continue;
                        }
                        if (c == quote)
                            quote = '\0';
                        continue;
                    }
                    if (c == '"' || c == '\'')
                        quote = c;
                    else if (c == '=')
                        return i;
                }
                return std::string::npos;
            }

            static std::string unquoteKey(const std::string &raw)
            {
                std::string k = trim(raw);
                if (k.size() >= 2 && k.front() == '"' && k.back() == '"')
                {
                    std::string out;
                    for (size_t i = 1; i + 1 < k.size(); ++i)
                    {
                        if (k[i] == '\\' && i + 2 < k.size())
                        {
                            char next = k[++i];
                            if (next == 'n') out += '\n';
                            else if (next == 'r') out += '\r';
                            else if (next == 't') out += '\t';
                            else out += next;
                        }
                        else
                        {
                            out += k[i];
                        }
                    }
                    return out;
                }
                if (k.size() >= 2 && k.front() == '\'' && k.back() == '\'')
                    return k.substr(1, k.size() - 2);
                return k;
            }

            static std::vector<std::string> splitDottedSection(const std::string &s)
            {
                std::vector<std::string> parts;
                std::string cur;
                char quote = '\0';
                for (size_t i = 0; i < s.size(); ++i)
                {
                    char c = s[i];
                    if (quote != '\0')
                    {
                        if (quote == '"' && c == '\\' && i + 1 < s.size())
                        {
                            cur += c;
                            cur += s[++i];
                            continue;
                        }
                        if (c == quote)
                            quote = '\0';
                        cur += c;
                        continue;
                    }
                    if (c == '"' || c == '\'')
                    {
                        quote = c;
                        cur += c;
                    }
                    else if (c == '.')
                    {
                        parts.push_back(unquoteKey(cur));
                        cur.clear();
                    }
                    else
                    {
                        cur += c;
                    }
                }
                if (!trim(cur).empty())
                    parts.push_back(unquoteKey(cur));
                return parts;
            }

            static std::string stripComment(const std::string &s)
            {
                // Remove # comments (but not inside "..." or '...' strings)
                char quote = '\0';
                for (size_t i = 0; i < s.size(); ++i)
                {
                    char c = s[i];
                    if (quote != '\0')
                    {
                        if (quote == '"' && c == '\\' && i + 1 < s.size())
                        {
                            ++i;
                            continue;
                        }
                        if (c == quote)
                            quote = '\0';
                        continue;
                    }
                    if (c == '"' || c == '\'')
                        quote = c;
                    else if (c == '#')
                        return s.substr(0, i);
                }
                return s;
            }

            XObject parseScalar(const std::string &val)
            {
                if (val.empty())
                    return XObject::makeString("");

                // Boolean
                if (val == "true")
                    return XObject::makeBool(true);
                if (val == "false")
                    return XObject::makeBool(false);

                // Quoted string
                if (val.size() >= 2 && val.front() == '"' && val.back() == '"')
                {
                    std::string s = val.substr(1, val.size() - 2);
                    // Handle basic escape sequences
                    std::string result;
                    for (size_t i = 0; i < s.size(); ++i)
                    {
                        if (s[i] == '\\' && i + 1 < s.size())
                        {
                            switch (s[i + 1])
                            {
                            case 'n':
                                result += '\n';
                                ++i;
                                break;
                            case 't':
                                result += '\t';
                                ++i;
                                break;
                            case 'r':
                                result += '\r';
                                ++i;
                                break;
                            case '\\':
                                result += '\\';
                                ++i;
                                break;
                            case '"':
                                result += '"';
                                ++i;
                                break;
                            default:
                                result += s[i];
                                break;
                            }
                        }
                        else
                        {
                            result += s[i];
                        }
                    }
                    return XObject::makeString(result);
                }

                // Single-quoted literal string (TOML)
                if (val.size() >= 2 && val.front() == '\'' && val.back() == '\'')
                    return XObject::makeString(val.substr(1, val.size() - 2));

                // Inline array [...]
                if (val.size() >= 2 && val.front() == '[' && val.back() == ']')
                    return parseInlineArray(val);

                // Inline table {...}
                if (val.size() >= 2 && val.front() == '{' && val.back() == '}')
                    return parseInlineTable(val);

                // Integer (handle underscores like 1_000)
                {
                    std::string cleaned = val;
                    cleaned.erase(std::remove(cleaned.begin(), cleaned.end(), '_'), cleaned.end());
                    // Check hex 0x, octal 0o, binary 0b
                    if (cleaned.size() > 2 && cleaned[0] == '0')
                    {
                        if (cleaned[1] == 'x' || cleaned[1] == 'X')
                        {
                            try
                            {
                                size_t idx = 0;
                                int64_t v = std::stoll(cleaned, &idx, 16);
                                if (idx == cleaned.size())
                                    return XObject::makeInt(v);
                            }
                            catch (...)
                            {
                            }
                        }
                        if (cleaned[1] == 'o' || cleaned[1] == 'O')
                        {
                            try
                            {
                                size_t idx = 0;
                                std::string sub = cleaned.substr(2);
                                int64_t v = std::stoll(sub, &idx, 8);
                                if (idx == sub.size())
                                    return XObject::makeInt(v);
                            }
                            catch (...)
                            {
                            }
                        }
                        if (cleaned[1] == 'b' || cleaned[1] == 'B')
                        {
                            try
                            {
                                size_t idx = 0;
                                std::string sub = cleaned.substr(2);
                                int64_t v = std::stoll(sub, &idx, 2);
                                if (idx == sub.size())
                                    return XObject::makeInt(v);
                            }
                            catch (...)
                            {
                            }
                        }
                    }
                    // Regular integer
                    bool isInt = !cleaned.empty();
                    size_t istart = (cleaned[0] == '+' || cleaned[0] == '-') ? 1 : 0;
                    if (istart >= cleaned.size())
                        isInt = false;
                    for (size_t i = istart; i < cleaned.size() && isInt; ++i)
                        if (cleaned[i] < '0' || cleaned[i] > '9')
                            isInt = false;
                    if (isInt)
                    {
                        try
                        {
                            return XObject::makeInt(std::stoll(cleaned));
                        }
                        catch (...)
                        {
                        }
                    }

                    // Float (including inf/nan)
                    if (cleaned == "inf" || cleaned == "+inf")
                        return XObject::makeFloat(std::numeric_limits<double>::infinity());
                    if (cleaned == "-inf")
                        return XObject::makeFloat(-std::numeric_limits<double>::infinity());
                    if (cleaned == "nan" || cleaned == "+nan" || cleaned == "-nan")
                        return XObject::makeFloat(std::numeric_limits<double>::quiet_NaN());

                    // Regular float
                    bool isFloatLike = false;
                    for (char c : cleaned)
                        if (c == '.' || c == 'e' || c == 'E')
                            isFloatLike = true;
                    if (isFloatLike)
                    {
                        try
                        {
                            size_t idx = 0;
                            double d = std::stod(cleaned, &idx);
                            if (idx == cleaned.size())
                                return XObject::makeFloat(d);
                        }
                        catch (...)
                        {
                        }
                    }
                }

                // Fallback: treat as string
                return XObject::makeString(val);
            }

            XObject parseInlineArray(const std::string &s)
            {
                // Strip outer []
                std::string inner = trim(s.substr(1, s.size() - 2));
                if (inner.empty())
                    return XObject::makeList();

                std::vector<XObject> elements;
                // Simple comma-split (respects nested brackets and quotes)
                int depth = 0;
                bool inStr = false;
                std::string current;
                for (size_t i = 0; i < inner.size(); ++i)
                {
                    char c = inner[i];
                    if (c == '"' && (i == 0 || inner[i - 1] != '\\'))
                        inStr = !inStr;
                    if (!inStr)
                    {
                        if (c == '[' || c == '{')
                            ++depth;
                        if (c == ']' || c == '}')
                            --depth;
                        if (c == ',' && depth == 0)
                        {
                            elements.push_back(parseScalar(trim(current)));
                            current.clear();
                            continue;
                        }
                    }
                    current += c;
                }
                if (!trim(current).empty())
                    elements.push_back(parseScalar(trim(current)));
                return XObject::makeList(std::move(elements));
            }

            XObject parseInlineTable(const std::string &s)
            {
                // Strip outer {}
                std::string inner = trim(s.substr(1, s.size() - 2));
                XMap map;
                if (inner.empty())
                    return XObject::makeMap(std::move(map));

                // Split by comma (respecting nesting)
                int depth = 0;
                bool inStr = false;
                std::string current;
                auto processEntry = [&](const std::string &entry)
                {
                    std::string e = trim(entry);
                    size_t eq = findEqualsOutsideQuotes(e);
                    if (eq == std::string::npos)
                        return;
                    std::string key = unquoteKey(e.substr(0, eq));
                    std::string val = trim(e.substr(eq + 1));
                    map.set(key, parseScalar(val));
                };

                for (size_t i = 0; i < inner.size(); ++i)
                {
                    char c = inner[i];
                    if (c == '"' && (i == 0 || inner[i - 1] != '\\'))
                        inStr = !inStr;
                    if (!inStr)
                    {
                        if (c == '[' || c == '{')
                            ++depth;
                        if (c == ']' || c == '}')
                            --depth;
                        if (c == ',' && depth == 0)
                        {
                            processEntry(current);
                            current.clear();
                            continue;
                        }
                    }
                    current += c;
                }
                if (!trim(current).empty())
                    processEntry(current);
                return XObject::makeMap(std::move(map));
            }

            XObject parse()
            {
                XMap root;
                XMap *current = &root; // current section being populated
                // We need to keep sub-maps alive, store them separately
                // Using a vector of unique_ptr<XMap> for section storage
                struct SectionEntry
                {
                    std::vector<std::string> path;
                    XMap map;
                };
                std::vector<SectionEntry> sections;

                std::string currentSectionName;

                for (size_t i = 0; i < lines.size(); ++i)
                {
                    std::string line = trim(stripComment(lines[i]));
                    if (line.empty())
                        continue;

                    // Section header: [section] or [section.subsection]
                    if (line.front() == '[' && line.back() == ']')
                    {
                        // Check for array of tables [[...]]
                        bool isArrayTable = false;
                        std::string sectionName;
                        if (line.size() >= 4 && line[1] == '[' && line[line.size() - 2] == ']')
                        {
                            isArrayTable = true;
                            sectionName = trim(line.substr(2, line.size() - 4));
                        }
                        else
                        {
                            sectionName = trim(line.substr(1, line.size() - 2));
                        }

                        sections.push_back({});
                        SectionEntry &se = sections.back();
                        current = &se.map;
                        currentSectionName = sectionName;
                        continue;
                    }

                    // Key = value
                    size_t eq = findEqualsOutsideQuotes(line);
                    if (eq != std::string::npos)
                    {
                        std::string key = unquoteKey(line.substr(0, eq));
                        std::string val = trim(line.substr(eq + 1));
                        current->set(key, parseScalar(val));
                    }
                }

                // Merge sections into root
                for (auto &se : sections)
                {
                    // Build section as XMap, set into root with dotted key path
                    // For simplicity, we use the full dotted name as key
                    // and nest the map
                }

                // Re-process: build proper nested structure
                // First pass already set key-values into section maps.
                // Now merge them into root under their section names.
                XMap finalRoot;
                // Copy root-level keys first
                for (auto it = root.begin(); it.valid(); it.next())
                    finalRoot.set(it.key().asString(), it.value());

                // Now process sections in order
                size_t sIdx = 0;
                for (size_t i = 0; i < lines.size(); ++i)
                {
                    std::string line = trim(stripComment(lines[i]));
                    if (line.empty())
                        continue;
                    if (line.front() == '[' && line.back() == ']')
                    {
                        bool isArrayTable = false;
                        std::string sName;
                        if (line.size() >= 4 && line[1] == '[' && line[line.size() - 2] == ']')
                        {
                            isArrayTable = true;
                            sName = trim(line.substr(2, line.size() - 4));
                        }
                        else
                        {
                            sName = trim(line.substr(1, line.size() - 2));
                        }

                        if (sIdx < sections.size())
                        {
                            XMap &sMap = sections[sIdx].map;
                            if (isArrayTable)
                            {
                                std::string arrKey = unquoteKey(sName);
                                // Get or create the array
                                XObject *existing = finalRoot.get(arrKey);
                                if (!existing || !existing->isList())
                                {
                                    std::vector<XObject> arr;
                                    arr.push_back(XObject::makeMap(std::move(sMap)));
                                    finalRoot.set(arrKey, XObject::makeList(std::move(arr)));
                                }
                                else
                                {
                                    existing->asListMut().push_back(XObject::makeMap(std::move(sMap)));
                                }
                            }
                            else
                            {
                                // Handle dotted section names: [a.b.c] → nested maps (merging into existing maps)
                                std::vector<std::string> parts = splitDottedSection(sName);

                                if (!parts.empty())
                                {
                                    std::function<XMap(XMap, size_t)> mergeInto = [&](XMap target, size_t idx) -> XMap
                                    {
                                        if (idx + 1 == parts.size())
                                        {
                                            XObject *existingLeaf = target.get(parts[idx]);
                                            if (existingLeaf && existingLeaf->isMap())
                                            {
                                                XMap merged;
                                                for (auto mit = existingLeaf->asMap().begin(); mit.valid(); mit.next())
                                                    merged.set(mit.key(), mit.value());
                                                for (auto mit = sMap.begin(); mit.valid(); mit.next())
                                                    merged.set(mit.key(), mit.value());
                                                target.set(parts[idx], XObject::makeMap(std::move(merged)));
                                            }
                                            else
                                            {
                                                target.set(parts[idx], XObject::makeMap(std::move(sMap)));
                                            }
                                            return target;
                                        }
                                        XMap child;
                                        XObject *existingChild = target.get(parts[idx]);
                                        if (existingChild && existingChild->isMap())
                                        {
                                            for (auto mit = existingChild->asMap().begin(); mit.valid(); mit.next())
                                                child.set(mit.key(), mit.value());
                                        }
                                        child = mergeInto(std::move(child), idx + 1);
                                        target.set(parts[idx], XObject::makeMap(std::move(child)));
                                        return target;
                                    };
                                    finalRoot = mergeInto(std::move(finalRoot), 0);
                                }
                            }
                            ++sIdx;
                        }
                    }
                }

                return XObject::makeMap(std::move(finalRoot));
            }
        };

        // =====================================================================
        //  YAML Parser — indent-based key: value, lists, nested maps
        // =====================================================================

        struct YamlParser
        {
            struct Line
            {
                int indent;
                std::string content;
            };

            std::vector<Line> lines;
            int errLine;

            YamlParser(const std::string &src, int line) : errLine(line)
            {
                std::istringstream iss(src);
                std::string l;
                while (std::getline(iss, l))
                {
                    // Skip empty lines and comments
                    std::string trimmed = l;
                    // Remove trailing \r
                    if (!trimmed.empty() && trimmed.back() == '\r')
                        trimmed.pop_back();

                    // Count indent
                    int indent = 0;
                    for (char c : trimmed)
                    {
                        if (c == ' ')
                            ++indent;
                        else if (c == '\t')
                            indent += 2;
                        else
                            break;
                    }

                    std::string content = trimmed.substr(indent);
                    if (content.empty() || content[0] == '#')
                        continue;
                    // Strip inline comments (outside quotes)
                    char quote = '\0';
                    for (size_t i = 0; i < content.size(); ++i)
                    {
                        char c = content[i];
                        if (quote != '\0')
                        {
                            if (quote == '"' && c == '\\' && i + 1 < content.size())
                            {
                                ++i;
                                continue;
                            }
                            if (c == quote)
                                quote = '\0';
                            continue;
                        }
                        if (c == '"' || c == '\'')
                            quote = c;
                        else if (c == '#' && i > 0 && content[i - 1] == ' ')
                        {
                            content = content.substr(0, i);
                            // Trim trailing space
                            while (!content.empty() && content.back() == ' ')
                                content.pop_back();
                            break;
                        }
                    }

                    lines.push_back({indent, content});
                }
            }

            static std::string trim(const std::string &s)
            {
                size_t a = s.find_first_not_of(" \t");
                if (a == std::string::npos)
                    return "";
                size_t b = s.find_last_not_of(" \t");
                return s.substr(a, b - a + 1);
            }

            XObject parseScalar(const std::string &val)
            {
                std::string v = trim(val);
                if (v.empty() || v == "~" || v == "null")
                    return XObject::makeNone();
                if (v == "true" || v == "True" || v == "TRUE" || v == "yes" || v == "Yes" || v == "YES" || v == "on" || v == "On" || v == "ON")
                    return XObject::makeBool(true);
                if (v == "false" || v == "False" || v == "FALSE" || v == "no" || v == "No" || v == "NO" || v == "off" || v == "Off" || v == "OFF")
                    return XObject::makeBool(false);
                // Quoted string
                if (v.size() >= 2 && ((v.front() == '"' && v.back() == '"') ||
                                      (v.front() == '\'' && v.back() == '\'')))
                    return XObject::makeString(v.substr(1, v.size() - 2));
                // Integer
                {
                    bool isInt = !v.empty();
                    size_t istart = (v[0] == '+' || v[0] == '-') ? 1 : 0;
                    if (istart >= v.size())
                        isInt = false;
                    for (size_t i = istart; i < v.size() && isInt; ++i)
                        if (v[i] < '0' || v[i] > '9')
                            isInt = false;
                    if (isInt)
                    {
                        try
                        {
                            return XObject::makeInt(std::stoll(v));
                        }
                        catch (...)
                        {
                        }
                    }
                }
                // Float
                {
                    if (v == ".inf" || v == ".Inf" || v == ".INF")
                        return XObject::makeFloat(std::numeric_limits<double>::infinity());
                    if (v == "-.inf" || v == "-.Inf" || v == "-.INF")
                        return XObject::makeFloat(-std::numeric_limits<double>::infinity());
                    if (v == ".nan" || v == ".NaN" || v == ".NAN")
                        return XObject::makeFloat(std::numeric_limits<double>::quiet_NaN());
                    bool hasFloat = false;
                    for (char c : v)
                        if (c == '.' || c == 'e' || c == 'E')
                            hasFloat = true;
                    if (hasFloat)
                    {
                        try
                        {
                            return XObject::makeFloat(std::stod(v));
                        }
                        catch (...)
                        {
                        }
                    }
                }
                // Default: string
                return XObject::makeString(v);
            }

            XObject parseFlowValue(const std::string &v)
            {
                std::string t = trim(v);
                if (t.size() >= 2 && t.front() == '[' && t.back() == ']')
                    return parseFlowSequence(t);
                if (t.size() >= 2 && t.front() == '{' && t.back() == '}')
                    return parseFlowMapping(t);
                return parseScalar(t);
            }

            // Parse a YAML flow sequence [...] inline
            XObject parseFlowSequence(const std::string &s)
            {
                std::string inner = trim(s.substr(1, s.size() - 2));
                if (inner.empty())
                    return XObject::makeList();
                std::vector<XObject> elements;
                int depth = 0;
                char quote = '\0';
                std::string current;
                for (size_t i = 0; i < inner.size(); ++i)
                {
                    char c = inner[i];
                    if (quote != '\0')
                    {
                        if (quote == '"' && c == '\\' && i + 1 < inner.size())
                        {
                            current += c;
                            current += inner[++i];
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
                    if (c == '[' || c == '{')
                        ++depth;
                    else if ((c == ']' || c == '}') && depth > 0)
                        --depth;
                    else if (c == ',' && depth == 0)
                    {
                        elements.push_back(parseFlowValue(current));
                        current.clear();
                        continue;
                    }
                    current += c;
                }
                if (!trim(current).empty())
                    elements.push_back(parseFlowValue(current));
                return XObject::makeList(std::move(elements));
            }

            // Parse a YAML flow mapping {...} inline
            XObject parseFlowMapping(const std::string &s)
            {
                std::string inner = trim(s.substr(1, s.size() - 2));
                XMap map;
                if (inner.empty())
                    return XObject::makeMap(std::move(map));
                int depth = 0;
                char quote = '\0';
                std::string current;
                auto processEntry = [&](const std::string &entry)
                {
                    std::string e = trim(entry);
                    size_t colon = e.find(':');
                    if (colon == std::string::npos)
                        return;
                    std::string key = trim(e.substr(0, colon));
                    std::string val = trim(e.substr(colon + 1));
                    if (key.size() >= 2 && ((key.front() == '"' && key.back() == '"') ||
                                            (key.front() == '\'' && key.back() == '\'')))
                        key = key.substr(1, key.size() - 2);
                    map.set(key, parseFlowValue(val));
                };
                for (size_t i = 0; i < inner.size(); ++i)
                {
                    char c = inner[i];
                    if (quote != '\0')
                    {
                        if (quote == '"' && c == '\\' && i + 1 < inner.size())
                        {
                            current += c;
                            current += inner[++i];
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
                    if (c == '[' || c == '{')
                        ++depth;
                    else if ((c == ']' || c == '}') && depth > 0)
                        --depth;
                    else if (c == ',' && depth == 0)
                    {
                        processEntry(current);
                        current.clear();
                        continue;
                    }
                    current += c;
                }
                if (!trim(current).empty())
                    processEntry(current);
                return XObject::makeMap(std::move(map));
            }

            // Parse block starting from index `start`, at minimum indent `minIndent`
            // Returns XObject (map or list) and sets `endIdx` to the first line
            // index past what was consumed.
            XObject parseBlock(size_t start, int minIndent, size_t &endIdx)
            {
                if (start >= lines.size())
                {
                    endIdx = start;
                    return XObject::makeNone();
                }

                // Detect if this block is a list or a map
                bool isList = (lines[start].content[0] == '-');

                if (isList)
                {
                    std::vector<XObject> list;
                    size_t i = start;
                    while (i < lines.size() && lines[i].indent >= minIndent)
                    {
                        if (lines[i].indent > minIndent && lines[i].content[0] != '-')
                        {
                            break; // belongs to parent
                        }
                        if (lines[i].indent == minIndent && lines[i].content[0] == '-')
                        {
                            // List item: "- value" or "- key: value" (nested)
                            std::string afterDash = trim(lines[i].content.substr(1));
                            if (afterDash.empty())
                            {
                                // Block sub-item on next line(s)
                                ++i;
                                if (i < lines.size() && lines[i].indent > minIndent)
                                {
                                    size_t subEnd;
                                    list.push_back(parseBlock(i, lines[i].indent, subEnd));
                                    i = subEnd;
                                }
                                else
                                {
                                    list.push_back(XObject::makeNone());
                                }
                            }
                            else if (afterDash.find(':') != std::string::npos &&
                                     afterDash[0] != '[' && afterDash[0] != '{' &&
                                     afterDash[0] != '"' && afterDash[0] != '\'')
                            {
                                // "- key: value" — inline map entry in list
                                size_t colonPos = afterDash.find(':');
                                std::string key = trim(afterDash.substr(0, colonPos));
                                std::string val = trim(afterDash.substr(colonPos + 1));
                                XMap m;
                                if (val.empty())
                                {
                                    // Value on next lines
                                    ++i;
                                    if (i < lines.size() && lines[i].indent > minIndent)
                                    {
                                        size_t subEnd;
                                        m.set(key, parseBlock(i, lines[i].indent, subEnd));
                                        // Check for more keys at dash+2 indent level
                                        while (subEnd < lines.size() &&
                                               lines[subEnd].indent > minIndent &&
                                               lines[subEnd].content[0] != '-')
                                        {
                                            std::string &c = lines[subEnd].content;
                                            size_t cp = c.find(':');
                                            if (cp != std::string::npos)
                                            {
                                                std::string k2 = trim(c.substr(0, cp));
                                                std::string v2 = trim(c.substr(cp + 1));
                                                if (v2.empty() && subEnd + 1 < lines.size() &&
                                                    lines[subEnd + 1].indent > lines[subEnd].indent)
                                                {
                                                    size_t se2;
                                                    m.set(k2, parseBlock(subEnd + 1, lines[subEnd + 1].indent, se2));
                                                    subEnd = se2;
                                                }
                                                else
                                                {
                                                    m.set(k2, parseScalar(v2));
                                                    ++subEnd;
                                                }
                                            }
                                            else
                                            {
                                                ++subEnd;
                                            }
                                        }
                                        i = subEnd;
                                    }
                                    else
                                    {
                                        m.set(key, XObject::makeNone());
                                    }
                                }
                                else
                                {
                                    m.set(key, parseScalar(val));
                                    ++i;
                                    // Check if there are more keys on subsequent indented lines
                                    while (i < lines.size() && lines[i].indent > minIndent &&
                                           lines[i].content[0] != '-')
                                    {
                                        std::string &c = lines[i].content;
                                        size_t cp = c.find(':');
                                        if (cp != std::string::npos)
                                        {
                                            std::string k2 = trim(c.substr(0, cp));
                                            std::string v2 = trim(c.substr(cp + 1));
                                            if (v2.empty() && i + 1 < lines.size() &&
                                                lines[i + 1].indent > lines[i].indent)
                                            {
                                                size_t se2;
                                                m.set(k2, parseBlock(i + 1, lines[i + 1].indent, se2));
                                                i = se2;
                                            }
                                            else
                                            {
                                                m.set(k2, parseScalar(v2));
                                                ++i;
                                            }
                                        }
                                        else
                                        {
                                            ++i;
                                        }
                                    }
                                }
                                list.push_back(XObject::makeMap(std::move(m)));
                            }
                            else if (afterDash[0] == '[')
                            {
                                list.push_back(parseFlowSequence(afterDash));
                                ++i;
                            }
                            else if (afterDash[0] == '{')
                            {
                                list.push_back(parseFlowMapping(afterDash));
                                ++i;
                            }
                            else
                            {
                                list.push_back(parseScalar(afterDash));
                                ++i;
                            }
                        }
                        else
                        {
                            break; // different indent level
                        }
                    }
                    endIdx = i;
                    return XObject::makeList(std::move(list));
                }
                else
                {
                    // Map block
                    XMap map;
                    size_t i = start;
                    while (i < lines.size() && lines[i].indent >= minIndent)
                    {
                        if (lines[i].indent > minIndent)
                            break; // belongs to a sub-block

                        std::string &content = lines[i].content;
                        size_t colonPos = content.find(':');
                        if (colonPos == std::string::npos)
                        {
                            ++i;
                            continue;
                        }
                        std::string key = trim(content.substr(0, colonPos));
                        // Remove quotes from key
                        if (key.size() >= 2 && ((key.front() == '"' && key.back() == '"') ||
                                                (key.front() == '\'' && key.back() == '\'')))
                            key = key.substr(1, key.size() - 2);

                        std::string valStr = trim(content.substr(colonPos + 1));

                        if (valStr.empty())
                        {
                            // Value on next lines (block)
                            ++i;
                            if (i < lines.size() && lines[i].indent > minIndent)
                            {
                                size_t subEnd;
                                map.set(key, parseBlock(i, lines[i].indent, subEnd));
                                i = subEnd;
                            }
                            else
                            {
                                map.set(key, XObject::makeNone());
                            }
                        }
                        else if (valStr[0] == '[')
                        {
                            map.set(key, parseFlowSequence(valStr));
                            ++i;
                        }
                        else if (valStr[0] == '{')
                        {
                            map.set(key, parseFlowMapping(valStr));
                            ++i;
                        }
                        else if (valStr[0] == '|' || valStr[0] == '>')
                        {
                            // Multi-line string: | (literal) or > (folded)
                            bool literal = (valStr[0] == '|');
                            ++i;
                            std::string multiline;
                            int blockIndent = -1;
                            while (i < lines.size() && lines[i].indent > minIndent)
                            {
                                if (blockIndent < 0)
                                    blockIndent = lines[i].indent;
                                if (!multiline.empty())
                                    multiline += literal ? "\n" : " ";
                                // Preserve relative indentation for literal blocks
                                int extra = lines[i].indent - blockIndent;
                                if (extra > 0 && literal)
                                    multiline += std::string(extra, ' ');
                                multiline += lines[i].content;
                                ++i;
                            }
                            map.set(key, XObject::makeString(multiline));
                        }
                        else
                        {
                            map.set(key, parseScalar(valStr));
                            ++i;
                        }
                    }
                    endIdx = i;
                    return XObject::makeMap(std::move(map));
                }
            }

            XObject parse()
            {
                if (lines.empty())
                    return XObject::makeMap();
                // Check for document separator ---
                size_t start = 0;
                if (!lines.empty() && lines[0].content == "---")
                    start = 1;
                if (start >= lines.size())
                    return XObject::makeMap();
                size_t endIdx;
                return parseBlock(start, lines[start].indent, endIdx);
            }
        };

    } // namespace json_internal

    // =========================================================================
    //  Public builtin registration
    // =========================================================================

    inline void registerJSONBuiltins(BuiltinTable &t)
    {
        // ---- json_parse(str) → XObject -------------------------------------
        t["json_parse"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("json_parse", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("json_parse() expects a JSON string", line);
            try
            {
                json::Value val = json::parse(args[0].asString());
                return json_internal::jsonToXObject(val);
            }
            catch (const json::ParseError &e)
            {
                throw RuntimeError("json_parse: " + std::string(e.what()), line);
            }
        };

        // ---- json_stringify(val) → string ----------------------------------
        t["json_stringify"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("json_stringify", 1, (int)args.size(), line);
            std::unordered_set<const void *> visited;
            try
            {
                json::Value v = json_internal::xobjectToJson(args[0], visited, line);
                return XObject::makeString(json::stringify(v, 0));
            }
            catch (const std::invalid_argument &e)
            {
                throw ValueError(e.what(), line);
            }
        };

        // ---- json_pretty(val, indent=2) → string ---------------------------
        t["json_pretty"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 1 || args.size() > 2)
                throw ArityError("json_pretty", 1, (int)args.size(), line);
            int indent = 2;
            if (args.size() == 2)
            {
                if (!args[1].isInt())
                    throw TypeError("json_pretty() indent must be an integer", line);
                int64_t rawIndent = args[1].asInt();
                if (rawIndent < 0)
                    throw ValueError("json_pretty() indent must be non-negative", line);
                indent = rawIndent > 32 ? 32 : static_cast<int>(rawIndent);
            }
            std::unordered_set<const void *> visited;
            try
            {
                json::Value v = json_internal::xobjectToJson(args[0], visited, line);
                return XObject::makeString(json::stringify(v, indent));
            }
            catch (const std::invalid_argument &e)
            {
                throw ValueError(e.what(), line);
            }
        };

        auto readTextFile = [](const std::string &path, const char *fnName, int line) -> std::string
        {
            std::error_code ec;
            if (std::filesystem::is_directory(path, ec))
                throw IOError(std::string(fnName) + "(): path is a directory: " + path, line);
            std::ifstream file(path);
            if (!file.is_open())
                throw FileNotFoundError(path, line);
            std::ostringstream ss;
            ss << file.rdbuf();
            return ss.str();
        };

        auto writeTextFile = [](const std::string &path, const std::string &content, const char *fnName, int line)
        {
            std::error_code ec;
            if (std::filesystem::is_directory(path, ec))
                throw IOError(std::string(fnName) + "(): path is a directory: " + path, line);
            std::ofstream file(path);
            if (!file.is_open())
                throw IOError(std::string(fnName) + "(): cannot open file: " + path, line);
            file << content;
            if (!file)
                throw IOError(std::string(fnName) + "(): write failed: " + path, line);
        };

        // ---- json_read(path) → XObject -------------------------------------
        t["json_read"] = [readTextFile](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("json_read", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("json_read() expects a file path string", line);
            std::string text = readTextFile(args[0].asString(), "json_read", line);
            try
            {
                json::Value val = json::parse(text);
                return json_internal::jsonToXObject(val);
            }
            catch (const json::ParseError &e)
            {
                throw RuntimeError("json_read: " + std::string(e.what()), line);
            }
        };

        // ---- json_write(path, val) → none ----------------------------------
        t["json_write"] = [writeTextFile](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("json_write", 2, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("json_write() first argument must be a file path string", line);
            std::unordered_set<const void *> visited;
            std::string jsonStr;
            try
            {
                json::Value v = json_internal::xobjectToJson(args[1], visited, line);
                jsonStr = json::stringify(v, 2) + "\n";
            }
            catch (const std::invalid_argument &e)
            {
                throw ValueError(e.what(), line);
            }
            writeTextFile(args[0].asString(), jsonStr, "json_write", line);
            return XObject::makeNone();
        };

        auto parseCsvToXObject = [](const std::string &csvText, char sep, int line) -> XObject
        {
            json_internal::CsvParser parser(csvText, sep, line);
            auto rows = parser.parseAll();
            if (rows.empty())
                return XObject::makeList();
            std::vector<std::string> headers = rows[0];
            std::vector<XObject> result;
            for (size_t r = 1; r < rows.size(); ++r)
            {
                XMap rowMap;
                for (size_t c = 0; c < headers.size(); ++c)
                {
                    std::string val = (c < rows[r].size()) ? rows[r][c] : "";
                    rowMap.set(headers[c], XObject::makeString(val));
                }
                result.push_back(XObject::makeMap(std::move(rowMap)));
            }
            return XObject::makeList(std::move(result));
        };

        auto csvStringifyFn = [](const XObject &data, char sep, const char *fnName, int line) -> std::string
        {
            XList rows;
            {
                auto lk = data.lock();
                rows = data.asList();
            }
            if (rows.empty())
                return "";
            for (const auto &row : rows)
            {
                if (!row.isMap())
                    throw TypeError(std::string(fnName) + "() list elements must be maps", line);
            }
            std::vector<std::string> headers;
            {
                auto lk = rows[0].lock();
                for (auto it = rows[0].asMap().begin(); it.valid(); it.next())
                {
                    if (!it.key().isString())
                        throw TypeError(std::string(fnName) + "() map keys must be strings", line);
                    headers.push_back(it.key().asString());
                }
            }
            auto escapeField = [sep](const std::string &s, bool forceQuoteIfEmpty) -> std::string
            {
                bool needsQuote = forceQuoteIfEmpty && s.empty();
                if (!needsQuote)
                {
                    for (char c : s)
                        if (c == sep || c == '"' || c == '\n' || c == '\r')
                        {
                            needsQuote = true;
                            break;
                        }
                }
                if (!needsQuote)
                    return s;
                std::string result = "\"";
                for (char c : s)
                {
                    if (c == '"')
                        result += "\"\"";
                    else
                        result += c;
                }
                result += "\"";
                return result;
            };
            std::ostringstream oss;
            for (size_t i = 0; i < headers.size(); ++i)
            {
                if (i > 0)
                    oss << sep;
                oss << escapeField(headers[i], headers.size() == 1);
            }
            oss << "\n";
            for (const auto &row : rows)
            {
                for (size_t i = 0; i < headers.size(); ++i)
                {
                    if (i > 0)
                        oss << sep;
                    XObject valCopy;
                    bool hasVal = false;
                    {
                        auto lk = row.lock();
                        const XObject *val = row.asMap().get(headers[i]);
                        if (val)
                        {
                            valCopy = *val;
                            hasVal = true;
                        }
                    }
                    oss << escapeField(hasVal ? valCopy.toString() : "", headers.size() == 1);
                }
                oss << "\n";
            }
            return oss.str();
        };

        // ---- csv_parse(str, sep=",") → list of maps ------------------------
        t["csv_parse"] = [parseCsvToXObject](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 1 || args.size() > 2)
                throw ArityError("csv_parse", args.size() > 2 ? 2 : 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("csv_parse() expects a CSV string", line);
            char sep = ',';
            if (args.size() == 2)
            {
                if (!args[1].isString() || args[1].asString().size() != 1)
                    throw TypeError("csv_parse() separator must be a single character string", line);
                sep = args[1].asString()[0];
            }
            return parseCsvToXObject(args[0].asString(), sep, line);
        };

        // ---- csv_read(path, sep=",") → list of maps ------------------------
        t["csv_read"] = [readTextFile, parseCsvToXObject](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 1 || args.size() > 2)
                throw ArityError("csv_read", args.size() > 2 ? 2 : 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("csv_read() expects a file path string", line);
            char sep = ',';
            if (args.size() == 2)
            {
                if (!args[1].isString() || args[1].asString().size() != 1)
                    throw TypeError("csv_read() separator must be a single character string", line);
                sep = args[1].asString()[0];
            }
            return parseCsvToXObject(readTextFile(args[0].asString(), "csv_read", line), sep, line);
        };

        // ---- csv_write(path, data[, sep]) → none ---------------------------
        // data: list of maps; writes header from first map's keys
        t["csv_write"] = [csvStringifyFn, writeTextFile](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 2 || args.size() > 3)
                throw ArityError("csv_write", args.size() > 3 ? 3 : 2, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("csv_write() first argument must be a file path string", line);
            if (!args[1].isList())
                throw TypeError("csv_write() second argument must be a list of maps", line);
            char sep = ',';
            if (args.size() == 3)
            {
                if (!args[2].isString() || args[2].asString().size() != 1)
                    throw TypeError("csv_write() separator must be a single character string", line);
                sep = args[2].asString()[0];
            }
            std::string csv = csvStringifyFn(args[1], sep, "csv_write", line);
            writeTextFile(args[0].asString(), csv, "csv_write", line);
            return XObject::makeNone();
        };

        // ---- toml_read(path) → map -----------------------------------------
        t["toml_read"] = [readTextFile](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("toml_read", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("toml_read() expects a file path string", line);
            json_internal::TomlParser parser(readTextFile(args[0].asString(), "toml_read", line), line);
            return parser.parse();
        };

        // ---- yaml_read(path) → map/list ------------------------------------
        t["yaml_read"] = [readTextFile](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("yaml_read", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("yaml_read() expects a file path string", line);
            json_internal::YamlParser parser(readTextFile(args[0].asString(), "yaml_read", line), line);
            return parser.parse();
        };

        // ---- csv_stringify(data[, sep]) → string ---------------------------
        t["csv_stringify"] = [csvStringifyFn](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 1 || args.size() > 2)
                throw ArityError("csv_stringify", args.size() > 2 ? 2 : 1, (int)args.size(), line);
            if (!args[0].isList())
                throw TypeError("csv_stringify() first argument must be a list of maps", line);
            char sep = ',';
            if (args.size() == 2)
            {
                if (!args[1].isString() || args[1].asString().size() != 1)
                    throw TypeError("csv_stringify() separator must be a single character string", line);
                sep = args[1].asString()[0];
            }
            return XObject::makeString(csvStringifyFn(args[0], sep, "csv_stringify", line));
        };

        // ---- toml_parse(str) → map -----------------------------------------
        t["toml_parse"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("toml_parse", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("toml_parse() expects a TOML string", line);
            json_internal::TomlParser parser(args[0].asString(), line);
            return parser.parse();
        };

        auto tomlStringifyFn = [](const XObject &rootObj, int line) -> std::string
        {
            if (!rootObj.isMap())
                throw TypeError("toml_stringify() expects a map", line);
            auto escStr = [](const std::string &s) -> std::string
            {
                std::string out = "\"";
                for (unsigned char uc : s)
                {
                    char c = static_cast<char>(uc);
                    if (c == '\\') out += "\\\\";
                    else if (c == '"') out += "\\\"";
                    else if (c == '\n') out += "\\n";
                    else if (c == '\r') out += "\\r";
                    else if (c == '\t') out += "\\t";
                    else if (c == '\b') out += "\\b";
                    else if (c == '\f') out += "\\f";
                    else if (uc < 0x20)
                    {
                        char buf[7];
                        std::snprintf(buf, sizeof(buf), "\\u%04x", uc);
                        out += buf;
                    }
                    else out += c;
                }
                out += "\"";
                return out;
            };
            auto escKey = [&escStr](const std::string &k) -> std::string
            {
                if (k.empty())
                    return "\"\"";
                for (unsigned char c : k)
                {
                    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                          (c >= '0' && c <= '9') || c == '_' || c == '-'))
                        return escStr(k);
                }
                return k;
            };
            struct CycleGuard
            {
                std::unordered_set<const void *> &s;
                const void *p;
                ~CycleGuard() { if (p) s.erase(p); }
            };
            std::unordered_set<const void *> visited;
            auto enterCycle = [&](const XObject &v) -> const void *
            {
                bool isCont = v.isList() || v.isTuple() || v.isMap() || v.isSet() || v.isFrozenSet() || v.isInstance();
                if (!isCont)
                    return nullptr;
                const void *ptr = v.rawData();
                if (!visited.insert(ptr).second)
                    throw ValueError("toml_stringify(): circular reference detected", line);
                return ptr;
            };
            std::function<std::string(const XObject &)> serVal;
            serVal = [&](const XObject &v) -> std::string
            {
                CycleGuard guard{visited, enterCycle(v)};
                if (v.isBool()) return v.asBool() ? "true" : "false";
                if (v.isInt()) return std::to_string(v.asInt());
                if (v.isFloat())
                {
                    double d = v.asFloat();
                    if (std::isnan(d)) return "nan";
                    if (std::isinf(d)) return d > 0 ? "inf" : "-inf";
                    std::ostringstream os;
                    os << d;
                    std::string s = os.str();
                    if (s.find('.') == std::string::npos && s.find('e') == std::string::npos && s.find('E') == std::string::npos)
                        s += ".0";
                    return s;
                }
                if (v.isString()) return escStr(v.asString());
                if (v.isList())
                {
                    XList snap;
                    {
                        auto lk = v.lock();
                        snap = v.asList();
                    }
                    std::string out = "[";
                    for (size_t i = 0; i < snap.size(); ++i)
                    {
                        if (i > 0) out += ", ";
                        out += serVal(snap[i]);
                    }
                    out += "]";
                    return out;
                }
                if (v.isMap())
                {
                    std::vector<std::pair<std::string, XObject>> entries;
                    {
                        auto lk = v.lock();
                        for (auto it = v.asMap().begin(); it.valid(); it.next())
                            entries.emplace_back(it.key().toString(), it.value());
                    }
                    std::string out = "{";
                    for (size_t i = 0; i < entries.size(); ++i)
                    {
                        if (i > 0) out += ", ";
                        out += escKey(entries[i].first) + " = " + serVal(entries[i].second);
                    }
                    out += "}";
                    return out;
                }
                return escStr(v.toString());
            };
            std::ostringstream oss;
            std::function<void(const XObject &, const std::string &)> writeTable;
            writeTable = [&](const XObject &mapObj, const std::string &prefix)
            {
                CycleGuard guard{visited, enterCycle(mapObj)};
                std::vector<std::pair<std::string, XObject>> scalars;
                std::vector<std::pair<std::string, XObject>> subTables;
                {
                    auto lk = mapObj.lock();
                    const auto &m = mapObj.asMap();
                    for (auto it = m.begin(); it.valid(); it.next())
                    {
                        std::string k = it.key().toString();
                        if (it.value().isMap())
                            subTables.emplace_back(k, it.value());
                        else
                            scalars.emplace_back(k, it.value());
                    }
                }
                for (const auto &kv : scalars)
                    oss << escKey(kv.first) << " = " << serVal(kv.second) << "\n";
                for (const auto &st : subTables)
                {
                    std::string seg = escKey(st.first);
                    std::string fullPrefix = prefix.empty() ? seg : (prefix + "." + seg);
                    oss << "\n[" << fullPrefix << "]\n";
                    writeTable(st.second, fullPrefix);
                }
            };
            writeTable(rootObj, "");
            return oss.str();
        };

        // ---- toml_stringify(map) → string ----------------------------------
        t["toml_stringify"] = [tomlStringifyFn](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("toml_stringify", 1, (int)args.size(), line);
            return XObject::makeString(tomlStringifyFn(args[0], line));
        };

        // ---- toml_write(path, map) → none ----------------------------------
        t["toml_write"] = [tomlStringifyFn, writeTextFile](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("toml_write", 2, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("toml_write() first argument must be a file path string", line);
            writeTextFile(args[0].asString(), tomlStringifyFn(args[1], line), "toml_write", line);
            return XObject::makeNone();
        };

        // ---- yaml_parse(str) → map/list ------------------------------------
        t["yaml_parse"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("yaml_parse", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("yaml_parse() expects a YAML string", line);
            json_internal::YamlParser parser(args[0].asString(), line);
            return parser.parse();
        };

        auto yamlStringifyFn = [](const XObject &rootObj, int line) -> std::string
        {
            auto isNumericLike = [](const std::string &s) -> bool
            {
                if (s.empty())
                    return false;
                size_t idx = 0;
                if (s[0] == '+' || s[0] == '-')
                    idx = 1;
                if (idx >= s.size())
                    return false;
                bool hasDigit = false;
                bool hasDot = false;
                for (size_t i = idx; i < s.size(); ++i)
                {
                    if (s[i] >= '0' && s[i] <= '9')
                        hasDigit = true;
                    else if (s[i] == '.' && !hasDot)
                        hasDot = true;
                    else
                        return false;
                }
                return hasDigit;
            };
            auto escScalar = [&isNumericLike](const std::string &s) -> std::string
            {
                bool quote = s.empty() || s.front() == ' ' || s.back() == ' ' ||
                             s.front() == '\t' || s.back() == '\t';
                if (!quote)
                {
                    if (s == "true" || s == "false" || s == "True" || s == "False" ||
                        s == "TRUE" || s == "FALSE" || s == "null" || s == "Null" ||
                        s == "NULL" || s == "~" || s == "yes" || s == "no" ||
                        s == "Yes" || s == "No" || s == "YES" || s == "NO" ||
                        s == "on" || s == "off" || s == "On" || s == "Off" ||
                        s == "ON" || s == "OFF" || s == ".inf" || s == "-.inf" ||
                        s == "+.inf" || s == ".nan" || isNumericLike(s))
                    {
                        quote = true;
                    }
                }
                if (!quote)
                {
                    char f = s.front();
                    if (f == '-' || f == '?' || f == '&' || f == '*' || f == '!' ||
                        f == '|' || f == '>' || f == '%' || f == '@' || f == '`')
                    {
                        quote = true;
                    }
                }
                if (!quote)
                {
                    for (char c : s)
                    {
                        if (c == ':' || c == '#' || c == '\n' || c == '\r' || c == '\t' ||
                            c == '\\' || c == '"' || c == '\'' || c == '[' || c == ']' ||
                            c == '{' || c == '}' || c == ',')
                        {
                            quote = true;
                            break;
                        }
                    }
                }
                if (!quote)
                    return s;
                std::string out = "\"";
                for (char c : s)
                {
                    if (c == '\\') out += "\\\\";
                    else if (c == '"') out += "\\\"";
                    else if (c == '\n') out += "\\n";
                    else if (c == '\r') out += "\\r";
                    else if (c == '\t') out += "\\t";
                    else out += c;
                }
                out += "\"";
                return out;
            };
            struct CycleGuard
            {
                std::unordered_set<const void *> &s;
                const void *p;
                ~CycleGuard() { if (p) s.erase(p); }
            };
            std::unordered_set<const void *> visited;
            auto enterCycle = [&](const XObject &v) -> const void *
            {
                bool isCont = v.isList() || v.isTuple() || v.isMap() || v.isSet() || v.isFrozenSet() || v.isInstance();
                if (!isCont)
                    return nullptr;
                const void *ptr = v.rawData();
                if (!visited.insert(ptr).second)
                    throw ValueError("yaml_stringify(): circular reference detected", line);
                return ptr;
            };
            auto isEmptyContainer = [](const XObject &v) -> bool
            {
                if (v.isList())
                {
                    auto lk = v.lock();
                    return v.asList().empty();
                }
                if (v.isMap())
                {
                    auto lk = v.lock();
                    return v.asMap().size() == 0;
                }
                return false;
            };
            std::function<void(const XObject &, int, std::ostringstream &)> ser;
            ser = [&](const XObject &v, int indent, std::ostringstream &oss)
            {
                CycleGuard guard{visited, enterCycle(v)};
                std::string pad(static_cast<size_t>(indent), ' ');
                if (v.isNone()) { oss << "null"; return; }
                if (v.isBool()) { oss << (v.asBool() ? "true" : "false"); return; }
                if (v.isInt()) { oss << v.asInt(); return; }
                if (v.isFloat()) { oss << v.asFloat(); return; }
                if (v.isString()) { oss << escScalar(v.asString()); return; }
                if (v.isList())
                {
                    XList lst;
                    {
                        auto lk = v.lock();
                        lst = v.asList();
                    }
                    if (lst.empty()) { oss << "[]"; return; }
                    for (size_t i = 0; i < lst.size(); ++i)
                    {
                        if (i > 0) oss << "\n";
                        oss << pad << "- ";
                        if ((lst[i].isMap() || lst[i].isList()) && !isEmptyContainer(lst[i]))
                        {
                            oss << "\n";
                            ser(lst[i], indent + 2, oss);
                        }
                        else
                        {
                            ser(lst[i], 0, oss);
                        }
                    }
                    return;
                }
                if (v.isMap())
                {
                    std::vector<std::pair<std::string, XObject>> entries;
                    {
                        auto lk = v.lock();
                        const auto &m = v.asMap();
                        for (auto it = m.begin(); it.valid(); it.next())
                            entries.emplace_back(it.key().toString(), it.value());
                    }
                    if (entries.empty()) { oss << "{}"; return; }
                    for (size_t i = 0; i < entries.size(); ++i)
                    {
                        if (i > 0) oss << "\n";
                        oss << pad << escScalar(entries[i].first) << ":";
                        if ((entries[i].second.isMap() || entries[i].second.isList()) &&
                            !isEmptyContainer(entries[i].second))
                        {
                            oss << "\n";
                            ser(entries[i].second, indent + 2, oss);
                        }
                        else
                        {
                            oss << " ";
                            ser(entries[i].second, 0, oss);
                        }
                    }
                    return;
                }
                oss << escScalar(v.toString());
            };
            std::ostringstream oss;
            ser(rootObj, 0, oss);
            oss << "\n";
            return oss.str();
        };

        // ---- yaml_stringify(val) → string ----------------------------------
        t["yaml_stringify"] = [yamlStringifyFn](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("yaml_stringify", 1, (int)args.size(), line);
            return XObject::makeString(yamlStringifyFn(args[0], line));
        };

        // ---- yaml_write(path, val) → none ----------------------------------
        t["yaml_write"] = [yamlStringifyFn, writeTextFile](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("yaml_write", 2, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("yaml_write() first argument must be a file path string", line);
            writeTextFile(args[0].asString(), yamlStringifyFn(args[1], line), "yaml_write", line);
            return XObject::makeNone();
        };
    }

} // namespace xell
