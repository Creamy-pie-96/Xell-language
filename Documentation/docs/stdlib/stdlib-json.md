# JSON, CSV, TOML, and YAML (`json`)

The `json` module provides functions for parsing, serializing, reading, and writing structured data formats. It is a **Tier 2** module — import it with `bring * from "json"` before calling its functions.

## Quick Reference

| Function | Signature | Description |
|----------|-----------|-------------|
| `json_parse` | `json_parse(str)` | Parse a JSON string into a Xell value |
| `json_stringify` | `json_stringify(val)` | Serialize a Xell value to compact JSON |
| `json_pretty` | `json_pretty(val[, indent])` | Serialize a Xell value to indented JSON (default `indent = 2`) |
| `json_read` | `json_read(path)` | Read and parse a JSON file |
| `json_write` | `json_write(path, val)` | Write a Xell value as JSON to a file (returns `none`) |
| `csv_parse` | `csv_parse(str[, sep])` | Parse a CSV string into a list of maps (default `sep = ","`) |
| `csv_read` | `csv_read(path[, sep])` | Read and parse a CSV file into a list of maps |
| `csv_write` | `csv_write(path, data)` | Write a list of maps to a CSV file (header from first map's keys) |
| `toml_read` | `toml_read(path)` | Read and parse a TOML file into a map |
| `yaml_read` | `yaml_read(path)` | Read and parse a YAML file into a map or list |

## Examples

### JSON

```xell
bring * from "json"

data = json_parse('{"name": "Xell", "version": 1}')
print(data["name"])          # "Xell"
print(json_stringify(data))  # {"name":"Xell","version":1}
print(json_pretty(data, 4))

json_write("out.json", data)
loaded = json_read("out.json")
```

### CSV, TOML, and YAML

```xell
bring * from "json"

rows = csv_parse("name,age\nAlice,30\nBob,25")
print(rows[0]["name"])   # "Alice"

csv_write("users.csv", rows)
from_disk = csv_read("users.csv")

cfg = toml_read("config.toml")
yml = yaml_read("config.yaml")
```

---

## Edge Cases & Notes

- **Import syntax:** `bring * of json` (Tier 2). All five formats (JSON, CSV, TOML, YAML) live in the `json` module.
- **Key ordering:** Xell maps preserve insertion order, but `json_stringify` / `json_pretty` sort object keys **alphabetically** (`std::map`).
- **Type mapping:** `none` → `null`, `list`/`tuple`/`set`/`frozen_set` → JSON array, `map` → JSON object (non-string keys converted via `toString()`). Other types (`bytes`, `complex`, `enum`, `function`, `module`, class instances) serialize as their `toString()` string.
- **`NaN` / `Inf`:** `json_stringify` / `json_pretty` throw `ValueError` on `NaN` or `Inf` floats.
- **`json_pretty(val, indent=2)`:** Passing `indent = 0` produces compact output.

---

## What NOT to Do

- **Don't expect `json_stringify` to preserve map key insertion order** — keys are always sorted alphabetically.
- **Don't pass class instances directly to `json_stringify` expecting a JSON object** — instances serialize as a string (`"ClassName(...)"`); convert to a map first.
- **Don't pass `NaN` or `Inf` to `json_stringify`** — it throws `ValueError`.
