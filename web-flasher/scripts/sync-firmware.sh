#!/usr/bin/env bash
# Copy the merged ESP-IDF firmware image from the parent repo into public/firmware
# and regenerate the channel manifest (version, size, sha256, commit).
#
# Usage: ./scripts/sync-firmware.sh [stable|test] [version]
#   stable (default) -> public/firmware/esp32-quota-monitor.bin + manifest.json
#   test             -> public/firmware/test/esp32-quota-monitor.bin + manifest.json
# The device OTA updater only reads the stable manifest.
set -euo pipefail

HERE="$(cd "$(dirname "$0")/.." && pwd)"
FW_REPO="$(cd "$HERE/.." && pwd)"
SRC="$FW_REPO/build/merged-binary.bin"
APP_SRC="$FW_REPO/build/esp32-quota-monitor.bin"
CHANNEL="${1:-stable}"
if [ "$CHANNEL" != "stable" ] && [ "$CHANNEL" != "test" ]; then
  echo "unknown channel '$CHANNEL' (use stable or test)" >&2
  exit 1
fi
if [ "$CHANNEL" = "test" ]; then
  OUTDIR="$HERE/public/firmware/test"
else
  OUTDIR="$HERE/public/firmware"
fi
DST="$OUTDIR/esp32-quota-monitor.bin"
OTA_DST="$OUTDIR/esp32-quota-monitor-ota.bin"
MANIFEST="$OUTDIR/manifest.json"

if [ ! -f "$SRC" ] || [ ! -f "$APP_SRC" ]; then
  echo "missing firmware build artifacts — build first:" >&2
  echo "  (cd ../ && idf.py build && idf.py merge-bin)" >&2
  exit 1
fi

hash256() {
  if command -v shasum >/dev/null 2>&1; then
    shasum -a 256 "$1" | awk '{print $1}'
  else
    sha256sum "$1" | awk '{print $1}'
  fi
}

mkdir -p "$OUTDIR"
cp "$SRC" "$DST"
cp "$APP_SRC" "$OTA_DST"

VERSION="${2:-}"
if [ -z "$VERSION" ]; then
  VERSION="$(sed -n 's/^#define APP_VERSION "\(.*\)"/\1/p' "$FW_REPO/main/config.h" | head -1)"
fi
[ -z "$VERSION" ] && VERSION="0.0.0"
if ! printf '%s' "$VERSION" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+(-[A-Za-z0-9._-]+)?$' || [ "${#VERSION}" -ge 24 ]; then
  echo "invalid firmware version '$VERSION' (expected x.y.z or x.y.z-suffix, < 24 chars)" >&2
  exit 1
fi
COMMIT="$(git -C "$FW_REPO" rev-parse --short HEAD 2>/dev/null || echo '')"
BRANCH="$(git -C "$FW_REPO" rev-parse --abbrev-ref HEAD 2>/dev/null || echo '')"
SIZE="$(wc -c < "$DST" | tr -d ' ')"
SHA="$(hash256 "$DST")"
OTA_SIZE="$(wc -c < "$OTA_DST" | tr -d ' ')"
OTA_SHA="$(hash256 "$OTA_DST")"
BUILT="$(date -u +%Y-%m-%dT%H:%M:%SZ)"

PROV_LINE="$(grep -E '^[[:space:]]*provision,' "$FW_REPO/partitions.csv" | head -1)"
PROV_OFF="$(echo "$PROV_LINE" | awk -F',' '{gsub(/[[:space:]]/,"",$4); print $4}')"
PROV_SIZE="$(echo "$PROV_LINE" | awk -F',' '{gsub(/[[:space:]]/,"",$5); print $5}')"
PROV_OFF_DEC=$((PROV_OFF))
PROV_SIZE_DEC=$((PROV_SIZE))

cat > "$MANIFEST" <<JSON
{
  "name": "ESP32-C3 Quota Monitor",
  "channel": "$CHANNEL",
  "version": "$VERSION",
  "file": "esp32-quota-monitor.bin",
  "size": $SIZE,
  "sha256": "$SHA",
  "ota_file": "esp32-quota-monitor-ota.bin",
  "ota_size": $OTA_SIZE,
  "ota_sha256": "$OTA_SHA",
  "chip": "ESP32-C3",
  "flash_address": 0,
  "flash_mode": "dio",
  "flash_freq": "80m",
  "flash_size": "4MB",
  "provision_offset": $PROV_OFF_DEC,
  "provision_size": $PROV_SIZE_DEC,
  "commit": "$COMMIT",
  "branch": "$BRANCH",
  "built_at": "$BUILT",
  "source": "https://github.com/wrtx-dev/esp32-quota-monitor"
}
JSON

echo "synced $CHANNEL firmware v$VERSION ($SIZE bytes, sha256 ${SHA:0:16}…)"
