// Flashing and backup over the pedal's USB-C port with Espressif's esptool-js.
// The ESP32-S3's USB Serial/JTAG controller lets esptool reset the chip into
// its ROM bootloader by itself, so none of this needs the BOOT button.

import { ESPLoader, Transport } from 'esptool-js'
import type { Partition } from './image'
import {
  FLASH_SECTOR,
  PARTITION_TABLE_OFFSET,
  bootingSlot,
  imageProblems,
  nextOtaSelector,
  otaApps,
  parseAppImage,
  parseOtaData,
  parsePartitionTable,
} from './image'

export type Log = (line: string) => void
export type Progress = (fraction: number, label: string) => void

const BAUD = 921600 // ignored by USB Serial/JTAG, which runs at USB speed

async function connect(port: SerialPort, log: Log) {
  const transport = new Transport(port, false)
  const loader = new ESPLoader({
    transport,
    baudrate: BAUD,
    terminal: { clean() {}, writeLine: log, write: log },
  })
  const chip = await loader.main('default_reset')
  log(`Connected to ${chip}`)
  if (!/ESP32-S3/i.test(chip)) {
    await transport.disconnect()
    throw new Error(`This is an ${chip}, not the pedal's ESP32-S3.`)
  }
  return { loader, transport }
}

async function finish(loader: ESPLoader, transport: Transport, log: Log) {
  try {
    await loader.after('hard_reset')
    log('Restarted the pedal.')
  } finally {
    await transport.disconnect()
  }
}

export interface FlashLayout {
  table: Partition[]
  flashBytes: number
}

async function readLayout(loader: ESPLoader): Promise<FlashLayout> {
  const table = parsePartitionTable(await loader.readFlash(PARTITION_TABLE_OFFSET, 0xc00))
  const id = await loader.readFlashId()
  const sizeCode = (id >> 16) & 0xff
  const flashBytes = sizeCode >= 0x10 && sizeCode <= 0x1a ? 1 << sizeCode : 16 << 20
  return { table, flashBytes }
}

/** A whole-flash image: bootloader, firmware, presets, models, setlist, settings. */
export async function backupFlash(
  port: SerialPort,
  log: Log,
  progress: Progress,
): Promise<{ image: Uint8Array; layout: FlashLayout }> {
  const { loader, transport } = await connect(port, log)
  try {
    const layout = await readLayout(loader)
    log(`Flash is ${layout.flashBytes >> 20} MB; reading all of it.`)
    // Read in partitions' worth so progress is meaningful and a slow port
    // never holds one enormous request.
    const image = new Uint8Array(layout.flashBytes)
    const step = 1 << 20
    for (let at = 0; at < layout.flashBytes; at += step) {
      const part = await loader.readFlash(at, Math.min(step, layout.flashBytes - at))
      image.set(part, at)
      progress(
        (at + part.length) / layout.flashBytes,
        `Read ${((at + part.length) >> 20).toString()} of ${layout.flashBytes >> 20} MB`,
      )
    }
    await finish(loader, transport, log)
    return { image, layout }
  } catch (e) {
    await transport.disconnect().catch(() => {})
    throw e
  }
}

/**
 * Installs a new firmware image without touching the bootloader, partition
 * table, presets, models or setlist: the image goes into the OTA slot that is
 * not running, and the OTA selector is pointed at it once. Rollback (on in
 * this firmware's sdkconfig) returns to the old firmware if the new one does
 * not start.
 */
export async function flashFirmware(
  port: SerialPort,
  app: Uint8Array,
  log: Log,
  progress: Progress,
  opts: { allowForeign?: boolean } = {},
): Promise<{ slot: string }> {
  const image = parseAppImage(app)
  const problems = imageProblems(image)
  if (problems.length && !opts.allowForeign) throw new Error(problems.join(' '))
  log(
    `Image: ${image.project} ${image.version}, built ${image.date} ${image.time}, ESP-IDF ${image.idf}`,
  )

  const { loader, transport } = await connect(port, log)
  try {
    const { table } = await readLayout(loader)
    const apps = otaApps(table)
    const otadata = table.find((p) => p.type === 1 && p.subtype === 0)
    if (apps.length < 2 || !otadata)
      throw new Error(
        'This pedal has no second firmware slot; refusing to overwrite the running firmware.',
      )
    const entries = parseOtaData(await loader.readFlash(otadata.offset, 2 * FLASH_SECTOR))
    const running = bootingSlot(entries, apps.length)?.slot ?? 0
    const target = (running + 1) % apps.length
    const slot = apps[target]
    if (app.length > slot.size)
      throw new Error(
        `The image (${app.length} bytes) does not fit the ${slot.label} slot (${slot.size} bytes).`,
      )
    log(
      `Running from ${apps[running].label}; writing the new firmware to ${slot.label} at 0x${slot.offset.toString(16)}.`,
    )
    const selector = nextOtaSelector(entries, apps.length, target)
    await loader.writeFlash({
      fileArray: [{ data: app, address: slot.offset }],
      flashMode: 'keep',
      flashFreq: 'keep',
      flashSize: 'keep',
      eraseAll: false,
      compress: true,
      reportProgress: (_i, written, total) =>
        progress(
          (0.97 * written) / total,
          `Writing firmware ${Math.round((100 * written) / total)}%`,
        ),
    })
    // Only once the image is written and verified (esptool checks the MD5)
    // does the selector point at it.
    await loader.writeFlash({
      fileArray: [
        { data: selector.data, address: otadata.offset + selector.sector * FLASH_SECTOR },
      ],
      flashMode: 'keep',
      flashFreq: 'keep',
      flashSize: 'keep',
      eraseAll: false,
      compress: false,
    })
    progress(1, 'Done')
    log(
      `Selected ${slot.label} for the next boot (sequence ${selector.seq}). If it fails to start, the pedal returns to ${apps[running].label}.`,
    )
    await finish(loader, transport, log)
    return { slot: slot.label }
  } catch (e) {
    await transport.disconnect().catch(() => {})
    throw e
  }
}

/** Writes a whole-flash backup back. Rewrites the bootloader and partition table too. */
export async function restoreFlash(
  port: SerialPort,
  image: Uint8Array,
  log: Log,
  progress: Progress,
) {
  if (image.length < PARTITION_TABLE_OFFSET + 0xc00 || image[0] !== 0xe9)
    throw new Error('This is not a full-flash backup (it does not start with a bootloader).')
  const table = parsePartitionTable(
    image.subarray(PARTITION_TABLE_OFFSET, PARTITION_TABLE_OFFSET + 0xc00),
  )
  const apps = otaApps(table)
  const problems = apps.flatMap((p) => {
    const app = image.subarray(p.offset, p.offset + p.size)
    if (app[0] !== 0xe9) return []
    try {
      return imageProblems(parseAppImage(app))
    } catch {
      return []
    }
  })
  if (problems.length)
    throw new Error(`This backup holds firmware the editor would not flash: ${problems[0]}`)
  const { loader, transport } = await connect(port, log)
  try {
    const { flashBytes } = await readLayout(loader)
    if (image.length > flashBytes) throw new Error("This backup is larger than the pedal's flash.")
    await loader.writeFlash({
      fileArray: [{ data: image, address: 0 }],
      flashMode: 'keep',
      flashFreq: 'keep',
      flashSize: 'keep',
      eraseAll: false,
      compress: true,
      reportProgress: (_i, written, total) =>
        progress(written / total, `Restoring ${Math.round((100 * written) / total)}%`),
    })
    await finish(loader, transport, log)
  } catch (e) {
    await transport.disconnect().catch(() => {})
    throw e
  }
}
