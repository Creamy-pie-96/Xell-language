# Archives and Compression (`archive`)

The `archive` module provides functions for creating and extracting `.zip` and `.tar` archives, as well as compressing and decompressing `.gz`, `.bz2`, and `.xz` files. It is a **Tier 2** module — import it with `bring * of archive` before calling its functions.

## Quick Reference

| Function | Signature | Description |
|----------|-----------|-------------|
| `zip_archive` | `zip_archive(src, dest_zip)` | Create a `.zip` archive from `src` |
| `unzip_archive` | `unzip_archive(zip_path[, dest_dir])` | Extract a `.zip` archive |
| `zip_list` | `zip_list(zip_path)` | List entry names inside a `.zip` archive |
| `tar_create` | `tar_create(src, dest_tar)` | Create a `.tar` archive from `src` |
| `tar_extract` | `tar_extract(tar_path[, dest_dir])` | Extract a `.tar` archive |
| `tar_list` | `tar_list(tar_path)` | List entry names inside a `.tar` archive |
| `gzip_compress` | `gzip_compress(path)` | Compress a file with `gzip` |
| `gunzip_decompress` | `gunzip_decompress(path)` | Decompress a `.gz` file |
| `bzip2_compress` | `bzip2_compress(path)` | Compress a file with `bzip2` |
| `bunzip2_decompress` | `bunzip2_decompress(path)` | Decompress a `.bz2` file |
| `xz_compress` | `xz_compress(path)` | Compress a file with `xz` |
| `xz_decompress` | `xz_decompress(path)` | Decompress an `.xz` file |

## Example

```xell
bring * of archive

zip_archive("my_folder", "backup.zip")
unzip_archive("backup.zip", "restored")

gzip_compress("app.log")
gunzip_decompress("app.log.gz")
```

---

## Edge Cases & Notes

- **Import syntax:** `bring * of archive` (Tier 2).
- **System command wrappers:** All archive functions wrap system tools (`zip`, `unzip`, `tar`, `gzip`, `bzip2`, `xz`).
- **`gzip_compress` keeps the original file:** Uses `gzip -k -f` (matching `bzip2_compress` and `xz_compress`), so the source file is preserved alongside `.gz`.
- **`tar_create` compression:** Inferred from destination extension (`.tgz`/`.tar.gz` → gzip, `.tar.bz2` → bzip2, `.tar.xz` → xz, otherwise plain `.tar`). `tar_extract` auto-detects via `tar -xf`.
- **Return values:** `zip_archive` and `tar_create` return `true`; single-file compression/decompression functions return the resulting file path `string`.
- **Windows:** `bzip2_*` and `xz_*` throw `RuntimeError` on Windows (no PowerShell fallback).

---

## What NOT to Do

- **Don't assume `zip_archive` or `tar_create` returns the archive path** — both return `true` (unlike `gzip_compress`/`bzip2_compress`/`xz_compress`, which return the output file path `string`).
- **Don't use `bzip2_*` or `xz_*` in cross-platform scripts targeting Windows** — they throw `RuntimeError` on Windows.
