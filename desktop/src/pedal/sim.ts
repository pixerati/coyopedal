// A simulated pedal that speaks the USB link protocol, so the editor can be
// used (and tested) with no hardware: "Demo pedal" in the connect menu. Its
// blocks, ranges and factory presets are the firmware's own
// (src/audio/effects.cpp, assets/presets.json, assets/models/factory.json).

import type { Transport } from './client'
import { fromBase64 } from './client'
import type { BlockInfo, PedalState, Song } from './protocol'
import { AMP_BLOCK, BLOCK_KEYS, ROUTE_DEFAULT, chainOf, routeValid } from './protocol'

const P = (
  label: string,
  unit: string,
  min: number,
  max: number,
  step: number,
  neutral: number,
) => ({
  label,
  unit,
  min,
  max,
  step,
  neutral,
})

export const SIM_BLOCKS: BlockInfo[] = [
  {
    id: 0,
    name: 'Hard Gate',
    params: [P('THRESH', 'dB/10', -800, -200, 10, -600), P('RELEASE', 'ms', 20, 500, 10, 120)],
  },
  {
    id: 1,
    name: 'Studio VCA',
    params: [
      P('THRESH', 'dB/10', -400, 0, 10, -180),
      P('RATIO', 'ratio/10', 15, 200, 5, 40),
      P('ATTACK', 'ms', 1, 100, 1, 10),
      P('RELEASE', 'ms', 20, 1000, 10, 150),
      P('MAKEUP', 'dB/10', 0, 240, 5, 0),
    ],
  },
  {
    id: 2,
    name: 'Klon',
    params: [
      P('DRIVE', 'dB/10', 0, 400, 5, 200),
      P('TONE', 'Hz', 1500, 8000, 100, 4000),
      P('LEVEL', 'dB/10', -200, 60, 5, 0),
    ],
  },
  {
    id: 3,
    name: 'Spring',
    params: [
      P('OUTPUT', 'mode', 0, 1, 1, 0),
      P('MIX', '%', 0, 100, 1, 25),
      P('DECAY', 'ms', 200, 8000, 100, 1800),
      P('DAMPING', '%', 0, 100, 1, 50),
      P('PREDELAY', 'ms', 0, 120, 5, 20),
    ],
  },
  {
    id: 4,
    name: 'Chorus',
    params: [
      P('RATE', 'Hz/10', 1, 100, 1, 8),
      P('DEPTH', '%', 0, 100, 1, 40),
      P('DELAY', 'ms', 5, 35, 1, 16),
      P('MIX', '%', 0, 100, 1, 45),
    ],
  },
  {
    id: 5,
    name: 'Digital',
    params: [
      P('TIME', 'ms', 20, 2000, 10, 400),
      P('FEEDBK', '%', 0, 95, 1, 35),
      P('MIX', '%', 0, 100, 1, 30),
    ],
  },
]

interface SimPreset {
  name: string
  profile: string
  amp: number[]
  ampOn: boolean
  blocks: { block: string; enabled: boolean; params: number[] }[]
  chain?: string[]
}

const FACTORY: SimPreset[] = [
  {
    name: 'Silver Lining',
    profile: 'volum-herbert-1-v30',
    amp: [20, 40, -30, 10, -10, 20],
    ampOn: true,
    blocks: [
      { block: 'gate', enabled: true, params: [-640, 150] },
      { block: 'compressor', enabled: true, params: [-180, 30, 15, 200, 30] },
      { block: 'overdrive', enabled: false, params: [200, 4000, 0] },
      { block: 'reverb', enabled: true, params: [0, 22, 1800, 40, 15] },
      { block: 'modulation', enabled: false, params: [8, 40, 16, 45] },
      { block: 'delay', enabled: false, params: [400, 25, 10] },
    ],
  },
  {
    name: 'Velvet Crunch',
    profile: 'volum-herbert-1-v30',
    amp: [20, 95, -40, 20, 0, 10],
    ampOn: true,
    blocks: [
      { block: 'gate', enabled: true, params: [-600, 120] },
      { block: 'compressor', enabled: false, params: [-180, 40, 10, 150, 0] },
      { block: 'overdrive', enabled: true, params: [150, 4500, 0] },
      { block: 'reverb', enabled: true, params: [0, 18, 1500, 50, 20] },
      { block: 'modulation', enabled: false, params: [8, 40, 16, 45] },
      { block: 'delay', enabled: true, params: [380, 30, 18] },
    ],
  },
  {
    name: 'Ampete Heavy',
    profile: 'volum-ampete-4-amp',
    amp: [20, 120, -50, 20, -10, 10],
    ampOn: true,
    blocks: [
      { block: 'gate', enabled: true, params: [-560, 80] },
      { block: 'compressor', enabled: false, params: [-180, 40, 10, 150, 0] },
      { block: 'overdrive', enabled: true, params: [60, 5000, 20] },
      { block: 'reverb', enabled: false, params: [0, 15, 1200, 50, 10] },
      { block: 'modulation', enabled: false, params: [8, 40, 16, 45] },
      { block: 'delay', enabled: false, params: [400, 25, 10] },
    ],
  },
]

const MODELS = [
  { id: 'volum-herbert-1-v30', name: 'Diezel Herbert C1 V30', user: false, cab: true },
  { id: 'volum-ampete-4-v30', name: 'Ampete One C4 V30', user: false, cab: true },
  { id: 'volum-ampete-4-amp', name: 'Ampete One C4 (amp only)', user: false, cab: false },
]

function clone<T>(x: T): T {
  return JSON.parse(JSON.stringify(x))
}

export class SimPedal {
  mode: 'audio' | 'maintenance' = 'audio'
  presets: SimPreset[] = clone(FACTORY)
  active = 0
  userModels: { id: string; name: string; slot: number }[] = []
  setlist: { on: boolean; songs: Song[] } = {
    on: true,
    songs: [
      { song: 'Opener', preset: 'Silver Lining' },
      { song: 'Second Song', preset: 'Velvet Crunch' },
      { song: 'Closer', preset: 'Ampete Heavy' },
    ],
  }
  song = 0
  live!: SimPreset
  route = ROUTE_DEFAULT
  presence = 0
  engaged = true
  tuner = false
  cab = { on: false, level: 0, path: '' }
  upload: {
    kind: string
    size: number
    data: Uint8Array
    got: number
    id?: string
    name?: string
  } | null = null
  rev = 1

  constructor() {
    this.recall(0)
  }
  get models() {
    return [
      ...MODELS,
      ...this.userModels.map((m) => ({ id: m.id, name: m.name, user: true, cab: false })),
    ]
  }
  recall(i: number) {
    this.active = i
    this.live = clone(this.presets[i])
    this.route = this.live.chain ? routeOfNames(this.live.chain) : ROUTE_DEFAULT
    this.rev++
  }
  edited() {
    const saved = this.presets[this.active]
    const live = {
      ...this.live,
      chain: this.route === ROUTE_DEFAULT ? undefined : namesOfRoute(this.route),
    }
    return (
      JSON.stringify({ ...saved, chain: saved.chain }) !==
      JSON.stringify({ ...live, name: saved.name })
    )
  }
  state(): PedalState {
    const modelIndex = this.models.findIndex((m) => m.id === this.live.profile)
    return {
      rev: this.rev,
      engaged: this.engaged,
      tuner: this.tuner,
      preset: this.active,
      edited: this.edited(),
      model: modelIndex,
      amp: {
        on: this.live.ampOn,
        present: true,
        gains: [...this.live.amp],
        presence: this.presence,
      },
      blocks: BLOCK_KEYS.map((k) => {
        const b = this.live.blocks.find((x) => x.block === k)!
        return { present: true, on: b.enabled, params: [...b.params] }
      }),
      route: this.route,
      chain: chainOf(this.route),
      cabinet: { ...this.cab },
      song: this.setlist.on && this.setlist.songs.length ? this.song : -1,
      meters: {
        gate: false,
        reduction: this.live.blocks[1].enabled ? -Math.round(20 + 15 * Math.random()) : 0,
        voiced: this.tuner,
        cents: this.tuner ? Math.round(10 * Math.sin(Date.now() / 700)) : 0,
        note: this.tuner ? 4 : -1,
        octave: 2,
        mhz: this.tuner ? 82410 : 0,
      },
      dsp: { a: 291_000, b: 298_000, misses: 0, dropped: 0, blockFrames: 64 },
    }
  }
  document() {
    return (
      JSON.stringify(
        {
          version: 3,
          presets: this.presets.map((p) => ({
            name: p.name,
            profile: p.profile,
            amp: p.amp,
            ampOn: p.ampOn,
            ...(p.chain ? { chain: p.chain } : {}),
            blocks: p.blocks.map((b) => ({
              ...b,
              params: [...b.params, 0, 0, 0, 0, 0].slice(0, 5),
            })),
          })),
        },
        null,
        2,
      ) + '\n'
    )
  }
  presetList() {
    return {
      active: this.active,
      edited: this.edited(),
      presets: this.presets.map((p) => ({ name: p.name, profile: p.profile })),
    }
  }
  snapshot(): SimPreset {
    const s = clone(this.live)
    if (this.route !== ROUTE_DEFAULT) s.chain = namesOfRoute(this.route)
    else delete s.chain
    return s
  }

  handle(verb: string, args: string[]): unknown {
    const live = this.mode === 'audio'
    const needLive = () => {
      if (!live) throw new Error('the pedal is in maintenance mode')
    }
    const n = (i: number) => {
      const v = Number(args[i])
      if (!Number.isFinite(v)) throw new Error('bad number')
      return v
    }
    switch (verb) {
      case 'HELLO':
        return {
          protocol: 1,
          device: 'coyopedal-lcd169',
          project: 'coyopedal',
          version: 'demo',
          built: 'simulated',
          mode: this.mode,
          blocks: SIM_BLOCKS,
          setlistMax: 60,
          presetMax: 32,
        }
      case 'BYE':
      case 'PING':
      case 'TELEMETRY':
        return undefined
      case 'STATE':
        return this.state()
      case 'PRESETS':
        return this.presetList()
      case 'PRESETS_DOC':
        return { __raw: btoa(this.document()) }
      case 'MODELS':
        return {
          active: this.models.findIndex((m) => m.id === this.live.profile),
          models: this.models,
          userSlots: 8,
          userModels: this.userModels,
        }
      case 'SETLIST':
        return { on: this.setlist.on, max: 60, songs: this.setlist.songs }
      case 'SET': {
        needLive()
        const [b, i, v] = [n(0), n(1), n(2)]
        if (b === AMP_BLOCK) {
          if (i === 6) this.presence = Math.max(-120, Math.min(120, v))
          else this.live.amp[i] = v
        } else {
          const info = SIM_BLOCKS[b].params[i]
          if (!info) throw new Error('refused')
          this.live.blocks[b].params[i] = Math.max(info.min, Math.min(info.max, v))
        }
        this.rev++
        return undefined
      }
      case 'ENABLE': {
        needLive()
        if (n(0) === AMP_BLOCK) this.live.ampOn = n(1) !== 0
        else this.live.blocks[n(0)].enabled = n(1) !== 0
        this.rev++
        return undefined
      }
      case 'ROUTE':
        needLive()
        if (!routeValid(n(0))) throw new Error('refused')
        this.route = n(0)
        this.rev++
        return undefined
      case 'ENGAGE':
        needLive()
        this.engaged = n(0) !== 0
        this.rev++
        return undefined
      case 'TUNER':
        needLive()
        this.tuner = n(0) !== 0
        this.rev++
        return undefined
      case 'CAB':
        needLive()
        this.cab = { ...this.cab, on: n(0) !== 0, level: n(1) }
        this.rev++
        return undefined
      case 'MODEL':
        needLive()
        if (!this.models[n(0)]) throw new Error('no such model')
        this.live.profile = this.models[n(0)].id
        this.rev++
        return undefined
      case 'LOAD':
        needLive()
        if (!this.presets[n(0)]) throw new Error('Preset not found')
        this.recall(n(0))
        return undefined
      case 'SONG': {
        needLive()
        const s = this.setlist.songs[n(0)]
        if (!s) throw new Error('no such song')
        const p = this.presets.findIndex((x) => x.name === s.preset)
        if (p >= 0) this.recall(p)
        this.song = n(0)
        this.rev++
        return undefined
      }
      case 'SAVE':
        needLive()
        this.presets[this.active] = { ...this.snapshot(), name: this.presets[this.active].name }
        this.rev++
        return this.presetList()
      case 'SAVEAS': {
        needLive()
        const name = decodeURIComponent(args[0] ?? '')
        if (!name || name.length > 23) throw new Error('Enter a preset name')
        if (this.presets.length >= 32) throw new Error('Preset library full (32)')
        this.presets.push({ ...this.snapshot(), name })
        this.active = this.presets.length - 1
        this.rev++
        return this.presetList()
      }
      case 'RENAME': {
        const name = decodeURIComponent(args[1] ?? '')
        if (!this.presets[n(0)] || !name || name.length > 23) throw new Error('Enter a preset name')
        this.presets[n(0)].name = name
        this.rev++
        return this.presetList()
      }
      case 'DELETE': {
        if (this.presets.length <= 1) throw new Error('Keep at least one preset')
        const i = n(0)
        if (!this.presets[i]) throw new Error('Preset not found')
        this.presets.splice(i, 1)
        if (this.active >= i && this.active > 0) this.active--
        this.recall(Math.min(this.active, this.presets.length - 1))
        return this.presetList()
      }
      case 'MOVE': {
        const [from, to] = [n(0), n(1)]
        if (!this.presets[from] || !this.presets[to]) throw new Error('Preset not found')
        const name = this.presets[this.active].name
        const [p] = this.presets.splice(from, 1)
        this.presets.splice(to, 0, p)
        this.active = this.presets.findIndex((x) => x.name === name)
        this.rev++
        return this.presetList()
      }
      case 'UPLOAD': {
        const size = n(1)
        if (args[0] === 'model' && live)
          throw new Error('models are added in maintenance mode (MODE maintenance)')
        this.upload = {
          kind: args[0],
          size,
          data: new Uint8Array(size),
          got: 0,
          id: args[2] && decodeURIComponent(args[2]),
          name: args[3] && decodeURIComponent(args[3]),
        }
        return undefined
      }
      case 'CHUNK': {
        if (!this.upload) throw new Error('no upload in progress')
        const bytes = fromBase64(args[0] ?? '')
        this.upload.data.set(bytes, this.upload.got)
        this.upload.got += bytes.length
        return { received: this.upload.got }
      }
      case 'COMMIT': {
        const u = this.upload
        this.upload = null
        if (!u) throw new Error('no upload in progress')
        if (u.got !== u.size) throw new Error('upload incomplete; cancelled')
        const text = new TextDecoder().decode(u.data)
        if (u.kind === 'presets') {
          const doc = JSON.parse(text)
          if (!Array.isArray(doc.presets) || !doc.presets.length)
            throw new Error('No presets in that file')
          this.presets = doc.presets.map((p: SimPreset) => ({
            ...p,
            blocks: p.blocks.map((b) => ({
              ...b,
              params: b.params.slice(
                0,
                SIM_BLOCKS[BLOCK_KEYS.indexOf(b.block as never)].params.length,
              ),
            })),
          }))
          this.active = Math.min(this.active, this.presets.length - 1)
          this.rev++
          return this.presetList()
        }
        if (u.kind === 'setlist') {
          const [flag, ...lines] = text.split('\n')
          this.setlist = {
            on: flag.trim() === '1',
            songs: lines.filter(Boolean).map((l) => {
              const [song, preset = ''] = l.split('\t')
              return { song, preset }
            }),
          }
          this.rev++
          return { on: this.setlist.on, max: 60, songs: this.setlist.songs }
        }
        if (u.kind === 'model') {
          if (!text.trimStart().startsWith('{'))
            throw new Error("this .nam can't be used: not a NAM file")
          const slot = this.userModels.length
          if (slot >= 8) throw new Error('No free model slot')
          this.userModels = this.userModels.filter((m) => m.id !== u.id)
          this.userModels.push({ id: u.id!, name: u.name ?? u.id!, slot })
          return { id: u.id, slot }
        }
        throw new Error('unknown upload kind')
      }
      case 'DELMODEL':
        if (live) throw new Error('models are removed in maintenance mode')
        if (!this.userModels.some((m) => m.id === args[0])) throw new Error('no such model')
        this.userModels = this.userModels.filter((m) => m.id !== args[0])
        return undefined
      case 'MODE':
      case 'REBOOT':
        return undefined
      default:
        throw new Error('unknown command')
    }
  }
}

function namesOfRoute(route: number): string[] {
  return chainOf(route).map((x) => (x === 'amp' ? 'amp' : BLOCK_KEYS[x]))
}
function routeOfNames(names: string[]): number {
  const at = names.indexOf('amp')
  const ids = names.filter((x) => x !== 'amp').map((x) => BLOCK_KEYS.indexOf(x as never))
  let word = 0
  ids.forEach((b, i) => (word |= b << (3 * i)))
  return (word | (at << 15)) >>> 0
}

let shared: SimPedal | null = null
export function simPedal(): SimPedal {
  return (shared ??= new SimPedal())
}

export class SimTransport implements Transport {
  readonly kind = 'simulated' as const
  private lines: ((l: string) => void)[] = []
  private closers: (() => void)[] = []
  private open = true
  constructor(
    private pedal = simPedal(),
    private latencyMs = 4,
  ) {}

  async write(line: string) {
    if (!this.open) throw new Error('closed')
    const m = /^~(\S+) (\S+) ?(.*)$/.exec(line.trim())
    if (!m) return
    const [, id, verb, rest] = m
    const args = rest ? rest.split(' ') : []
    setTimeout(() => {
      if (!this.open) return
      let reply: string
      try {
        const out = this.pedal.handle(verb, args) as { __raw?: string } | undefined
        reply =
          out === undefined
            ? `~${id} ok`
            : out.__raw
              ? `~${id} ok ${out.__raw}`
              : `~${id} ok ${JSON.stringify(out)}`
      } catch (e) {
        reply = `~${id} err ${(e as Error).message}`
      }
      this.lines.forEach((h) => h(reply))
      if (verb === 'MODE' || verb === 'REBOOT') {
        // The real pedal restarts: the port goes away and comes back.
        const want = args[0]
        if (verb === 'MODE' && (want === 'audio' || want === 'maintenance')) this.pedal.mode = want
        setTimeout(() => this.shut(), 50)
      }
    }, this.latencyMs)
  }
  private shut() {
    if (!this.open) return
    this.open = false
    this.closers.forEach((h) => h())
  }
  onLine(h: (l: string) => void) {
    this.lines.push(h)
  }
  onClose(h: () => void) {
    this.closers.push(h)
  }
  async close() {
    this.shut()
  }
}
