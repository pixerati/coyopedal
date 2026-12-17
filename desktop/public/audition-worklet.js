// AudioWorklet: runs the pedal DSP (audition.wasm) on the audio thread.
// The WebAssembly.Module arrives in processorOptions; prepared models and
// control changes arrive on the port.

const imports = () => {
  const stub = new Proxy({}, { get: () => () => 0 })
  return { wasi_snapshot_preview1: stub, env: stub }
}

class PedalProcessor extends AudioWorkletProcessor {
  constructor(options) {
    super()
    const instance = new WebAssembly.Instance(options.processorOptions.module, imports())
    this.x = instance.exports
    if (this.x._initialize) this.x._initialize()
    this.x.au_init()
    this.frames = 128
    this.input = this.x.au_malloc(this.frames * 4)
    this.left = this.x.au_malloc(this.frames * 4)
    this.right = this.x.au_malloc(this.frames * 4)
    this.channel = 0
    this.clip = null
    this.clipAt = 0
    this.source = 'live'
    this.peak = 0
    this.port.onmessage = (e) => this.message(e.data)
  }

  message(m) {
    const x = this.x
    switch (m.type) {
      case 'load': {
        const p = x.au_malloc(m.bytes.length)
        new Uint8Array(x.memory.buffer, p, m.bytes.length).set(m.bytes)
        const ok = x.au_load(p, m.bytes.length)
        x.au_free(p)
        this.port.postMessage({ type: 'loaded', ok: !!ok, token: m.token })
        break
      }
      case 'param':
        x.au_set_param(m.block, m.index, m.value)
        break
      case 'enable':
        x.au_set_enabled(m.block, m.on ? 1 : 0)
        break
      case 'route':
        x.au_set_route(m.route >>> 0)
        break
      case 'amp':
        x.au_set_amp(m.index, m.value)
        break
      case 'ampOn':
        x.au_set_amp_on(m.on ? 1 : 0)
        break
      case 'engaged':
        x.au_set_engaged(m.on ? 1 : 0)
        break
      case 'channel':
        this.channel = m.channel
        break
      case 'clip':
        this.clip = m.samples
        this.clipAt = 0
        this.source = m.samples ? 'clip' : 'live'
        break
    }
  }

  process(inputs, outputs) {
    const out = outputs[0]
    const frames = out[0].length
    if (frames !== this.frames) return true
    const x = this.x
    let inp = new Float32Array(x.memory.buffer, this.input, frames)
    if (this.source === 'clip' && this.clip) {
      for (let i = 0; i < frames; i++) {
        inp[i] = this.clip[this.clipAt++]
        if (this.clipAt >= this.clip.length) this.clipAt = 0
      }
    } else {
      const chans = inputs[0] || []
      const src = chans[Math.min(this.channel, chans.length - 1)]
      if (src) inp.set(src)
      else inp.fill(0)
    }
    x.au_process(this.input, this.left, this.right, frames)
    // Memory may have grown; take fresh views.
    const l = new Float32Array(x.memory.buffer, this.left, frames)
    const r = new Float32Array(x.memory.buffer, this.right, frames)
    out[0].set(l)
    if (out[1]) out[1].set(r)
    let peak = 0
    for (let i = 0; i < frames; i++) peak = Math.max(peak, Math.abs(l[i]))
    this.peak = Math.max(peak, this.peak * 0.97)
    if ((currentFrame / frames) % 16 === 0)
      this.port.postMessage({ type: 'meter', peak: this.peak })
    return true
  }
}

registerProcessor('coyopedal-audition', PedalProcessor)
