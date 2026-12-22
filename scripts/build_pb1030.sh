#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
cd "${ROOT}"

targets=(all)
if [[ $# == 1 && $1 == --dist ]]; then
    targets+=(dist)
elif [[ $# != 0 ]]; then
    echo "Usage: $0 [--dist]" >&2
    exit 2
fi

make "${targets[@]}"
echo "=== PocketBook launcher checks ==="
python3 tests/launcher/test_launcher.py

BIN="${ROOT}/build/InkCanvas.bin"
echo "=== ELF ABI, stack flags and glibc requirements ==="
file "${BIN}"
readelf -h -A "${BIN}" | grep -E "Class:|Machine:|Flags:|Tag_CPU_arch:|Tag_ABI_VFP_args:"
readelf -l "${BIN}" | grep GNU_STACK
readelf -d "${BIN}" | grep NEEDED
MAX_GLIBC=$(readelf -V "${BIN}" | grep -oE 'GLIBC_[0-9.]+' | sort -Vu | tail -n 1)
echo "MAX_GLIBC=${MAX_GLIBC}"
sh -n "${ROOT}/build/InkCanvas.app"
echo "Build and tests passed. See the ABI report above."
