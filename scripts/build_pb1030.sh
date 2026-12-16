#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
cd "${ROOT}"

echo "=== 1. Running Host Unit & Performance Tests ==="
make test

echo "=== 2-3. Cross-compiling ARMhf and running QEMU-ARM test ==="
make qemu-test

echo "=== 4. Checking 8-bit PocketBook BMP Icons ==="
make check-icons
python3 src/tests/test_launcher.py

BIN="${ROOT}/build/InkCanvas.bin"
echo "=== 5. Reporting ELF ABI, stack flags, and GLIBC requirements ==="
file "${BIN}"
readelf -h -A "${BIN}" | grep -E "Class:|Machine:|Flags:|Tag_CPU_arch:|Tag_ABI_VFP_args:"
readelf -l "${BIN}" | grep GNU_STACK
readelf -d "${BIN}" | grep NEEDED
MAX_GLIBC=$(readelf -V "${BIN}" | grep -oE 'GLIBC_[0-9.]+' | sort -Vu | tail -n 1)
echo "MAX_GLIBC=${MAX_GLIBC}"
sh -n "${ROOT}/build/InkCanvas.app"
echo "=== BUILD AND TESTS PASSED; ABI DETAILS REPORTED ABOVE ==="
