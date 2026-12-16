#!/bin/sh
# PocketBook InkPad One (PB1030, FW 6.11+) launcher for InkCanvas
# Sets GLIBC_TUNABLES to allow loading PocketBook's system libinkview.so (execstack)
export GLIBC_TUNABLES="${GLIBC_TUNABLES}${GLIBC_TUNABLES:+:}glibc.rtld.execstack=2"
export LC_ALL="en_US.UTF-8"

APP_DIR="/mnt/ext1/applications/inkcanvas"
DATA_DIR="/mnt/ext1/InkCanvas"
LOG_FILE="${DATA_DIR}/launch.log"

mkdir -p "${DATA_DIR}"

# Relocalize binary to /tmp to guarantee execute permission regardless of FAT32 mount options
cp -f "${APP_DIR}/InkCanvas.bin" "/tmp/InkCanvas.bin" || exit 1
chmod 755 "/tmp/InkCanvas.bin" || exit 1

{
    echo "=== InkCanvas launch $(date) ==="
    /tmp/InkCanvas.bin "$@"
    RC=$?
    echo "=== InkCanvas exit code: ${RC} ==="
} >> "${LOG_FILE}" 2>&1

exit ${RC:-0}
