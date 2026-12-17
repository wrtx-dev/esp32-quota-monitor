#!/usr/bin/env bash
# Copy the merged ESP-IDF firmware image from the parent repo into public/firmware
# and regenerate public/firmware/manifest.json (version, size, sha256, commit).
#
# Usage: ./scripts/sync-firmware.sh
set -euo pipefail

HERE="$(cd "$(dirname "$0")/.." && pwd)"
FW_REPO="$(cd "$HERE/.." && pwd)"
SRC="$FW_REPO/build/merged-binary.bin"
DST="$HERE/public/firmware/esp32-quota-monitor.bin"
MANIFEST="$HERE/public/firmware/manifest.json"

if [ ! -f "$SRC" ]; then
  echo "missing $SRC — build the firmware first:" >&2
  echo "  (cd ../ && idf.py build && idf.py merge-bin)" >&2
  exit 1
fi

mkdir -p "$(dirname "$DST")"
cp "$SRC" "$DST"

VERSION="$(sed -n 's/^#define APP_VERSION "\(.*\)"/\1/p' "$FW_REPO/main/config.h" | head -1)"
[ -z "$VERSION" ] && VERSION="0.0.0"
COMMIT="$(git -C "$FW_REPO" rev-parse --short HEAD 2>/dev/null || echo '')"
BRANCH="$(git -C "$FW_REPO" rev-parse --abbrev-ref HEAD 2>/dev/null || echo '')"
SIZE="$(wc -c < "$DST" | tr -d ' ')"
SHA="$(shasum -a 256 "$DST" | awk '{print $1}')"
BUILT="$(date -u +%Y-%m-%dT%H:%M:%SZ)"

# Provision partition geometry (web flasher writes the optional config blob here)
PROV_LINE="$(grep -E '^[[:space:]]*provision,' "$FW_REPO/partitions.csv" | head -1)"
PROV_OFF="$(echo "$PROV_LINE" | awk -F',' '{gsub(/[[:space:]]/,"",$4); print $4}')"
PROV_SIZE="$(echo "$PROV_LINE" | awk -F',' '{gsub(/[[:space:]]/,"",$5); print $5}')"
PROV_OFF_DEC=$((PROV_OFF))
PROV_SIZE_DEC=$((PROV_SIZE))

cat > "$MANIFEST" <<JSON
{
  "name": "ESP32-C3 Quota Monitor",
  "version": "$VERSION",
  "file": "esp32-quota-monitor.bin",
  "size": $SIZE,
  "sha256": "$SHA",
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

echo "synced firmware v$VERSION ($SIZE bytes, sha256 ${SHA:0:16}…)"
