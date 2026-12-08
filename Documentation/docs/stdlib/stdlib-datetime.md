# Date, Time, and Sleep (`datetime`)

The `datetime` module provides current date/time inspection, Unix timestamps, formatting/parsing, and sleep utilities. It is a **Tier 2** module — import it with `bring * of datetime` before calling its functions.

## Quick Reference

| Function | Signature | Description |
|----------|-----------|-------------|
| `now` | `now()` | Returns a local-time map `{year, month, day, hour, minute, second, weekday, yearday}` |
| `utc_now` | `utc_now()` | Returns a UTC date/time map `{year, month, day, hour, minute, second, weekday, yearday}` |
| `timestamp` | `timestamp()` | Returns the current Unix timestamp in seconds (int) |
| `timestamp_ms` | `timestamp_ms()` | Returns the current Unix timestamp in milliseconds (int) |
| `to_timestamp` | `to_timestamp(date_map)` | Converts a date map to a Unix timestamp in seconds (int) |
| `format_date` | `format_date(date_map, fmt)` | Formats a date map using `strftime` patterns |
| `parse_date` | `parse_date(str, fmt)` | Parses a date string using `fmt` into a date map |
| `add_days` | `add_days(date_map, days)` | Returns a new date map shifted by `days` days |
| `date_diff` | `date_diff(date_map_a, date_map_b)` | Returns the difference `(a - b)` in days (float) |
| `is_leap_year` | `is_leap_year(year)` | Returns `true` if `year` is a Gregorian leap year |
| `sleep` | `sleep(ms)` | Pauses execution for `ms` milliseconds |
| `sleep_sec` | `sleep_sec(s)` | Pauses execution for `s` seconds |
| `time_since` | `time_since(ts)` | Returns seconds elapsed since Unix timestamp `ts` (float) |

## Examples

```xell
bring * of datetime

t0 = timestamp()
d = now()
print(format_date(d, "%Y-%m-%d %H:%M:%S"))

parsed = parse_date("2026-12-01", "%Y-%m-%d")
print(parsed["year"])   # 2026

sleep(50)               # sleep 50 ms
print(time_since(t0))
```

---

## Edge Cases & Notes

- **Import syntax:** `bring * of datetime` (Tier 2).
- **Local time:** `now()` returns **local time**, not UTC. `weekday` is 0-based (`0` = Sunday, `6` = Saturday); `yearday` is 1-based (`1` = Jan 1).
- **`parse_date`:** Uses `std::get_time` and returns only 6 fields (`year`, `month`, `day`, `hour`, `minute`, `second`) — it does **not** populate `weekday` or `yearday`. Unspecified `day` defaults to `1`; trailing unparsed characters or invalid calendar dates (e.g. Feb 29 on a non-leap year) throw `ValueError`.
- **`format_date`:** Uses `strftime`; missing keys in the date map default to `1900-01-01 00:00:00`. Non-numeric date fields throw `TypeError`.
- **`sleep` vs `sleep_sec`:** Negative durations throw `ValueError`. `sleep(ms)` truncates to `int` milliseconds; `sleep_sec(s)` accepts fractional seconds.
- **`time_since(ts)`:** Expects `ts` in **seconds** (e.g. from `timestamp()` or `timestamp_ms() / 1000`) and returns a `float`.

---

## What NOT to Do

- **Don't pass `parse_date()` output directly to `format_date(..., "%A")` or `"%j"`** — `parse_date` does not set `weekday` or `yearday`, so they default to `0` (Sunday) and `1` (Jan 1).
- **Don't pass `timestamp_ms()` directly to `time_since()`** — `time_since()` assumes seconds.
- **Don't assume `weekday` is ISO 8601 (Monday = 1)** — `now()["weekday"]` is `0` for Sunday.
