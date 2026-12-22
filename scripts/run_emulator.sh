#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
cd "${ROOT}"

make -j"$(nproc)" build/InkCanvas.host build/emu/gui/libinkview.so

DATA_DIR="${INKCANVAS_DATA_DIR:-${ROOT}/build/emu-data}"
mkdir -p "${DATA_DIR}/Images"
if [[ ! -e "${DATA_DIR}/Images/example.bmp" && -f "${ROOT}/assets/desktop_app_inkcanvas.bmp" ]]; then
    cp "${ROOT}/assets/desktop_app_inkcanvas.bmp" "${DATA_DIR}/Images/example.bmp"
fi

export LD_LIBRARY_PATH="${ROOT}/build/emu/gui${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}"
export INKCANVAS_DATA_DIR="${DATA_DIR}"
exec "${ROOT}/build/InkCanvas.host"
