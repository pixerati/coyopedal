// The request/reply client for the pedal's USB link. It talks to a Transport,
// which is either the real serial port (serial.ts) or the simulated pedal
// (sim.ts), so every screen works the same way with or without hardware.

import type { Hello, ModelList, PedalState, PresetList, Setlist } from './protocol'
import { encodeName } from './protocol'

export interface Transport {
  write(line: string): Promise<void>
  onLine(handler: (line: string) => void): void
  onClose(handler: () => void): void
  close(): Promise<void>
  readonly kind: 'serial' | 'simulated'
}

export class PedalError extends Error {}

interface Pending {
  resolve: (body: string) => void
  reject: (e: Error) => void
  timer: ReturnType<typeof setTimeout>
}

const CHUNK_BYTES = 4096 // 5.5 KB of base64 per line, under the pedal's 8 KB line

export function toBase64(bytes: Uint8Array): string {
  let s = ''
  for (let i = 0; i < bytes.length; i += 0x8000)
    s += String.fromCharCode(...bytes.subarray(i, i + 0x8000))
  return btoa(s)
}
export function fromBase64(text: string): Uint8Array {
  const s = atob(text)
  const out = new Uint8Array(s.length)
  for (let i = 0; i < s.length; i++) out[i] = s.charCodeAt(i)
  return out
}

export class PedalClient {
  private next = 1
  private pending = new Map<string, Pending>()
  private queue: Promise<unknown> = Promise.resolve()
  closed = false

  constructor(readonly transport: Transport) {
    transport.onLine((line) => this.receive(line))
    transport.onClose(() => {
      this.closed = true
      for (const [, p] of this.pending) p.reject(new PedalError('The pedal disconnected.'))
      this.pending.clear()
    })
  }

  private receive(line: string) {
    // Everything for us starts with '~'; boot ROM text and stray logs do not.
    if (!line.startsWith('~')) return
    const space = line.indexOf(' ')
    if (space < 0) return
    const id = line.slice(1, space)
    const rest = line.slice(space + 1)
    const p = this.pending.get(id)
    if (!p) return
    this.pending.delete(id)
    clearTimeout(p.timer)
    if (rest === 'ok' || rest.startsWith('ok ')) p.resolve(rest.slice(3))
    else p.reject(new PedalError(rest.startsWith('err ') ? rest.slice(4) : rest))
  }

  /** One command, one reply. Commands are serialized: the pedal handles one at a time. */
  request(command: string, timeoutMs = 8000): Promise<string> {
    const run = () =>
      new Promise<string>((resolve, reject) => {
        if (this.closed) return reject(new PedalError('The pedal is not connected.'))
        const id = String(this.next++)
        const timer = setTimeout(() => {
          this.pending.delete(id)
          reject(new PedalError(`The pedal did not answer "${command.split(' ')[0]}".`))
        }, timeoutMs)
        this.pending.set(id, { resolve, reject, timer })
        this.transport.write(`~${id} ${command}\n`).catch((e) => {
          clearTimeout(timer)
          this.pending.delete(id)
          reject(e)
        })
      })
    const result = this.queue.then(run, run)
    this.queue = result.catch(() => undefined)
    return result
  }

  async json<T>(command: string, timeoutMs?: number): Promise<T> {
    const body = await this.request(command, timeoutMs)
    return (body ? JSON.parse(body) : {}) as T
  }

  hello() {
    return this.json<Hello>('HELLO')
  }
  state() {
    return this.json<PedalState>('STATE', 3000)
  }
  presets() {
    return this.json<PresetList>('PRESETS')
  }
  models() {
    return this.json<ModelList>('MODELS')
  }
  setlist() {
    return this.json<Setlist>('SETLIST')
  }
  async presetsDocument(): Promise<string> {
    const body = await this.request('PRESETS_DOC', 15000)
    return new TextDecoder().decode(fromBase64(body))
  }

  set(block: number, param: number, value: number) {
    return this.request(`SET ${block} ${param} ${Math.round(value)}`)
  }
  enable(block: number, on: boolean) {
    return this.request(`ENABLE ${block} ${on ? 1 : 0}`)
  }
  route(word: number) {
    return this.request(`ROUTE ${word >>> 0}`)
  }
  engage(on: boolean) {
    return this.request(`ENGAGE ${on ? 1 : 0}`)
  }
  tuner(on: boolean) {
    return this.request(`TUNER ${on ? 1 : 0}`)
  }
  cabinet(on: boolean, level: number) {
    return this.request(`CAB ${on ? 1 : 0} ${Math.round(level)}`)
  }
  model(index: number) {
    return this.request(`MODEL ${index}`, 30000)
  }
  load(index: number) {
    return this.request(`LOAD ${index}`, 30000)
  }
  song(index: number) {
    return this.request(`SONG ${index}`, 30000)
  }
  save() {
    return this.json<PresetList>('SAVE', 15000)
  }
  saveAs(name: string) {
    return this.json<PresetList>(`SAVEAS ${encodeName(name)}`, 15000)
  }
  rename(index: number, name: string) {
    return this.json<PresetList>(`RENAME ${index} ${encodeName(name)}`, 15000)
  }
  remove(index: number) {
    return this.json<PresetList>(`DELETE ${index}`, 15000)
  }
  move(from: number, to: number) {
    return this.json<PresetList>(`MOVE ${from} ${to}`, 15000)
  }
  mode(mode: 'audio' | 'maintenance') {
    return this.request(`MODE ${mode}`)
  }
  telemetry(on: boolean) {
    return this.request(`TELEMETRY ${on ? 1 : 0}`)
  }
  deleteModel(id: string) {
    return this.request(`DELMODEL ${id}`, 15000)
  }

  /** UPLOAD/CHUNK/COMMIT. Returns COMMIT's reply body. */
  async upload(
    kind: 'presets' | 'setlist' | 'model',
    bytes: Uint8Array,
    extra = '',
    onProgress?: (done: number) => void,
  ) {
    await this.request(`UPLOAD ${kind} ${bytes.length}${extra ? ' ' + extra : ''}`)
    for (let at = 0; at < bytes.length; at += CHUNK_BYTES) {
      await this.request(`CHUNK ${toBase64(bytes.subarray(at, at + CHUNK_BYTES))}`)
      onProgress?.(Math.min(bytes.length, at + CHUNK_BYTES) / bytes.length)
    }
    // A model is tuned on the pedal after it arrives: that takes a while.
    return this.request('COMMIT', kind === 'model' ? 180000 : 20000)
  }

  async importPresets(document: string): Promise<PresetList> {
    const body = await this.upload('presets', new TextEncoder().encode(document))
    return JSON.parse(body) as PresetList
  }

  async storeSetlist(setlist: Setlist): Promise<Setlist> {
    const clean = (s: string) => s.replace(/[\t\r\n]/g, ' ')
    const text = [
      setlist.on ? '1' : '0',
      ...setlist.songs.map((s) => `${clean(s.song)}\t${clean(s.preset)}`),
    ].join('\n')
    const body = await this.upload('setlist', new TextEncoder().encode(text))
    return JSON.parse(body) as Setlist
  }

  uploadModel(id: string, name: string, nam: Uint8Array, onProgress?: (done: number) => void) {
    return this.upload('model', nam, `${encodeName(id)} ${encodeName(name)}`, onProgress)
  }

  async close() {
    try {
      await this.request('BYE', 1000)
    } catch {
      /* already gone */
    }
    await this.transport.close()
  }
}

/** A model id the pedal accepts: [A-Za-z0-9_-], at most 23 characters. */
export function modelId(name: string): string {
  const id = name
    .toLowerCase()
    .replace(/[^a-z0-9]+/g, '-')
    .replace(/^-+|-+$/g, '')
    .slice(0, 23)
  return id || 'model'
}
