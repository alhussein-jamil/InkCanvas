#!/bin/sh
# InkCanvas launcher for PB1030 (firmware 6.11 and up).
# PocketBook's libinkview.so needs an executable stack.
export GLIBC_TUNABLES="${GLIBC_TUNABLES}${GLIBC_TUNABLES:+:}glibc.rtld.execstack=2"
export LC_ALL="en_US.UTF-8"

APP_DIR="/mnt/ext1/applications/inkcanvas"
DATA_DIR="/mnt/ext1/InkCanvas"
LOG_FILE="${DATA_DIR}/launch.log"

mkdir -p "${DATA_DIR}" || exit 1
# Keep the newest log entries when the file grows past 256 KiB.
if [ -f "${LOG_FILE}" ] && [ "$(wc -c <"${LOG_FILE}")" -gt 262144 ]; then
    tail -c 65536 "${LOG_FILE}" >"${LOG_FILE}.tmp" && mv -f "${LOG_FILE}.tmp" "${LOG_FILE}"
fi
exec >>"${LOG_FILE}" 2>&1
echo "=== InkCanvas launch $(date) ==="

# Replace the staged binary instead of writing over one still running after USB resume.
STAGED="/tmp/InkCanvas.bin.$$"
trap 'rm -f "$STAGED"' EXIT
cp "${APP_DIR}/InkCanvas.bin" "$STAGED" || exit 1
chmod 755 "$STAGED" || exit 1
mv -f "$STAGED" /tmp/InkCanvas.bin || exit 1

/tmp/InkCanvas.bin "$@"
RC=$?
echo "=== InkCanvas exit code: ${RC} ==="
exit "$RC"
