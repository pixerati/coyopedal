// Worker: turns a .nam (JSON) into the prepared image the pedal plays, with
// the pedal's own parser and fixed-point tuner (seconds of work, so not on the
// audio thread). Also answers "would the pedal accept this?" cheaply.

let x = null
const imports = () => {
  const stub = new Proxy({}, { get: () => () => 0 })
  return { wasi_snapshot_preview1: stub, env: stub }
}

function text(ptr) {
  const u = new Uint8Array(x.memory.buffer, ptr, 200)
  return new TextDecoder().decode(u.slice(0, u.indexOf(0)))
}

self.onmessage = async (e) => {
  const m = e.data
  try {
    if (!x) {
      const inst = await WebAssembly.instantiate(m.module, imports())
      x = inst.exports
      if (x._initialize) x._initialize()
    }
    const nam = m.nam
    const j = x.au_malloc(nam.length)
    new Uint8Array(x.memory.buffer, j, nam.length).set(nam)
    const cap = x.au_prepared_bytes() + 4096
    const out = x.au_malloc(cap)
    if (m.type === 'check') {
      const ok = x.au_check(j, nam.length, out, cap)
      self.postMessage({ id: m.id, ok: !!ok, error: ok ? '' : text(x.au_error()) })
    } else {
      const n = x.au_prepare(j, nam.length, out, cap)
      if (!n) self.postMessage({ id: m.id, ok: false, error: text(x.au_error()) })
      else {
        const bytes = new Uint8Array(x.memory.buffer, out, n).slice()
        self.postMessage({ id: m.id, ok: true, bytes }, [bytes.buffer])
      }
    }
    x.au_free(j)
    x.au_free(out)
  } catch (err) {
    self.postMessage({ id: m.id, ok: false, error: String((err && err.message) || err) })
  }
}
