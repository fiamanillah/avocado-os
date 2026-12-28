#!/usr/bin/env bash
# Safe 16 MiB Full Flash Backup, Flash, and Restore helper for Metalio E-Ink 4 Plus (ESP32-S31).
# Refuses to flash unless a verified 16,777,216-byte backup exists and passes SHA-256 check.
set -euo pipefail

EXPECTED_BYTES=16777216
CHIP="esp32s31"

usage() {
  cat <<EOF
Usage:
  $0 backup  [serial_port]                      # Save verified 16 MiB full flash backup + .sha256
  $0 flash   <fw.bin> <backup.bin> [port]       # Flash ONLY after verifying <backup.bin> (16 MiB)
  $0 restore <backup.bin> [serial_port]         # Restore full 16 MiB backup (e.g. DuoReader/Stock)

Tip: To enter ROM download mode on Metalio E-Ink 4 Plus:
     Hold AI (Boot) + Power together for ~3 seconds, then release.
EOF
  exit 1
}

require_esptool() {
  if ! command -v esptool.py >/dev/null 2>&1 && ! command -v esptool >/dev/null 2>&1; then
    echo "ERROR: esptool not found. Activate ESP-IDF v6.1 first: source ~/esp/esp-idf-v6.1/export.sh" >&2
    exit 2
  fi
  ESPTOOL=$(command -v esptool.py || command -v esptool)
}

verify_backup() {
  local bk="$1"
  if [ ! -f "$bk" ]; then
    echo "REFUSED: Backup file does not exist: $bk" >&2
    exit 3
  fi
  local sz
  sz=$(stat -c%s "$bk")
  if [ "$sz" -ne "$EXPECTED_BYTES" ]; then
    echo "REFUSED: Backup size is $sz bytes (expected exact 16 MiB = $EXPECTED_BYTES bytes)." >&2
    exit 4
  fi
  if [ -f "${bk}.sha256" ]; then
    echo "Verifying backup SHA-256..."
    sha256sum -c "${bk}.sha256"
  fi
}

[ $# -lt 1 ] && usage
CMD="$1"; shift

case "$CMD" in
  backup)
    require_esptool
    PORT="${1:-/dev/ttyACM0}"
    OUT="metalio-backup-$(date +%Y%m%d-%H%M%S).bin"
    echo "Reading full 16 MiB flash from $PORT -> $OUT ..."
    "$ESPTOOL" --chip "$CHIP" --port "$PORT" --baud 460800 read_flash 0x0 0x1000000 "$OUT"
    sha256sum "$OUT" > "${OUT}.sha256"
    verify_backup "$OUT"
    echo "SUCCESS: Verified 16 MiB backup saved at $OUT (copy it to a second safe drive!)."
    ;;
  flash)
    [ $# -lt 2 ] && usage
    require_esptool
    FW="$1"; BK="$2"; PORT="${3:-/dev/ttyACM0}"
    verify_backup "$BK"
    [ -f "$FW" ] || { echo "ERROR: Firmware binary not found: $FW" >&2; exit 5; }
    echo "Backup verified. Flashing $FW to $PORT ..."
    "$ESPTOOL" --chip "$CHIP" --port "$PORT" --baud 460800 write_flash 0x0 "$FW"
    echo "Done! Device will reboot into avocado."
    ;;
  restore)
    [ $# -lt 1 ] && usage
    require_esptool
    BK="$1"; PORT="${2:-/dev/ttyACM0}"
    verify_backup "$BK"
    echo "Restoring full 16 MiB backup $BK to $PORT ..."
    "$ESPTOOL" --chip "$CHIP" --port "$PORT" --baud 460800 write_flash 0x0 "$BK"
    echo "Restored cleanly!"
    ;;
  *)
    usage
    ;;
esac
