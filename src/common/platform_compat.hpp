#pragma once

// =============================================================================
// platform_compat.hpp — small portability layer.
//
//  * checked integer arithmetic (GCC/Clang builtins elsewhere, manual on MSVC)
//  * on Windows: thin equivalents for the handful of POSIX calls the codebase
//    uses directly (popen, localtime_r, setenv, usleep, realpath, ...), so
//    each call site behaves the same on every OS.
//
// Anything bigger (processes, sockets, system info) lives in src/os/.
// =============================================================================

#include <cstdint>
#include <limits>
#include <type_traits>

namespace xell
{
    // Returns true on overflow (same contract as __builtin_*_overflow).
    template <typename T>
    inline bool checkedAdd(T a, T b, T *out)
    {
#if defined(__GNUC__) || defined(__clang__)
        return __builtin_add_overflow(a, b, out);
#else
        static_assert(std::is_integral<T>::value, "integral only");
        using U = typename std::make_unsigned<T>::type;
        T r = static_cast<T>(static_cast<U>(a) + static_cast<U>(b));
        *out = r;
        if (std::is_signed<T>::value)
            return (a >= 0 && b >= 0 && r < 0) || (a < 0 && b < 0 && r >= 0);
        return static_cast<U>(r) < static_cast<U>(a);
#endif
    }

    template <typename T>
    inline bool checkedSub(T a, T b, T *out)
    {
#if defined(__GNUC__) || defined(__clang__)
        return __builtin_sub_overflow(a, b, out);
#else
        static_assert(std::is_integral<T>::value, "integral only");
        using U = typename std::make_unsigned<T>::type;
        T r = static_cast<T>(static_cast<U>(a) - static_cast<U>(b));
        *out = r;
        if (std::is_signed<T>::value)
            return (a >= 0 && b < 0 && r < 0) || (a < 0 && b >= 0 && r >= 0);
        return static_cast<U>(a) < static_cast<U>(b);
#endif
    }

    template <typename T>
    inline bool checkedMul(T a, T b, T *out)
    {
#if defined(__GNUC__) || defined(__clang__)
        return __builtin_mul_overflow(a, b, out);
#else
        static_assert(std::is_integral<T>::value, "integral only");
        using U = typename std::make_unsigned<T>::type;
        *out = static_cast<T>(static_cast<U>(a) * static_cast<U>(b));
        if (a == 0 || b == 0)
            return false;
        if (std::is_signed<T>::value)
        {
            const T mx = std::numeric_limits<T>::max();
            const T mn = std::numeric_limits<T>::min();
            if (a > 0)
                return b > 0 ? a > mx / b : b < mn / a;
            return b > 0 ? a < mn / b : (a != 0 && b < mx / a);
        }
        return static_cast<U>(a) > std::numeric_limits<U>::max() / static_cast<U>(b);
#endif
    }
} // namespace xell

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <direct.h>
#include <io.h>
#include <process.h>
#include <chrono>
#include <thread>

#ifndef popen
#define popen _popen
#endif
#ifndef pclose
#define pclose _pclose
#endif

inline struct tm *localtime_r(const time_t *t, struct tm *out)
{
    return localtime_s(out, t) == 0 ? out : nullptr;
}
inline struct tm *gmtime_r(const time_t *t, struct tm *out)
{
    return gmtime_s(out, t) == 0 ? out : nullptr;
}
inline time_t timegm(struct tm *tm) { return _mkgmtime(tm); }

inline int setenv(const char *name, const char *value, int overwrite)
{
    if (!overwrite && std::getenv(name))
        return 0;
    return _putenv_s(name, value) == 0 ? 0 : -1;
}
inline int unsetenv(const char *name) { return _putenv_s(name, "") == 0 ? 0 : -1; }

inline int usleep(unsigned long long usec)
{
    std::this_thread::sleep_for(std::chrono::microseconds(usec));
    return 0;
}

// realpath(path, nullptr) → malloc'd absolute path (caller frees), like POSIX.
inline char *realpath(const char *path, char *resolved)
{
    return _fullpath(resolved, path, resolved ? 260 : 0);
}
#endif // _WIN32
