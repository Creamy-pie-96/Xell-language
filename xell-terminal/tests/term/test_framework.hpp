#pragma once

// =============================================================================
// Minimal test framework for the terminal engine (no dependencies).
//   TEST(name) { CHECK(cond); CHECK_EQ(a, b); }
// =============================================================================

#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace tt
{
    struct Case
    {
        const char *name;
        std::function<void()> fn;
    };

    inline std::vector<Case> &registry()
    {
        static std::vector<Case> r;
        return r;
    }

    inline int &failures()
    {
        static int f = 0;
        return f;
    }

    struct Registrar
    {
        Registrar(const char *n, std::function<void()> f) { registry().push_back({n, std::move(f)}); }
    };

    inline std::string show(const std::string &s)
    {
        std::string o = "\"";
        for (char c : s)
        {
            if (c == '\n')
                o += "\\n";
            else if (c == '\x1b')
                o += "\\e";
            else if (c == '\r')
                o += "\\r";
            else
                o += c;
        }
        return o + "\"";
    }
    template <typename T>
    std::string show(const T &v)
    {
        std::ostringstream os;
        os << v;
        return os.str();
    }
} // namespace tt

#define TT_CAT2(a, b) a##b
#define TT_CAT(a, b) TT_CAT2(a, b)
#define TEST(name)                                                        \
    static void name();                                                   \
    static tt::Registrar TT_CAT(reg_, name)(#name, name);                 \
    static void name()

#define CHECK(cond)                                                                     \
    do                                                                                  \
    {                                                                                   \
        if (!(cond))                                                                    \
        {                                                                               \
            ++tt::failures();                                                           \
            std::cerr << "  FAIL " << __FILE__ << ":" << __LINE__ << ": " #cond "\n";   \
        }                                                                               \
    } while (0)

#define CHECK_EQ(a, b)                                                                              \
    do                                                                                              \
    {                                                                                               \
        auto _va = (a);                                                                             \
        auto _vb = (b);                                                                             \
        if (!(_va == _vb))                                                                          \
        {                                                                                           \
            ++tt::failures();                                                                       \
            std::cerr << "  FAIL " << __FILE__ << ":" << __LINE__ << ": " #a " == " #b "\n"         \
                      << "       got " << tt::show(_va) << "\n  expected " << tt::show(_vb) << "\n"; \
        }                                                                                           \
    } while (0)
