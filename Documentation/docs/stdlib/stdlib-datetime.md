# Date, Time, and Sleep (`datetime`)

The `datetime` module provides current date/time inspection, Unix timestamps, formatting/parsing, and sleep utilities. It is a **Tier 2** module — import it with `bring * from "datetime"` before calling its functions.

## Quick Reference

| Function | Signature | Description |
|----------|-----------|-------------|
| `now` | `now()` | Returns a map `{year, month, day, hour, minute, second, weekday, yearday}` |
| `timestamp` | `timestamp()` | Returns the current Unix timestamp in seconds (int) |
| `timestamp_ms` | `timestamp_ms()` | Returns the current Unix timestamp in milliseconds (int) |
| `format_date` | `format_date(date_map, fmt)` | Formats a date map using `strftime` patterns |
| `parse_date` | `parse_date(str, fmt)` | Parses a date string using `fmt` into a date map |
| `sleep` | `sleep(ms)` | Pauses execution for `ms` milliseconds |
| `sleep_sec` | `sleep_sec(s)` | Pauses execution for `s` seconds |
| `time_since` | `time_since(ts)` | Returns seconds elapsed since Unix timestamp `ts` (float) |

## Examples

```xell
bring * from "datetime"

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
- **`parse_date`:** Uses `std::get_time` and returns only 6 fields (`year`, `month`, `day`, `hour`, `minute`, `second`) — it does **not** populate `weekday` or `yearday`.
- **`format_date`:** Uses `strftime`; missing keys in the date map default to `1900-01-01 00:00:00`. Both `format_date` and `parse_date` throw `RuntimeError` on failure.
- **`sleep` vs `sleep_sec`:** `sleep(ms)` truncates to `int` milliseconds; `sleep_sec(s)` accepts fractional seconds. Negative durations are no-ops.
- **`time_since(ts)`:** Expects `ts` in **seconds** (e.g. from `timestamp()` or `timestamp_ms() / 1000`) and returns a `float`.

---

## What NOT to Do

- **Don't pass `parse_date()` output directly to `format_date(..., "%A")` or `"%j"`** — `parse_date` does not set `weekday` or `yearday`, so they default to `0` (Sunday) and `1` (Jan 1).
- **Don't pass `timestamp_ms()` directly to `time_since()`** — `time_since()` assumes seconds.
- **Don't assume `weekday` is ISO 8601 (Monday = 1)** — `now()["weekday"]` is `0` for Sunday.
