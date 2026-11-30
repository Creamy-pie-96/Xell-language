#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

echo "=== 1. Normal build + ctest ==="
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure || true

echo "=== 2. Repro + Stress tests (Normal build) ==="
python3 test/repro/run_repro.py ./build/xell

echo "=== 3. Repro + Stress tests (ASan + UBSan + TSan) ==="
(
    ulimit -s 65536 2>/dev/null || true
    setarch x86_64 -R python3 test/repro/run_repro.py ./build_asan/xell ./build_tsan/xell
)
