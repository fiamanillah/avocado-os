#!/usr/bin/env bash
# Build Avocado OS firmware for Metalio E-Ink 4 Plus (ESP32-S31 / 470-global)
# Outputs flash-ready artifacts to build-fw/out/ for the local Chrome Web Flasher & CLI:
#   - avocado-full-v<VERSION>.bin  (Complete 16 MiB merged image -> 0x0)
#   - avocado-app-v<VERSION>.bin   (Application OTA image -> 0x80000, keeps Wi-Fi/settings)
#   - ota_data_initial.bin         (Boot selector -> 0xd000)
#   - SHA256SUMS.txt + manifest.json
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
VERSION="$(tr -d '[:space:]' < "$ROOT/VERSION")"
STAGE_DIR="$ROOT/build-fw/stage"
BUILD_OUT="$STAGE_DIR/build/470-global"
RELEASE_DIR="$ROOT/build-fw/out"

# Auto-locate ESP-IDF v6.1 if not already sourced
if [ -z "${IDF_PATH:-}" ] || [ ! -f "${IDF_PATH}/tools/idf.py" ]; then
  for cand in "$HOME/esp/esp-idf-v6.1" "$HOME/esp/esp-idf" "/opt/esp-idf"; do
    if [ -f "$cand/export.sh" ]; then
      echo "Activating ESP-IDF from $cand ..."
      # shellcheck disable=SC1090
      source "$cand/export.sh" >/dev/null
      break
    fi
  done
fi

if [ -z "${IDF_PATH:-}" ] || [ ! -f "${IDF_PATH}/tools/idf.py" ]; then
  cat >&2 <<'EOF'
ERROR: ESP-IDF v6.1 (with esp32s31 toolchain) is not installed or activated.

One-time setup on Linux:
  mkdir -p ~/esp && cd ~/esp
  git clone -b release/v6.1 --recursive https://github.com/espressif/esp-idf.git esp-idf-v6.1
  cd esp-idf-v6.1 && ./install.sh esp32s31

Then re-run:
  ./firmware/tools/build_firmware.sh
EOF
  exit 1
fi

echo "=== [1/3] Staging Avocado OS v${VERSION} overlay ==="
python3 "$ROOT/firmware/tools/apply_overlay.py"

echo "=== [2/3] Compiling ESP32-S31 firmware (470-global) ==="
(cd "$STAGE_DIR" && python3 tools/firmware/build_board.py 470-global build)

echo "=== [3/3] Packaging release binaries into build-fw/out/ ==="
mkdir -p "$RELEASE_DIR"
rm -f "$RELEASE_DIR"/avocado-*.bin "$RELEASE_DIR/ota_data_initial.bin" \
      "$RELEASE_DIR/bootloader.bin" "$RELEASE_DIR/partition-table.bin" \
      "$RELEASE_DIR/resources.bin" "$RELEASE_DIR/font.fontpack" \
      "$RELEASE_DIR/SHA256SUMS.txt" "$RELEASE_DIR/manifest.json"

APP_SRC="$(find "$BUILD_OUT" -maxdepth 1 -name '*.bin' ! -name 'bootloader.bin' ! -name 'partition-table.bin' ! -name 'ota_data_initial.bin' ! -name 'merged*.bin' | head -n 1)"
if [ -z "$APP_SRC" ] || [ ! -f "$APP_SRC" ]; then
  echo "ERROR: Built application .bin not found in $BUILD_OUT" >&2
  exit 2
fi

APP_NAME="avocado-app-v${VERSION}.bin"
FULL_NAME="avocado-full-v${VERSION}.bin"
cp "$APP_SRC" "$RELEASE_DIR/$APP_NAME"
[ -f "$BUILD_OUT/bootloader/bootloader.bin" ] && cp "$BUILD_OUT/bootloader/bootloader.bin" "$RELEASE_DIR/bootloader.bin"
[ -f "$BUILD_OUT/partition_table/partition-table.bin" ] && cp "$BUILD_OUT/partition_table/partition-table.bin" "$RELEASE_DIR/partition-table.bin"
[ -f "$BUILD_OUT/ota_data_initial.bin" ] && cp "$BUILD_OUT/ota_data_initial.bin" "$RELEASE_DIR/ota_data_initial.bin"
[ -f "$BUILD_OUT/mmap_build/device/resources/resources.bin" ] && cp "$BUILD_OUT/mmap_build/device/resources/resources.bin" "$RELEASE_DIR/resources.bin"
[ -f "$STAGE_DIR/main/assets/fonts/font.fontpack" ] && cp "$STAGE_DIR/main/assets/fonts/font.fontpack" "$RELEASE_DIR/font.fontpack"

# Merge complete flash image using ESP-IDF esptool + flash_args
if [ -f "$BUILD_OUT/flash_args" ]; then
  (cd "$BUILD_OUT" && python3 -m esptool --chip esp32s31 merge-bin -o "$RELEASE_DIR/$FULL_NAME" @flash_args)
fi

(cd "$RELEASE_DIR" && sha256sum *.bin *.fontpack 2>/dev/null > SHA256SUMS.txt)

python3 - "$RELEASE_DIR" "$VERSION" "$FULL_NAME" "$APP_NAME" <<'PY'
import hashlib, json, sys
from pathlib import Path
from datetime import datetime, timezone

out = Path(sys.argv[1])
ver, full_name, app_name = sys.argv[2], sys.argv[3], sys.argv[4]

def entry(fname, role, addr):
    p = out / fname
    if not p.exists():
        return None
    data = p.read_bytes()
    return {
        "file": fname,
        "role": role,
        "address": addr,
        "size": len(data),
        "sha256": hashlib.sha256(data).hexdigest(),
    }

items = [x for x in [
    entry("bootloader.bin", "bootloader", "0x2000"),
    entry("partition-table.bin", "parttable", "0x8000"),
    entry("ota_data_initial.bin", "ota", "0xd000"),
    entry(app_name, "app", "0x80000"),
    entry("resources.bin", "resources", "0xa80000"),
    entry("font.fontpack", "fonts", "0xae4000"),
    entry(full_name, "full", "0x0"),
] if x]

manifest = {
    "os": "Avocado OS",
    "version": ver,
    "board": "Metalio E-Ink 4 Plus (470-global)",
    "chip": "ESP32-S31",
    "built_at": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
    "files": items,
}
(out / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
PY

echo ""
echo "SUCCESS! Avocado OS v${VERSION} firmware built cleanly:"
ls -lh "$RELEASE_DIR"
echo ""
echo "Open the Chrome Web Flasher to back up & flash safely:"
echo "  ./web-flasher/serve.sh"
