#pragma once

// =============================================================================
// Hash builtins — hash(), is_hashable(), hash_seed()
// =============================================================================
//
// Provides user-facing hash functions. Users can specify the algorithm:
//   hash(value)               — uses FNV-1a (default)
//   hash(value, "djb2")       — uses DJB2
//   hash(value, "murmur3")    — uses MurmurHash3 (64-bit)
//   hash(value, "siphash")    — uses SipHash-2-4
//   is_hashable(value)        — returns true if value can be used as set/map key
//   hash_seed(value, seed)    — FNV-1a with a custom seed (for randomized hashing)
//   hash_seed(value, seed, "djb2") — seeded DJB2
//
// =============================================================================

#include "builtin_registry.hpp"
#include <array>
#include <cstring>

namespace xell
{

    inline std::string computeSha256Hex(const uint8_t *data, size_t len)
    {
        static constexpr uint32_t K[64] = {
            0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
            0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
            0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
            0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
            0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
            0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
            0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
            0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
        uint32_t H[8] = {
            0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
            0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
        auto rotr = [](uint32_t x, uint32_t n) -> uint32_t { return (x >> n) | (x << (32 - n)); };
        auto processBlock = [&](const uint8_t *block)
        {
            uint32_t w[64];
            for (int i = 0; i < 16; ++i)
            {
                w[i] = (static_cast<uint32_t>(block[i * 4]) << 24) |
                       (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
                       (static_cast<uint32_t>(block[i * 4 + 2]) << 8) |
                       static_cast<uint32_t>(block[i * 4 + 3]);
            }
            for (int i = 16; i < 64; ++i)
            {
                uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
                uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
                w[i] = w[i - 16] + s0 + w[i - 7] + s1;
            }
            uint32_t a = H[0], b = H[1], c = H[2], d = H[3], e = H[4], f = H[5], g = H[6], h = H[7];
            for (int i = 0; i < 64; ++i)
            {
                uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
                uint32_t ch = (e & f) ^ ((~e) & g);
                uint32_t t1 = h + S1 + ch + K[i] + w[i];
                uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
                uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
                uint32_t t2 = S0 + maj;
                h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
            }
            H[0] += a; H[1] += b; H[2] += c; H[3] += d;
            H[4] += e; H[5] += f; H[6] += g; H[7] += h;
        };

        size_t fullBlocksEnd = (len / 64) * 64;
        for (size_t chunk = 0; chunk < fullBlocksEnd; chunk += 64)
            processBlock(data + chunk);

        uint8_t tail[128] = {};
        size_t rem = len - fullBlocksEnd;
        if (rem > 0)
            std::memcpy(tail, data + fullBlocksEnd, rem);
        tail[rem] = 0x80;
        size_t paddedLen = (rem < 56) ? 64 : 128;
        uint64_t bitLen = static_cast<uint64_t>(len) * 8ULL;
        for (int i = 0; i < 8; ++i)
            tail[paddedLen - 8 + i] = static_cast<uint8_t>((bitLen >> ((7 - i) * 8)) & 0xFF);
        for (size_t offset = 0; offset < paddedLen; offset += 64)
            processBlock(tail + offset);
        static const char *hex = "0123456789abcdef";
        std::string out;
        out.reserve(64);
        for (int i = 0; i < 8; ++i)
        {
            for (int b = 7; b >= 0; --b)
                out.push_back(hex[(H[i] >> (b * 4)) & 0xF]);
        }
        return out;
    }

    inline size_t hashObjectSeeded(const XObject &val, size_t seed, const std::string &algo, int line)
    {
        if (!isHashable(val))
            throw HashError("cannot hash mutable type '" +
                                std::string(xtype_name(val.type())) + "'",
                            line);

        auto applySeeded = [&](const void *data, size_t len) -> size_t
        {
            if (algo == "fnv1a")
                return hash::fnv1a_seeded(data, len, seed);
            else if (algo == "djb2")
                return hash::djb2_seeded(data, len, seed);
            else
                throw ValueError("seeded hashing not supported for algorithm '" + algo +
                                     "' (available: fnv1a, djb2)",
                                 line);
        };

        auto hashDouble = [&](double d) -> size_t
        {
            if (!std::isnan(d) && d >= -9223372036854775808.0 &&
                d < 9223372036854775808.0 && d == std::trunc(d))
            {
                int64_t iv = static_cast<int64_t>(d);
                return applySeeded(&iv, sizeof(iv));
            }
            if (d == 0.0)
                d = 0.0;
            return applySeeded(&d, sizeof(d));
        };

        switch (val.type())
        {
        case XType::NONE:
        {
            const char marker[] = "__xell_none__";
            return applySeeded(marker, sizeof(marker) - 1);
        }
        case XType::INT:
        {
            int64_t v = val.asInt();
            return applySeeded(&v, sizeof(v));
        }
        case XType::FLOAT:
            return hashDouble(val.asFloat());
        case XType::COMPLEX:
        {
            XComplex c = val.asComplex();
            if (c.imag == 0.0)
                return hashDouble(c.real);
            double parts[2] = {c.real == 0.0 ? 0.0 : c.real, c.imag};
            return applySeeded(parts, sizeof(parts));
        }
        case XType::BYTES:
        {
            const auto &b = val.asBytes().data;
            return applySeeded(b.data(), b.size());
        }
        case XType::BOOL:
        {
            uint8_t b = val.asBool() ? 1 : 0;
            return applySeeded(&b, 1);
        }
        case XType::STRING:
            return applySeeded(val.asString().c_str(), val.asString().size());
        case XType::TUPLE:
        {
            const char tseed[] = "__xell_tuple__";
            size_t h = applySeeded(tseed, sizeof(tseed) - 1);
            for (const auto &elem : val.asTuple())
            {
                size_t elemH = hashObjectSeeded(elem, seed, algo, line);
                h = hash::hash_combine(h, elemH);
            }
            return h;
        }
        case XType::FROZEN_SET:
        {
            const char fseed[] = "__xell_fset__";
            size_t h = applySeeded(fseed, sizeof(fseed) - 1);
            for (const auto &elem : val.asFrozenSet().elements())
            {
                h ^= hashObjectSeeded(elem, seed, algo, line);
            }
            return h;
        }
        case XType::INSTANCE:
        {
            auto cb = getInstanceHashCallback();
            int64_t ih = 0;
            if (cb && cb(val, ih))
                return applySeeded(&ih, sizeof(ih));
            throw HashError("cannot hash mutable type '" +
                                std::string(xtype_name(val.type())) + "'",
                            line);
        }
        default:
            throw HashError("cannot hash mutable type '" +
                                std::string(xtype_name(val.type())) + "'",
                            line);
        }
    }

    inline void registerHashBuiltins(BuiltinTable &t)
    {
        // hash(value [, algorithm])
        t["hash"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.empty() || args.size() > 2)
                throw ArityError("hash", args.size() > 2 ? 2 : 1, (int)args.size(), line);

            if (!isHashable(args[0]))
                throw HashError("cannot hash mutable type '" +
                                    std::string(xtype_name(args[0].type())) + "'",
                                line);

            // Determine algorithm
            hash::HashFn hashFn = hash::fnv1a; // default
            if (args.size() == 2)
            {
                if (!args[1].isString())
                    throw TypeError("hash() algorithm name must be a string", line);
                const std::string &algo = args[1].asString();
                if (algo == "fnv1a")
                    hashFn = hash::fnv1a;
                else if (algo == "djb2")
                    hashFn = hash::djb2;
                else if (algo == "murmur3")
                    hashFn = hash::murmur3;
                else if (algo == "siphash")
                    hashFn = hash::siphash;
                else
                    throw ValueError("unknown hash algorithm: '" + algo +
                                         "' (available: fnv1a, djb2, murmur3, siphash)",
                                     line);
            }

            size_t h = hashXObject(args[0], hashFn);
            return XObject::makeInt(static_cast<int64_t>(h));
        };

        // is_hashable(value)
        t["is_hashable"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("is_hashable", 1, (int)args.size(), line);
            return XObject::makeBool(isHashable(args[0]));
        };

        // hash_seed(value, seed [, algorithm])
        // Seeded hashing for randomized / per-session hash tables.
        // seed is a number. Algorithm defaults to FNV-1a.
        t["hash_seed"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() < 2 || args.size() > 3)
                throw ArityError("hash_seed", args.size() > 3 ? 3 : 2, (int)args.size(), line);

            if (!args[1].isNumber())
                throw TypeError("hash_seed() seed must be a number", line);

            size_t seed = 0;
            if (args[1].isInt())
            {
                seed = static_cast<size_t>(args[1].asInt());
            }
            else
            {
                double d = args[1].asFloat();
                if (!std::isfinite(d) || d < -9223372036854775808.0 || d >= 9223372036854775808.0)
                    throw ValueError("hash_seed() seed float out of int64 range or non-finite", line);
                seed = static_cast<size_t>(static_cast<int64_t>(d));
            }

            std::string algo = "fnv1a";
            if (args.size() == 3)
            {
                if (!args[2].isString())
                    throw TypeError("hash_seed() algorithm name must be a string", line);
                algo = args[2].asString();
            }

            size_t h = hashObjectSeeded(args[0], seed, algo, line);
            return XObject::makeInt(static_cast<int64_t>(h));
        };

        // sha256(str_or_bytes) → 64-char lowercase hex SHA-256 digest
        t["sha256"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("sha256", 1, (int)args.size(), line);
            if (args[0].isString())
            {
                const auto &s = args[0].asString();
                return XObject::makeString(computeSha256Hex(reinterpret_cast<const uint8_t *>(s.data()), s.size()));
            }
            if (args[0].isBytes())
            {
                const auto &b = args[0].asBytes().data;
                return XObject::makeString(computeSha256Hex(b.data(), b.size()));
            }
            throw TypeError("sha256() expects a string or bytes", line);
        };
    }

} // namespace xell
