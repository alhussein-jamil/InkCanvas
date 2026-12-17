#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
BIN="${ROOT}/build/InkCanvas.bin"
APP="${ROOT}/build/InkCanvas.app"

if [[ ! -f "${BIN}" || ! -f "${APP}" ]]; then
    echo "ERROR: InkCanvas build files are missing. Run scripts/build_pb1030.sh first." >&2
    exit 1
fi

MP="${1:-$(findmnt -rn -o TARGET -S LABEL=PB1030 2>/dev/null || true)}"
if [[ -z "${MP}" || ! -d "${MP}/system" ]]; then
    echo "ERROR: Mount the PocketBook PB1030 or pass its mount path." >&2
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

# Keep a launcher in Applications if the home-screen tile doesn't load.
install_verified "${APP}" "${MP}/applications/InkCanvas Rescue.app"
python3 "${SCRIPT_DIR}/register_launcher.py" "${MP}"
sync -f "${MP}"
echo "Installed and verified the InkCanvas launchers, ARM binary and icons on ${MP}"
