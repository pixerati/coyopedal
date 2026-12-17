// Pure helpers for flashing safely: reading an app image's header, the
// partition table and the OTA selector. No I/O here, so it is unit-tested in
// test/flash.test.mjs.

export const PARTITION_TABLE_OFFSET = 0x8000
export const FLASH_SECTOR = 0x1000
export const ESP32S3_CHIP_ID = 9
export const IMAGE_MARKER = 'COYOPEDAL-IMAGE board=esp32-s3-touch-lcd-1.69 usb-link=1'

export interface AppImage {
  chipId: number
  version: string
  project: string
  date: string
  time: string
  idf: string
  hasMarker: boolean
  size: number
}

function cString(bytes: Uint8Array, at: number, length: number): string {
  const slice = bytes.subarray(at, at + length)
  const end = slice.indexOf(0)
  return new TextDecoder().decode(end >= 0 ? slice.subarray(0, end) : slice)
}

function u32(bytes: Uint8Array, at: number): number {
  return (bytes[at] | (bytes[at + 1] << 8) | (bytes[at + 2] << 16) | (bytes[at + 3] << 24)) >>> 0
}

export function indexOfBytes(haystack: Uint8Array, needle: Uint8Array): number {
  const first = needle[0]
  outer: for (
    let i = haystack.indexOf(first);
    i >= 0 && i <= haystack.length - needle.length;
    i = haystack.indexOf(first, i + 1)
  ) {
    for (let j = 1; j < needle.length; j++) if (haystack[i + j] !== needle[j]) continue outer
    return i
  }
  return -1
}

/** Reads an ESP-IDF app image (what `gea build` writes to build/pedalboard.bin). */
export function parseAppImage(bytes: Uint8Array): AppImage {
  if (bytes.length < 256 || bytes[0] !== 0xe9)
    throw new Error('This is not an ESP32 app image (no 0xE9 header).')
  const chipId = bytes[12] | (bytes[13] << 8)
  // esp_app_desc_t follows the 24-byte image header and the first segment's 8-byte header.
  const desc = 32
  if (u32(bytes, desc) !== 0xabcd5432)
    throw new Error('This image has no app description; it is not an ESP-IDF app.')
  return {
    chipId,
    version: cString(bytes, desc + 16, 32),
    project: cString(bytes, desc + 48, 32),
    time: cString(bytes, desc + 80, 16),
    date: cString(bytes, desc + 96, 16),
    idf: cString(bytes, desc + 112, 32),
    hasMarker: indexOfBytes(bytes, new TextEncoder().encode(IMAGE_MARKER)) >= 0,
    size: bytes.length,
  }
}

/** Reasons not to flash this image onto Damian's sealed board, or [] if it is fine. */
export function imageProblems(image: AppImage): string[] {
  const problems: string[] = []
  if (image.chipId !== ESP32S3_CHIP_ID)
    problems.push(`It is built for a different chip (id ${image.chipId}), not the ESP32-S3.`)
  if (!image.hasMarker)
    problems.push(
      'It is not a CoyoPedal build for the Waveshare LCD 1.69 with the USB link. Another build may take over the USB port, and a sealed pedal would then need its BOOT button.',
    )
  return problems
}

export interface Partition {
  label: string
  type: number
  subtype: number
  offset: number
  size: number
}

export function parsePartitionTable(bytes: Uint8Array): Partition[] {
  const out: Partition[] = []
  for (let at = 0; at + 32 <= bytes.length; at += 32) {
    if (bytes[at] !== 0xaa || bytes[at + 1] !== 0x50) break // 0xEBEB is the MD5 entry, 0xFFFF the end
    out.push({
      type: bytes[at + 2],
      subtype: bytes[at + 3],
      offset: u32(bytes, at + 4),
      size: u32(bytes, at + 8),
      label: cString(bytes, at + 12, 16),
    })
  }
  if (!out.length) throw new Error('No partition table found at 0x8000.')
  return out
}

export const OTA_STATE = {
  NEW: 0,
  PENDING_VERIFY: 1,
  VALID: 2,
  INVALID: 3,
  ABORTED: 4,
  UNDEFINED: 0xffffffff,
} as const

export interface OtaEntry {
  seq: number
  state: number
  crc: number
  valid: boolean
}

// CRC-32 (zlib), as esp_rom_crc32_le(UINT32_MAX, ...) / binascii.crc32(x, 0xFFFFFFFF).
const CRC_TABLE = (() => {
  const t = new Uint32Array(256)
  for (let n = 0; n < 256; n++) {
    let c = n
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1
    t[n] = c >>> 0
  }
  return t
})()
export function crc32(bytes: Uint8Array, start = 0): number {
  let c = ~start >>> 0
  for (const b of bytes) c = CRC_TABLE[(c ^ b) & 0xff] ^ (c >>> 8)
  return ~c >>> 0
}
function seqCrc(seq: number): number {
  const b = new Uint8Array(4)
  new DataView(b.buffer).setUint32(0, seq, true)
  return crc32(b, 0xffffffff)
}

export function parseOtaData(bytes: Uint8Array): [OtaEntry, OtaEntry] {
  const entry = (at: number): OtaEntry => {
    const seq = u32(bytes, at)
    const state = u32(bytes, at + 24)
    const crc = u32(bytes, at + 28)
    const valid =
      seq !== 0xffffffff &&
      crc === seqCrc(seq) &&
      state !== OTA_STATE.INVALID &&
      state !== OTA_STATE.ABORTED
    return { seq, state, crc, valid }
  }
  return [entry(0), entry(FLASH_SECTOR)]
}

export function otaApps(table: Partition[]): Partition[] {
  return table
    .filter((p) => p.type === 0 && p.subtype >= 0x10 && p.subtype < 0x20)
    .sort((a, b) => a.subtype - b.subtype)
}

/** Which OTA app slot boots now, by the bootloader's rule (highest valid seq wins). */
export function bootingSlot(
  entries: [OtaEntry, OtaEntry],
  slotCount: number,
): { slot: number; sector: number; seq: number } | null {
  const valid = entries.map((e, sector) => ({ ...e, sector })).filter((e) => e.valid)
  if (!valid.length) return null // erased otadata: the bootloader boots ota_0 (or factory)
  const best = valid.reduce((a, b) => (b.seq > a.seq ? b : a))
  return { slot: (best.seq - 1) % slotCount, sector: best.sector, seq: best.seq }
}

/**
 * The OTA selector sector that boots `targetSlot` next, once, under rollback:
 * state NEW makes the bootloader mark it PENDING_VERIFY on the first boot; the
 * firmware marks it VALID when it has started (remote_service.cpp
 * validate_running_ota). A crash or reset before that makes the next boot
 * ABORT it and fall back to the slot that was running.
 *
 * Returns the sector index (0 or 1) to overwrite and its full 4 KB contents;
 * the other sector, holding the running slot's entry, is left alone.
 */
export function nextOtaSelector(
  entries: [OtaEntry, OtaEntry],
  slotCount: number,
  targetSlot: number,
): { sector: number; data: Uint8Array; seq: number } {
  const current = bootingSlot(entries, slotCount)
  const base = current ? current.seq : 0
  let seq = targetSlot + 1
  while (seq <= base) seq += slotCount
  const sector = current ? 1 - current.sector : 0
  const data = new Uint8Array(FLASH_SECTOR).fill(0xff)
  const view = new DataView(data.buffer)
  view.setUint32(0, seq, true)
  view.setUint32(24, OTA_STATE.NEW, true)
  view.setUint32(28, seqCrc(seq), true)
  return { sector, data, seq }
}
