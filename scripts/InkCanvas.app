#!/bin/sh
# PocketBook InkPad One (PB1030, FW 6.11+) launcher for InkCanvas
# Sets GLIBC_TUNABLES to allow loading PocketBook's system libinkview.so (execstack)
export GLIBC_TUNABLES="${GLIBC_TUNABLES}${GLIBC_TUNABLES:+:}glibc.rtld.execstack=2"
export LC_ALL="en_US.UTF-8"

APP_DIR="/mnt/ext1/applications/inkcanvas"
DATA_DIR="/mnt/ext1/InkCanvas"
LOG_FILE="${DATA_DIR}/launch.log"

mkdir -p "${DATA_DIR}" || exit 1
# Keep the diagnostic log bounded on user storage.
if [ -f "${LOG_FILE}" ] && [ "$(wc -c <"${LOG_FILE}")" -gt 262144 ]; then
    tail -c 65536 "${LOG_FILE}" >"${LOG_FILE}.tmp" && mv -f "${LOG_FILE}.tmp" "${LOG_FILE}"
fi
exec >>"${LOG_FILE}" 2>&1
echo "=== InkCanvas launch $(date) ==="

# Stage on the executable filesystem. Replacing the file avoids writing
# through a still-running executable after the reader resumes from USB.
STAGED="/tmp/InkCanvas.bin.$$"
trap 'rm -f "$STAGED"' EXIT
cp "${APP_DIR}/InkCanvas.bin" "$STAGED" || exit 1
chmod 755 "$STAGED" || exit 1
mv -f "$STAGED" /tmp/InkCanvas.bin || exit 1

/tmp/InkCanvas.bin "$@"
RC=$?
echo "=== InkCanvas exit code: ${RC} ==="
exit "$RC"
