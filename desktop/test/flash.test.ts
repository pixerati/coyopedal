import { describe, expect, it } from 'vitest'
import {
  IMAGE_MARKER,
  OTA_STATE,
  bootingSlot,
  crc32,
  imageProblems,
  nextOtaSelector,
  otaApps,
  parseAppImage,
  parseOtaData,
  parsePartitionTable,
} from '../src/flash/image'

const u32 = (v: number) => {
  const b = new Uint8Array(4)
  new DataView(b.buffer).setUint32(0, v, true)
  return b
}

function otaSector(seq: number, state: number, crc?: number): Uint8Array {
  const s = new Uint8Array(0x1000).fill(0xff)
  s.set(u32(seq), 0)
  s.set(u32(state), 24)
  s.set(u32(crc ?? crc32(u32(seq), 0xffffffff)), 28)
  return s
}
function otadata(a: Uint8Array, b: Uint8Array) {
  const d = new Uint8Array(0x2000)
  d.set(a, 0)
  d.set(b, 0x1000)
  return d
}
const erased = new Uint8Array(0x1000).fill(0xff)

function appImage(opts: { chip?: number; marker?: boolean } = {}) {
  const b = new Uint8Array(4096)
  b[0] = 0xe9
  b[12] = opts.chip ?? 9
  b.set(u32(0xabcd5432), 32)
  const put = (s: string, at: number) => b.set(new TextEncoder().encode(s), at)
  put('1.2.3', 32 + 16)
  put('pedalboard', 32 + 48)
  put('12:00:00', 32 + 80)
  put('Dec 17 2026', 32 + 96)
  put('v6.0.2', 32 + 112)
  if (opts.marker !== false) put(IMAGE_MARKER, 1000)
  return b
}

describe('otadata', () => {
  it('computes the CRC the ESP-IDF bootloader expects', () => {
    // Python: binascii.crc32(struct.pack('<I', seq), 0xFFFFFFFF)
    expect(crc32(u32(1), 0xffffffff)).toBe(0x4743989a)
    expect(crc32(u32(2), 0xffffffff)).toBe(0x55f63774)
    expect(crc32(u32(7), 0xffffffff)).toBe(0x6228c746)
  })

  it('finds the booting slot by the highest valid sequence', () => {
    const e = parseOtaData(otadata(otaSector(3, OTA_STATE.VALID), otaSector(4, OTA_STATE.VALID)))
    expect(bootingSlot(e, 2)).toEqual({ slot: 1, sector: 1, seq: 4 })
    const aborted = parseOtaData(
      otadata(otaSector(3, OTA_STATE.VALID), otaSector(4, OTA_STATE.ABORTED)),
    )
    expect(bootingSlot(aborted, 2)).toEqual({ slot: 0, sector: 0, seq: 3 })
    const badCrc = parseOtaData(
      otadata(otaSector(3, OTA_STATE.VALID), otaSector(4, OTA_STATE.VALID, 1)),
    )
    expect(bootingSlot(badCrc, 2)?.slot).toBe(0)
    expect(bootingSlot(parseOtaData(otadata(erased, erased)), 2)).toBeNull()
  })

  it('writes the new selector over the sector that is not running', () => {
    // Fresh flash (erased otadata boots ota_0): target ota_1.
    let e = parseOtaData(otadata(erased, erased))
    let next = nextOtaSelector(e, 2, 1)
    expect(next.seq).toBe(2)
    expect(next.sector).toBe(0)
    // Running ota_1 from sector 0 at seq 2: target ota_0 goes to sector 1 with seq 3.
    e = parseOtaData(otadata(next.data, erased))
    expect(bootingSlot(e, 2)?.slot).toBe(1)
    next = nextOtaSelector(e, 2, 0)
    expect(next).toMatchObject({ seq: 3, sector: 1 })
    const after = parseOtaData(
      otadata(otadata(otaSector(2, OTA_STATE.VALID), erased).subarray(0, 0x1000), next.data),
    )
    expect(after[1]).toMatchObject({ seq: 3, state: OTA_STATE.NEW, valid: true })
    expect(bootingSlot(after, 2)).toMatchObject({ slot: 0, sector: 1 })
    // If the new image is aborted, the old entry still boots.
    const rolledBack = parseOtaData(
      otadata(otaSector(2, OTA_STATE.VALID), otaSector(3, OTA_STATE.ABORTED)),
    )
    expect(bootingSlot(rolledBack, 2)?.slot).toBe(1)
  })
})

describe('partition table', () => {
  it('reads the LCD 1.69 layout', () => {
    const rows: [string, number, number, number, number][] = [
      ['nvs', 1, 2, 0x9000, 0x6000],
      ['otadata', 1, 0, 0xf000, 0x2000],
      ['ota_0', 0, 0x10, 0x20000, 0x400000],
      ['ota_1', 0, 0x11, 0x420000, 0x400000],
    ]
    const t = new Uint8Array(0xc00).fill(0xff)
    rows.forEach(([label, type, sub, off, size], i) => {
      const at = i * 32
      t.fill(0, at, at + 32)
      t.set([0xaa, 0x50, type, sub], at)
      t.set(u32(off), at + 4)
      t.set(u32(size), at + 8)
      t.set(new TextEncoder().encode(label), at + 12)
    })
    const table = parsePartitionTable(t)
    expect(table.map((p) => p.label)).toEqual(['nvs', 'otadata', 'ota_0', 'ota_1'])
    expect(otaApps(table).map((p) => p.offset)).toEqual([0x20000, 0x420000])
  })
})

describe('app image check', () => {
  it('accepts a marked ESP32-S3 image', () => {
    const img = parseAppImage(appImage())
    expect(img).toMatchObject({
      chipId: 9,
      version: '1.2.3',
      project: 'pedalboard',
      idf: 'v6.0.2',
      hasMarker: true,
    })
    expect(imageProblems(img)).toEqual([])
  })
  it('refuses other chips and unmarked builds', () => {
    expect(imageProblems(parseAppImage(appImage({ chip: 5 })))).toHaveLength(1)
    expect(imageProblems(parseAppImage(appImage({ marker: false })))).toHaveLength(1)
    expect(() => parseAppImage(new Uint8Array(4096))).toThrow()
  })
})
