// The audition player: the pedal's own DSP (audition.wasm, built from the
// firmware sources by engine/build.sh) in an AudioWorklet, fed by a guitar
// through the Mac's audio input or by a DI clip.

import type { PedalState } from '../pedal/protocol'
import { AMP_BLOCK } from '../pedal/protocol'

let modulePromise: Promise<WebAssembly.Module> | null = null
function wasm(): Promise<WebAssembly.Module> {
  return (modulePromise ??= fetch(new URL('audition.wasm', document.baseURI)).then(async (r) => {
    if (!r.ok) throw new Error('audition.wasm is missing; run npm run build:engine.')
    return WebAssembly.compile(await r.arrayBuffer())
  }))
}

// ---- Model preparation (Worker) ----

let worker: Worker | null = null
let nextId = 1
const waiting = new Map<number, (m: { ok: boolean; error?: string; bytes?: Uint8Array }) => void>()
async function ask(type: 'prepare' | 'check', nam: Uint8Array) {
  const module = await wasm()
  if (!worker) {
    worker = new Worker(new URL('prepare-worker.js', document.baseURI))
    worker.onmessage = (e) => {
      const done = waiting.get(e.data.id)
      waiting.delete(e.data.id)
      done?.(e.data)
    }
  }
  const id = nextId++
  return new Promise<{ ok: boolean; error?: string; bytes?: Uint8Array }>((resolve) => {
    waiting.set(id, resolve)
    worker!.postMessage({ id, type, module, nam })
  })
}

const prepared = new Map<string, Uint8Array>()
async function digest(bytes: Uint8Array) {
  const h = await crypto.subtle.digest('SHA-256', bytes as BufferSource)
  return Array.from(new Uint8Array(h), (b) => b.toString(16).padStart(2, '0')).join('')
}

/** Would the pedal accept this .nam? (A2-Full, 48 kHz, the exact topology the S3 engine runs.) */
export async function checkNam(nam: Uint8Array): Promise<{ ok: boolean; error?: string }> {
  return ask('check', nam)
}

/** Parse and tune, as the pedal does on import. Cached per file. */
export async function prepareNam(nam: Uint8Array): Promise<Uint8Array> {
  const key = await digest(nam)
  const hit = prepared.get(key)
  if (hit) return hit
  const r = await ask('prepare', nam)
  if (!r.ok || !r.bytes) throw new Error(r.error || 'This capture cannot run on the pedal.')
  prepared.set(key, r.bytes)
  return r.bytes
}

// ---- A built-in clip, so there is something to hear without a guitar ----

export function pluckedRiff(sampleRate: number): Float32Array {
  // Karplus-Strong strings: a palm-muted E5 chug and an open chord, about 6 s.
  const out = new Float32Array(sampleRate * 6)
  const notes: [number, number, number, number][] = []
  const beat = 0.25
  const chug = [82.41, 82.41, 123.47, 82.41, 82.41, 110.0, 82.41, 98.0]
  for (let bar = 0; bar < 2; bar++)
    chug.forEach((f, i) => notes.push([(bar * 8 + i) * beat, f, 0.18, 0.996]))
  ;[82.41, 123.47, 164.81, 207.65, 246.94, 329.63].forEach((f, i) =>
    notes.push([4 + i * 0.03, f, 1.9, 0.9995]),
  )
  for (const [start, freq, length, decay] of notes) {
    const period = Math.round(sampleRate / freq)
    const ring = new Float32Array(period)
    for (let i = 0; i < period; i++) ring[i] = (Math.random() * 2 - 1) * 0.5
    const at = Math.round(start * sampleRate)
    const n = Math.round(length * sampleRate)
    let idx = 0
    for (let i = 0; i < n && at + i < out.length; i++) {
      const next = (idx + 1) % period
      const v = 0.5 * (ring[idx] + ring[next]) * decay
      out[at + i] += ring[idx] * 0.35 * Math.min(1, (n - i) / 400)
      ring[idx] = v
      idx = next
    }
  }
  return out
}

export type Source =
  | { kind: 'live'; deviceId?: string; channel: number }
  | { kind: 'clip'; name: string; samples: Float32Array }

export class Audition {
  private context: AudioContext | null = null
  private node: AudioWorkletNode | null = null
  private input: MediaStreamAudioSourceNode | null = null
  private stream: MediaStream | null = null
  private token = 0
  peak = 0
  onMeter?: (peak: number) => void
  loadedName = ''

  get running() {
    return !!this.context && this.context.state === 'running'
  }

  async start() {
    if (this.context) {
      await this.context.resume()
      return
    }
    const module = await wasm()
    // 48 kHz: every capture is trained at it and the pedal runs at it.
    this.context = new AudioContext({ sampleRate: 48000, latencyHint: 'interactive' })
    await this.context.audioWorklet.addModule(new URL('audition-worklet.js', document.baseURI).href)
    this.node = new AudioWorkletNode(this.context, 'coyopedal-audition', {
      numberOfInputs: 1,
      numberOfOutputs: 1,
      outputChannelCount: [2],
      processorOptions: { module },
    })
    this.node.port.onmessage = (e) => {
      if (e.data.type === 'meter') {
        this.peak = e.data.peak
        this.onMeter?.(this.peak)
      }
    }
    this.node.connect(this.context.destination)
    await this.useSource({ kind: 'clip', name: 'Built-in riff', samples: pluckedRiff(48000) })
  }

  async stop() {
    this.stream?.getTracks().forEach((t) => t.stop())
    this.stream = null
    await this.context?.close()
    this.context = null
    this.node = null
  }

  async useSource(source: Source) {
    if (!this.context || !this.node) return
    this.input?.disconnect()
    this.input = null
    this.stream?.getTracks().forEach((t) => t.stop())
    this.stream = null
    if (source.kind === 'clip') {
      this.node.port.postMessage({ type: 'clip', samples: source.samples })
      return
    }
    this.node.port.postMessage({ type: 'clip', samples: null })
    this.node.port.postMessage({ type: 'channel', channel: source.channel })
    // A guitar wants the raw signal: no echo cancellation, gain control or noise suppression.
    this.stream = await navigator.mediaDevices.getUserMedia({
      audio: {
        deviceId: source.deviceId ? { exact: source.deviceId } : undefined,
        echoCancellation: false,
        autoGainControl: false,
        noiseSuppression: false,
        channelCount: { ideal: 2 },
      },
    })
    this.input = this.context.createMediaStreamSource(this.stream)
    this.input.connect(this.node)
  }

  async loadClipFile(name: string, data: Uint8Array): Promise<Source> {
    const ctx = this.context ?? new OfflineAudioContext(1, 1, 48000)
    const buffer = await ctx.decodeAudioData(data.slice().buffer)
    // Mono, at 48 kHz (decodeAudioData resamples to the context's rate).
    const samples = new Float32Array(buffer.length)
    for (let c = 0; c < buffer.numberOfChannels; c++) {
      const ch = buffer.getChannelData(c)
      for (let i = 0; i < ch.length; i++) samples[i] += ch[i] / buffer.numberOfChannels
    }
    return { kind: 'clip', name, samples }
  }

  async load(nam: Uint8Array, name: string) {
    await this.start()
    const bytes = await prepareNam(nam)
    const token = ++this.token
    await new Promise<void>((resolve, reject) => {
      const handler = (e: MessageEvent) => {
        if (e.data.type !== 'loaded' || e.data.token !== token) return
        this.node!.port.removeEventListener('message', handler)
        if (e.data.ok) resolve()
        else reject(new Error('The engine refused this capture.'))
      }
      this.node!.port.addEventListener('message', handler)
      this.node!.port.postMessage({ type: 'load', bytes, token })
    })
    this.loadedName = name
  }

  /** Play through the same pedals, order and amp settings the pedal has now. */
  mirror(state: PedalState | null, withPedals: boolean) {
    const port = this.node?.port
    if (!port) return
    if (!state) {
      for (let b = 0; b < 6; b++) port.postMessage({ type: 'enable', block: b, on: false })
      return
    }
    port.postMessage({ type: 'route', route: state.route })
    state.blocks.forEach((b, i) => {
      b.params.forEach((v, j) => port.postMessage({ type: 'param', block: i, index: j, value: v }))
      port.postMessage({ type: 'enable', block: i, on: withPedals && b.on })
    })
    state.amp.gains.forEach((v, i) => port.postMessage({ type: 'amp', index: i, value: v }))
    port.postMessage({ type: 'amp', index: 6, value: state.amp.presence })
    port.postMessage({ type: 'ampOn', on: true })
    void AMP_BLOCK
  }

  setEngaged(on: boolean) {
    this.node?.port.postMessage({ type: 'engaged', on })
  }
}

export const audition = new Audition()

export async function inputDevices(): Promise<MediaDeviceInfo[]> {
  try {
    return (await navigator.mediaDevices.enumerateDevices()).filter((d) => d.kind === 'audioinput')
  } catch {
    return []
  }
}
