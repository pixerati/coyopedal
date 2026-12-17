// The real pedal: the ESP32-S3's USB Serial/JTAG port, through Web Serial
// (Electron grants the port in electron/main.cjs).

import type { Transport } from './client'

export const ESPRESSIF_VID = 0x303a

export async function findPedalPort(): Promise<SerialPort | null> {
  if (!('serial' in navigator)) return null
  const ports = await navigator.serial.getPorts()
  return ports.find((p) => p.getInfo().usbVendorId === ESPRESSIF_VID) ?? null
}

export async function requestPedalPort(): Promise<SerialPort | null> {
  if (!('serial' in navigator)) return null
  try {
    return await navigator.serial.requestPort({ filters: [{ usbVendorId: ESPRESSIF_VID }] })
  } catch {
    return null
  }
}

export class SerialTransport implements Transport {
  readonly kind = 'serial' as const
  private lineHandlers: ((line: string) => void)[] = []
  private closeHandlers: (() => void)[] = []
  private reader: ReadableStreamDefaultReader<Uint8Array> | null = null
  private writer: WritableStreamDefaultWriter<Uint8Array> | null = null
  private closing = false

  private constructor(readonly port: SerialPort) {}

  static async open(port: SerialPort): Promise<SerialTransport> {
    // USB Serial/JTAG ignores the baud rate; Web Serial wants one anyway.
    await port.open({ baudRate: 115200, bufferSize: 65536 })
    // The chip's USB Serial/JTAG controller resets on some DTR/RTS patterns
    // (that is how esptool reaches the bootloader without the BOOT button).
    // Drop both together in one control request so opening the editor never
    // resets the pedal.
    try {
      await port.setSignals({ dataTerminalReady: false, requestToSend: false })
    } catch {
      /* not every platform supports it; the pedal then just sees the open */
    }
    const t = new SerialTransport(port)
    t.writer = port.writable!.getWriter()
    void t.pump()
    return t
  }

  private async pump() {
    const decoder = new TextDecoder()
    let buffer = ''
    try {
      while (this.port.readable && !this.closing) {
        this.reader = this.port.readable.getReader()
        try {
          for (;;) {
            const { value, done } = await this.reader.read()
            if (done) break
            buffer += decoder.decode(value, { stream: true })
            let nl: number
            while ((nl = buffer.indexOf('\n')) >= 0) {
              const line = buffer.slice(0, nl).replace(/\r$/, '')
              buffer = buffer.slice(nl + 1)
              for (const h of this.lineHandlers) h(line)
            }
            if (buffer.length > 1 << 20) buffer = '' // runaway log without newlines
          }
        } finally {
          this.reader.releaseLock()
          this.reader = null
        }
      }
    } catch {
      /* unplugged */
    }
    for (const h of this.closeHandlers) h()
  }

  async write(line: string) {
    if (!this.writer) throw new Error('port closed')
    await this.writer.write(new TextEncoder().encode(line))
  }
  onLine(handler: (line: string) => void) {
    this.lineHandlers.push(handler)
  }
  onClose(handler: () => void) {
    this.closeHandlers.push(handler)
  }
  async close() {
    this.closing = true
    try {
      await this.reader?.cancel()
    } catch {
      /* ignore */
    }
    try {
      this.writer?.releaseLock()
    } catch {
      /* ignore */
    }
    try {
      await this.port.close()
    } catch {
      /* ignore */
    }
  }
}
