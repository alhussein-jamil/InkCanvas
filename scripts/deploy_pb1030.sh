#!/usr/bin/env bash
set -euo pipefail

# Deploy InkCanvas (launcher + ARMhf binary + 8-bit BMP icons) cleanly onto mounted PB1030
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
BIN="${ROOT}/build/InkCanvas.bin"
APP="${ROOT}/build/InkCanvas.app"

if [[ ! -f "${BIN}" || ! -f "${APP}" ]]; then
    echo "ERROR: Build artifacts missing. Run scripts/build_pb1030.sh first." >&2
    exit 1
fi

MP="${1:-$(findmnt -rn -o TARGET -S LABEL=PB1030 2>/dev/null || true)}"
if [[ -z "${MP}" || ! -d "${MP}/system" ]]; then
    echo "ERROR: PocketBook PB1030 not mounted." >&2
    exit 1
fi

mkdir -p "${MP}/applications/inkcanvas" "${MP}/applications/icons" "${MP}/InkCanvas"
install_verified() {
    local src="$1" dst="$2"
    local staged="${dst}.new"
    cp -- "${src}" "${staged}"
    cmp -- "${src}" "${staged}"
    mv -f -- "${staged}" "${dst}"
    cmp -- "${src}" "${dst}"
}

install_verified "${BIN}" "${MP}/applications/inkcanvas/InkCanvas.bin"
install_verified "${APP}" "${MP}/applications/InkCanvas.app"
for suffix in "" "_f"; do
    icon="desktop_app_inkcanvas${suffix}.bmp"
    install_verified "${ROOT}/assets/${icon}" "${MP}/applications/icons/${icon}"
done

# This independent entry stays discoverable even if the desktop rejects the custom icon.
install_verified "${APP}" "${MP}/applications/InkCanvas Rescue.app"
python3 "${SCRIPT_DIR}/register_launcher.py" "${MP}"
sync -f "${MP}"
echo "Verified InkCanvas launcher, ARM binary and both icons on ${MP}"
