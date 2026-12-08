#pragma once

// =============================================================================
// DateTime builtins — now, timestamp, timestamp_ms, format_date, parse_date,
//                     sleep, sleep_sec, time_since
// =============================================================================

#include "builtin_registry.hpp"
#include <chrono>
#include <thread>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <cmath>
#include <limits>

namespace xell
{

    namespace datetime_internal
    {
        inline bool isLeapYearCivil(int64_t y)
        {
            return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
        }

        inline int daysInMonth(int64_t y, int m)
        {
            static const int mdays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
            if (m < 1 || m > 12)
                return 0;
            if (m == 2 && isLeapYearCivil(y))
                return 29;
            return mdays[m - 1];
        }

        // Howard Hinnant's civil-from-days / days-from-civil (proleptic Gregorian, 1970-01-01 = 0)
        inline int64_t daysFromCivil(int64_t y, unsigned m, unsigned d)
        {
            y -= m <= 2;
            const int64_t era = (y >= 0 ? y : y - 399) / 400;
            const unsigned yoe = static_cast<unsigned>(y - era * 400);
            const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
            const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
            return era * 146097 + static_cast<int64_t>(doe) - 719468;
        }

        inline void civilFromDays(int64_t z, int &yOut, int &mOut, int &dOut)
        {
            z += 719468;
            const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
            const unsigned doe = static_cast<unsigned>(z - era * 146097);
            const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
            const int64_t y = static_cast<int64_t>(yoe) + era * 400;
            const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
            const unsigned mp = (5 * doy + 2) / 153;
            const unsigned d = doy - (153 * mp + 2) / 5 + 1;
            const unsigned m = mp + (mp < 10 ? 3 : -9);
            yOut = static_cast<int>(y + (m <= 2));
            mOut = static_cast<int>(m);
            dOut = static_cast<int>(d);
        }

        inline void validateCalendarDate(int year, int month, int day, int hour, int minute, int second,
                                         const char *fnName, int line)
        {
            if (month < 1 || month > 12 ||
                day < 1 || day > daysInMonth(year, month) ||
                hour < 0 || hour > 23 ||
                minute < 0 || minute > 59 ||
                second < 0 || second > 59)
            {
                throw ValueError(std::string(fnName) + "() invalid calendar date/time", line);
            }
        }

        inline int64_t tmToUtcSeconds(const std::tm &tm)
        {
            int64_t days = daysFromCivil(1900LL + tm.tm_year,
                                         static_cast<unsigned>(tm.tm_mon + 1),
                                         static_cast<unsigned>(tm.tm_mday));
            return days * 86400LL +
                   static_cast<int64_t>(tm.tm_hour) * 3600LL +
                   static_cast<int64_t>(tm.tm_min) * 60LL +
                   static_cast<int64_t>(tm.tm_sec);
        }

        inline std::tm utcSecondsToTm(int64_t ts)
        {
            int64_t days = ts >= 0 ? ts / 86400LL : (ts - 86399LL) / 86400LL;
            int64_t rem = ts - days * 86400LL;
            int y = 0, m = 0, d = 0;
            civilFromDays(days, y, m, d);
            std::tm tm{};
            tm.tm_year = y - 1900;
            tm.tm_mon = m - 1;
            tm.tm_mday = d;
            tm.tm_hour = static_cast<int>(rem / 3600LL);
            tm.tm_min = static_cast<int>((rem % 3600LL) / 60LL);
            tm.tm_sec = static_cast<int>(rem % 60LL);
            // 1970-01-01 was Thursday (4)
            int wday = static_cast<int>((days + 4) % 7);
            if (wday < 0)
                wday += 7;
            tm.tm_wday = wday;
            tm.tm_yday = static_cast<int>(days - daysFromCivil(y, 1, 1));
            tm.tm_isdst = 0;
            return tm;
        }

        inline std::tm mapToTm(const XMap &m, const char *fnName, int line, bool validate = true)
        {
            auto getField = [&](const std::string &key, int def) -> int
            {
                auto *val = m.get(key);
                if (!val)
                    return def;
                if (!val->isNumber())
                    throw TypeError(std::string(fnName) + "() field '" + key + "' must be a number", line);
                double d = val->asNumber();
                if (!std::isfinite(d) || d < -100000000.0 || d > 100000000.0)
                    throw ValueError(std::string(fnName) + "() field '" + key + "' out of range", line);
                return static_cast<int>(d);
            };
            int year = getField("year", 1900);
            int month = getField("month", 1);
            int day = getField("day", 1);
            int hour = getField("hour", 0);
            int minute = getField("minute", 0);
            int second = getField("second", 0);
            if (validate)
                validateCalendarDate(year, month, day, hour, minute, second, fnName, line);
            std::tm tm{};
            tm.tm_year = year - 1900;
            tm.tm_mon = month - 1;
            tm.tm_mday = day;
            tm.tm_hour = hour;
            tm.tm_min = minute;
            tm.tm_sec = second;
            tm.tm_isdst = 0;
            return tm;
        }
    } // namespace datetime_internal

    inline void registerDateTimeBuiltins(BuiltinTable &t)
    {
        // now() — returns current date/time as a map
        // {year, month, day, hour, minute, second, weekday, yearday}
        t["now"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 0)
                throw ArityError("now", 0, (int)args.size(), line);

            auto now = std::chrono::system_clock::now();
            std::time_t tt = std::chrono::system_clock::to_time_t(now);
            std::tm tmBuf{};
#ifdef _WIN32
            if (localtime_s(&tmBuf, &tt) != 0)
                throw RuntimeError("now() failed to get local time", line);
#else
            if (!localtime_r(&tt, &tmBuf))
                throw RuntimeError("now() failed to get local time", line);
#endif
            std::tm *tm = &tmBuf;

            XMap result;
            result.set("year", XObject::makeInt(1900 + tm->tm_year));
            result.set("month", XObject::makeInt(1 + tm->tm_mon));
            result.set("day", XObject::makeInt(tm->tm_mday));
            result.set("hour", XObject::makeInt(tm->tm_hour));
            result.set("minute", XObject::makeInt(tm->tm_min));
            result.set("second", XObject::makeInt(tm->tm_sec));
            result.set("weekday", XObject::makeInt(tm->tm_wday));     // 0=Sunday
            result.set("yearday", XObject::makeInt(1 + tm->tm_yday)); // 1-based

            return XObject::makeMap(std::move(result));
        };

        // timestamp() — Unix timestamp in seconds (integer)
        t["timestamp"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 0)
                throw ArityError("timestamp", 0, (int)args.size(), line);

            auto now = std::chrono::system_clock::now();
            auto secs = std::chrono::duration_cast<std::chrono::seconds>(
                            now.time_since_epoch())
                            .count();
            return XObject::makeInt(static_cast<int64_t>(secs));
        };

        // timestamp_ms() — Unix timestamp in milliseconds (integer)
        t["timestamp_ms"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 0)
                throw ArityError("timestamp_ms", 0, (int)args.size(), line);

            auto now = std::chrono::system_clock::now();
            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                          now.time_since_epoch())
                          .count();
            return XObject::makeInt(static_cast<int64_t>(ms));
        };

        // format_date(date_map, fmt) — format a date map using strftime patterns
        t["format_date"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("format_date", 2, (int)args.size(), line);
            if (!args[0].isMap())
                throw TypeError("format_date() expects a date map as first argument", line);
            if (!args[1].isString())
                throw TypeError("format_date() expects a format string as second argument", line);

            const std::string &fmt = args[1].asString();
            if (fmt.empty())
                return XObject::makeString("");

            std::tm tm{};
            {
                auto lk = args[0].lock();
                const auto &m = args[0].asMap();
                tm = datetime_internal::mapToTm(m, "format_date", line, true);
                if (m.get("weekday") || m.get("yearday"))
                {
                    auto getOpt = [&](const std::string &key, int def) -> int
                    {
                        auto *val = m.get(key);
                        if (!val)
                            return def;
                        if (!val->isNumber())
                            throw TypeError("format_date() field '" + key + "' must be a number", line);
                        double d = val->asNumber();
                        if (!std::isfinite(d) || d < -100000000.0 || d > 100000000.0)
                            throw ValueError("format_date() field '" + key + "' out of range", line);
                        return static_cast<int>(d);
                    };
                    tm.tm_wday = getOpt("weekday", 0);
                    tm.tm_yday = getOpt("yearday", 1) - 1;
                }
                else
                {
                    tm = datetime_internal::utcSecondsToTm(datetime_internal::tmToUtcSeconds(tm));
                }
            }

            size_t bufSize = 256;
            while (bufSize <= 65536)
            {
                std::string buf(bufSize, '\0');
                size_t len = std::strftime(&buf[0], buf.size(), fmt.c_str(), &tm);
                if (len > 0)
                {
                    buf.resize(len);
                    return XObject::makeString(std::move(buf));
                }
                bufSize *= 2;
            }
            throw RuntimeError("format_date() failed to format date", line);
        };

        // parse_date(str, fmt) — parse a date string into a map
        t["parse_date"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("parse_date", 2, (int)args.size(), line);
            if (!args[0].isString() || !args[1].isString())
                throw TypeError("parse_date() expects two strings", line);

            std::tm tm = {};
            tm.tm_mday = 1;
            tm.tm_isdst = 0;
            std::istringstream ss(args[0].asString());
            ss >> std::get_time(&tm, args[1].asString().c_str());
            if (ss.fail() || ss.peek() != std::char_traits<char>::eof())
                throw ValueError("parse_date() failed to parse '" + args[0].asString() + "' with format '" + args[1].asString() + "'", line);

            datetime_internal::validateCalendarDate(
                1900 + tm.tm_year, 1 + tm.tm_mon, tm.tm_mday,
                tm.tm_hour, tm.tm_min, tm.tm_sec, "parse_date", line);

            XMap result;
            result.set("year", XObject::makeInt(1900 + tm.tm_year));
            result.set("month", XObject::makeInt(1 + tm.tm_mon));
            result.set("day", XObject::makeInt(tm.tm_mday));
            result.set("hour", XObject::makeInt(tm.tm_hour));
            result.set("minute", XObject::makeInt(tm.tm_min));
            result.set("second", XObject::makeInt(tm.tm_sec));

            return XObject::makeMap(std::move(result));
        };

        // sleep(ms) — pause for N milliseconds
        t["sleep"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("sleep", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("sleep() expects a number (milliseconds)", line);

            double d = args[0].asNumber();
            if (!std::isfinite(d) || d < 0.0 || d > 86400000.0 * 365.0)
                throw ValueError("sleep() duration must be a finite non-negative number", line);
            int64_t ms = args[0].isInt() ? args[0].asInt() : static_cast<int64_t>(d);
            if (ms > 0)
                std::this_thread::sleep_for(std::chrono::milliseconds(ms));

            return XObject::makeNone();
        };

        // sleep_sec(s) — pause for N seconds
        t["sleep_sec"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("sleep_sec", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("sleep_sec() expects a number (seconds)", line);

            double secs = args[0].asNumber();
            if (!std::isfinite(secs) || secs < 0.0 || secs > 86400.0 * 365.0)
                throw ValueError("sleep_sec() duration must be a finite non-negative number", line);
            int64_t ms = static_cast<int64_t>(secs * 1000.0);
            if (ms > 0)
                std::this_thread::sleep_for(std::chrono::milliseconds(ms));

            return XObject::makeNone();
        };

        // time_since(ts) — seconds elapsed since a timestamp (float)
        t["time_since"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("time_since", 1, (int)args.size(), line);
            if (!args[0].isNumber())
                throw TypeError("time_since() expects a numeric timestamp", line);

            double pastTs = args[0].asNumber();
            auto now = std::chrono::system_clock::now();
            double nowTs = (double)std::chrono::duration_cast<std::chrono::milliseconds>(
                               now.time_since_epoch())
                               .count() /
                           1000.0;

            return XObject::makeFloat(nowTs - pastTs);
        };

        // utc_now() → current UTC date/time map
        t["utc_now"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (!args.empty())
                throw ArityError("utc_now", 0, (int)args.size(), line);
            auto now = std::chrono::system_clock::now();
            std::time_t t = std::chrono::system_clock::to_time_t(now);
            std::tm tmBuf{};
#ifdef _WIN32
            gmtime_s(&tmBuf, &t);
#else
            gmtime_r(&t, &tmBuf);
#endif
            XMap result;
            result.set("year", XObject::makeInt(1900 + tmBuf.tm_year));
            result.set("month", XObject::makeInt(1 + tmBuf.tm_mon));
            result.set("day", XObject::makeInt(tmBuf.tm_mday));
            result.set("hour", XObject::makeInt(tmBuf.tm_hour));
            result.set("minute", XObject::makeInt(tmBuf.tm_min));
            result.set("second", XObject::makeInt(tmBuf.tm_sec));
            result.set("weekday", XObject::makeInt(tmBuf.tm_wday));
            result.set("yearday", XObject::makeInt(1 + tmBuf.tm_yday));
            result.set("timestamp", XObject::makeInt(static_cast<int64_t>(t)));
            return XObject::makeMap(std::move(result));
        };

        // to_timestamp(date_map) → Unix timestamp (int)
        t["to_timestamp"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("to_timestamp", 1, (int)args.size(), line);
            if (!args[0].isMap())
                throw TypeError("to_timestamp() expects a date map", line);
            auto lk = args[0].lock();
            std::tm tm = datetime_internal::mapToTm(args[0].asMap(), "to_timestamp", line);
            return XObject::makeInt(datetime_internal::tmToUtcSeconds(tm));
        };

        // add_days(date_map, n) → new date map shifted by n days
        t["add_days"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("add_days", 2, (int)args.size(), line);
            if (!args[0].isMap())
                throw TypeError("add_days() expects a date map as first argument", line);
            if (!args[1].isInt())
                throw TypeError("add_days() days must be an integer", line);
            int64_t days = args[1].asInt();
            if (days < -36500000000LL || days > 36500000000LL)
                throw ValueError("add_days() resulting date out of range", line);
            std::tm tm;
            {
                auto lk = args[0].lock();
                tm = datetime_internal::mapToTm(args[0].asMap(), "add_days", line);
            }
            int64_t ts = datetime_internal::tmToUtcSeconds(tm) + days * 86400LL;
            std::tm out = datetime_internal::utcSecondsToTm(ts);
            XMap result;
            result.set("year", XObject::makeInt(1900 + out.tm_year));
            result.set("month", XObject::makeInt(1 + out.tm_mon));
            result.set("day", XObject::makeInt(out.tm_mday));
            result.set("hour", XObject::makeInt(out.tm_hour));
            result.set("minute", XObject::makeInt(out.tm_min));
            result.set("second", XObject::makeInt(out.tm_sec));
            result.set("weekday", XObject::makeInt(out.tm_wday));
            result.set("yearday", XObject::makeInt(1 + out.tm_yday));
            result.set("timestamp", XObject::makeInt(ts));
            return XObject::makeMap(std::move(result));
        };

        // date_diff(d1, d2) → difference in days (d1 - d2) as float
        t["date_diff"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 2)
                throw ArityError("date_diff", 2, (int)args.size(), line);
            if (!args[0].isMap() || !args[1].isMap())
                throw TypeError("date_diff() expects two date maps", line);
            std::tm tm1, tm2;
            {
                auto lk1 = args[0].lock();
                tm1 = datetime_internal::mapToTm(args[0].asMap(), "date_diff", line);
            }
            {
                auto lk2 = args[1].lock();
                tm2 = datetime_internal::mapToTm(args[1].asMap(), "date_diff", line);
            }
            int64_t t1 = datetime_internal::tmToUtcSeconds(tm1);
            int64_t t2 = datetime_internal::tmToUtcSeconds(tm2);
            return XObject::makeFloat(static_cast<double>(t1 - t2) / 86400.0);
        };

        // is_leap_year(year) → bool
        t["is_leap_year"] = [](std::vector<XObject> &args, int line) -> XObject
        {
            if (args.size() != 1)
                throw ArityError("is_leap_year", 1, (int)args.size(), line);
            if (!args[0].isInt())
                throw TypeError("is_leap_year() expects an integer year", line);
            return XObject::makeBool(datetime_internal::isLeapYearCivil(args[0].asInt()));
        };
    }

} // namespace xell
