#pragma once

// =============================================================================
// Bytes builtins — encode, decode, byte_at, byte_len, bytes, bytes_from
// =============================================================================

#include "builtin_registry.hpp"
#include <algorithm>

namespace xell
{

    inline void registerBytesBuiltins(BuiltinTable &t)
    {
        auto validateUtf8Encoding = [](const XObject &arg, const char *fnName, int line)
        {
            if (!arg.isString())
                throw TypeError(std::string(fnName) + "() encoding must be a string", line);
            std::string enc = arg.asString();
            std::transform(enc.begin(), enc.end(), enc.begin(), [](unsigned char c)
                           { return static_cast<char>(std::tolower(c)); });
            if (enc != "utf-8" && enc != "utf8")
                throw ValueError(std::string(fnName) + "() unsupported encoding '" + arg.asString() + "' (supported: utf-8)", line);
        };

        // bytes(value) — convert string to bytes, or create empty bytes
        t["bytes"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.empty())
                return XObject::makeBytes(std::string(""));
            if (args.size() != 1)
                throw ArityError("bytes", 1, (int)args.size(), line);
            if (args[0].isString())
                return XObject::makeBytes(args[0].asString());
            if (args[0].isBytes())
                return args[0]; // already bytes
            if (args[0].isList())
            {
                // Convert list of ints to bytes
                XList listCopy;
                {
                    auto lk = args[0].lock();
                    listCopy = args[0].asList();
                }
                std::vector<uint8_t> data;
                data.reserve(listCopy.size());
                for (const auto &elem : listCopy)
                {
                    if (!elem.isInt())
                        throw TypeError("bytes() from list requires int elements, got " +
                                            std::string(xtype_name(elem.type())),
                                        line);
                    int64_t val = elem.asInt();
                    if (val < 0 || val > 255)
                        throw ValueError("bytes() element out of range (0-255): " +
                                             std::to_string(val),
                                         line);
                    data.push_back(static_cast<uint8_t>(val));
                }
                return XObject::makeBytes(std::move(data));
            }
            throw TypeError("bytes() expects a string, list of ints, or bytes, got " +
                                std::string(xtype_name(args[0].type())),
                            line);
        };

        // encode(string[, encoding]) — encode string to bytes (UTF-8 default)
        t["encode"] = [validateUtf8Encoding](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 1 || args.size() > 2)
                throw ArityError("encode", args.size() > 2 ? 2 : 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("encode() expects a string, got " +
                                    std::string(xtype_name(args[0].type())),
                                line);
            if (args.size() == 2)
                validateUtf8Encoding(args[1], "encode", line);
            return XObject::makeBytes(args[0].asString());
        };

        // decode(bytes[, encoding]) — decode bytes to string (UTF-8 default)
        t["decode"] = [validateUtf8Encoding](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 1 || args.size() > 2)
                throw ArityError("decode", args.size() > 2 ? 2 : 1, (int)args.size(), line);
            if (!args[0].isBytes())
                throw TypeError("decode() expects bytes, got " +
                                    std::string(xtype_name(args[0].type())),
                                line);
            if (args.size() == 2)
                validateUtf8Encoding(args[1], "decode", line);
            const auto &data = args[0].asBytes().data;
            return XObject::makeString(std::string(data.begin(), data.end()));
        };

        // byte_at(bytes, index) — get byte value at index (returns int 0-255)
        t["byte_at"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("byte_at", 2, (int)args.size(), line);
            if (!args[0].isBytes())
                throw TypeError("byte_at() expects bytes as first argument", line);
            if (!args[1].isInt())
                throw TypeError("byte_at() expects an integer index", line);

            const auto &data = args[0].asBytes().data;
            int64_t origIdx = args[1].asInt();
            int64_t sz = static_cast<int64_t>(data.size());
            int64_t idx = origIdx < 0 ? origIdx + sz : origIdx;
            if (idx < 0 || idx >= sz)
                throw IndexError("byte index " + std::to_string(origIdx) + " out of range (size " +
                                     std::to_string(data.size()) + ")",
                                 line);
            return XObject::makeInt(static_cast<int64_t>(data[static_cast<size_t>(idx)]));
        };

        // byte_len(bytes) — get byte length
        t["byte_len"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("byte_len", 1, (int)args.size(), line);
            if (!args[0].isBytes())
                throw TypeError("byte_len() expects bytes, got " +
                                    std::string(xtype_name(args[0].type())),
                                line);
            return XObject::makeInt(static_cast<int64_t>(args[0].asBytes().data.size()));
        };

        // bytes_concat(a, b) — concatenate two byte strings
        t["bytes_concat"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("bytes_concat", 2, (int)args.size(), line);
            if (!args[0].isBytes() || !args[1].isBytes())
                throw TypeError("bytes_concat() expects two bytes arguments", line);
            std::vector<uint8_t> result = args[0].asBytes().data;
            const auto &rhs = args[1].asBytes().data;
            result.insert(result.end(), rhs.begin(), rhs.end());
            return XObject::makeBytes(std::move(result));
        };

        // bytes_slice(bytes, start[, end]) — slice bytes
        t["bytes_slice"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 2 || args.size() > 3)
                throw ArityError("bytes_slice", args.size() > 3 ? 3 : 2, (int)args.size(), line);
            if (!args[0].isBytes())
                throw TypeError("bytes_slice() expects bytes as first argument", line);
            if (!args[1].isInt())
                throw TypeError("bytes_slice() expects an integer start index", line);
            if (args.size() == 3 && !args[2].isInt())
                throw TypeError("bytes_slice() expects an integer end index", line);

            const auto &data = args[0].asBytes().data;
            int64_t sz = static_cast<int64_t>(data.size());
            int64_t start = args[1].asInt();
            int64_t end = (args.size() == 3) ? args[2].asInt() : sz;

            if (start < 0)
                start += sz;
            if (end < 0)
                end += sz;
            start = std::max<int64_t>(0, std::min(start, sz));
            end = std::max<int64_t>(0, std::min(end, sz));

            if (start >= end)
                return XObject::makeBytes(std::vector<uint8_t>{});

            std::vector<uint8_t> slice(data.begin() + static_cast<size_t>(start),
                                       data.begin() + static_cast<size_t>(end));
            return XObject::makeBytes(std::move(slice));
        };

        // to_bytes(value) — alias for bytes()
        t["to_bytes"] = t["bytes"];

        // bytes_to_hex(bytes) → lowercase hex string
        t["bytes_to_hex"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("bytes_to_hex", 1, (int)args.size(), line);
            if (!args[0].isBytes())
                throw TypeError("bytes_to_hex() expects bytes", line);
            static const char *hex = "0123456789abcdef";
            const auto &data = args[0].asBytes().data;
            std::string out;
            out.reserve(data.size() * 2);
            for (uint8_t b : data)
            {
                out.push_back(hex[(b >> 4) & 0x0F]);
                out.push_back(hex[b & 0x0F]);
            }
            return XObject::makeString(std::move(out));
        };

        // hex_to_bytes(str) → bytes
        t["hex_to_bytes"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("hex_to_bytes", 1, (int)args.size(), line);
            if (!args[0].isString())
                throw TypeError("hex_to_bytes() expects a hex string", line);
            const std::string &s = args[0].asString();
            if (s.size() % 2 != 0)
                throw ValueError("hex_to_bytes() hex string must have even length", line);
            auto hexVal = [](char c) -> int
            {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
                if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
                return -1;
            };
            std::vector<uint8_t> data;
            data.reserve(s.size() / 2);
            for (size_t i = 0; i < s.size(); i += 2)
            {
                int hi = hexVal(s[i]);
                int lo = hexVal(s[i + 1]);
                if (hi < 0 || lo < 0)
                    throw ValueError("hex_to_bytes() invalid hex character", line);
                data.push_back(static_cast<uint8_t>((hi << 4) | lo));
            }
            return XObject::makeBytes(std::move(data));
        };

        // bytes_to_list(bytes) → list of ints 0..255
        t["bytes_to_list"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("bytes_to_list", 1, (int)args.size(), line);
            if (!args[0].isBytes())
                throw TypeError("bytes_to_list() expects bytes", line);
            const auto &data = args[0].asBytes().data;
            XList out;
            out.reserve(data.size());
            for (uint8_t b : data)
                out.push_back(XObject::makeInt(static_cast<int64_t>(b)));
            return XObject::makeList(std::move(out));
        };

        // bytes_find(bytes, sub) → index or -1
        t["bytes_find"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("bytes_find", 2, (int)args.size(), line);
            if (!args[0].isBytes() || !args[1].isBytes())
                throw TypeError("bytes_find() expects two bytes arguments", line);
            const auto &hay = args[0].asBytes().data;
            const auto &needle = args[1].asBytes().data;
            if (needle.empty())
                return XObject::makeInt(0);
            auto it = std::search(hay.begin(), hay.end(), needle.begin(), needle.end());
            if (it == hay.end())
                return XObject::makeInt(-1);
            return XObject::makeInt(static_cast<int64_t>(std::distance(hay.begin(), it)));
        };

        // bytes_contains(bytes, sub_or_byte) → bool
        t["bytes_contains"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("bytes_contains", 2, (int)args.size(), line);
            if (!args[0].isBytes())
                throw TypeError("bytes_contains() expects bytes as first argument", line);
            const auto &hay = args[0].asBytes().data;
            if (args[1].isInt())
            {
                int64_t v = args[1].asInt();
                if (v < 0 || v > 255)
                    return XObject::makeBool(false);
                uint8_t b = static_cast<uint8_t>(v);
                return XObject::makeBool(std::find(hay.begin(), hay.end(), b) != hay.end());
            }
            if (args[1].isBytes())
            {
                const auto &needle = args[1].asBytes().data;
                if (needle.empty())
                    return XObject::makeBool(true);
                return XObject::makeBool(std::search(hay.begin(), hay.end(), needle.begin(), needle.end()) != hay.end());
            }
            throw TypeError("bytes_contains() second argument must be bytes or int", line);
        };
    }

} // namespace xell
