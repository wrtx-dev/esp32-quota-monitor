// Browser-side provisioning blob builder for the firmware "provision" partition.
// Layout (little endian) — must match main/provision.c:
//   0..3  magic "OCPV" | 4 version (1) | 5..7 reserved
//   8..11 payload length (u32) | 12..15 CRC-32 (zlib) of JSON payload
//   16..  UTF-8 JSON (same schema as the device LAN web UI POST /save)

export const PROV_MAGIC = [0x4f, 0x43, 0x50, 0x56]; // "OCPV"
export const PROV_VERSION = 1;
export const PROV_HEADER_SIZE = 16;

let crcTable = null;

function getCrcTable() {
  if (crcTable) return crcTable;
  const table = new Uint32Array(256);
  for (let n = 0; n < 256; n++) {
    let c = n;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    table[n] = c >>> 0;
  }
  crcTable = table;
  return table;
}

// Standard CRC-32 (ISO-HDLC / zlib), matches the firmware implementation.
export function crc32(bytes) {
  const table = getCrcTable();
  let crc = 0xffffffff;
  for (let i = 0; i < bytes.length; i++) {
    crc = table[(crc ^ bytes[i]) & 0xff] ^ (crc >>> 8);
  }
  return (crc ^ 0xffffffff) >>> 0;
}

export function buildProvisionBlob(config) {
  if (!config || typeof config !== 'object' || Array.isArray(config)) return null;
  const payload = new TextEncoder().encode(JSON.stringify(config));
  const blob = new Uint8Array(PROV_HEADER_SIZE + payload.length);
  blob.set(PROV_MAGIC, 0);
  blob[4] = PROV_VERSION;
  const view = new DataView(blob.buffer);
  view.setUint32(8, payload.length, true);
  view.setUint32(12, crc32(payload), true);
  blob.set(payload, PROV_HEADER_SIZE);
  return blob;
}
