// Shapes of what the pedal's USB link sends (src/native/services/usb_link.cpp,
// docs/USB_LINK.md) and the route word (src/audio/effects.h).

export const BLOCK = {
  gate: 0,
  compressor: 1,
  overdrive: 2,
  reverb: 3,
  modulation: 4,
  delay: 5,
} as const
export type BlockId = (typeof BLOCK)[keyof typeof BLOCK]
export const AMP_BLOCK = 6
export const BLOCK_KEYS = [
  'gate',
  'compressor',
  'overdrive',
  'reverb',
  'modulation',
  'delay',
] as const
export type BlockKey = (typeof BLOCK_KEYS)[number]

export interface ParamInfo {
  label: string
  unit: string
  min: number
  max: number
  step: number
  neutral: number
}
export interface BlockInfo {
  id: number
  name: string
  params: ParamInfo[]
}
export interface Hello {
  protocol: number
  device: string
  project: string
  version: string
  built: string
  /** The image marker the editor checks before flashing. */
  image?: string
  mode: 'audio' | 'maintenance'
  blocks: BlockInfo[]
  setlistMax: number
  presetMax: number
}
export interface BlockState {
  present: boolean
  on: boolean
  params: number[]
}
export interface PedalState {
  rev: number
  engaged: boolean
  tuner: boolean
  preset: number
  edited: boolean
  model: number
  amp: { on: boolean; present: boolean; gains: number[]; presence: number }
  blocks: BlockState[]
  route: number
  chain: (number | 'amp')[]
  cabinet: { on: boolean; level: number; path: string }
  song: number
  meters: {
    gate: boolean
    reduction: number
    voiced: boolean
    cents: number
    note: number
    octave: number
    mhz: number
  }
  dsp?: { a: number; b: number; misses: number; dropped: number; blockFrames: number }
}
export interface PresetSummary {
  name: string
  profile: string
}
export interface PresetList {
  active: number
  edited: boolean
  presets: PresetSummary[]
}
export interface ModelEntry {
  id: string
  name: string
  user: boolean
  cab: boolean
}
export interface UserModel {
  id: string
  name: string
  slot: number
}
export interface ModelList {
  active: number
  models: ModelEntry[]
  userSlots: number
  userModels: UserModel[]
}
export interface Song {
  song: string
  preset: string
}
export interface Setlist {
  on: boolean
  max: number
  songs: Song[]
}

// The amp's six gains, as src/native/ui/controls.c declares them (tenths of a dB).
export const AMP_PARAMS: ParamInfo[] = [
  { label: 'INPUT', unit: 'dB/10', min: -120, max: 120, step: 5, neutral: 0 },
  { label: 'DRIVE', unit: 'dB/10', min: 0, max: 180, step: 5, neutral: 0 },
  { label: 'LEVEL', unit: 'dB/10', min: -180, max: 60, step: 5, neutral: 0 },
  { label: 'BASS', unit: 'dB/10', min: -120, max: 120, step: 5, neutral: 0 },
  { label: 'MID', unit: 'dB/10', min: -120, max: 120, step: 5, neutral: 0 },
  { label: 'TREBLE', unit: 'dB/10', min: -120, max: 120, step: 5, neutral: 0 },
]
export const PRESENCE_PARAM: ParamInfo = {
  label: 'PRESENCE',
  unit: 'dB/10',
  min: -120,
  max: 120,
  step: 5,
  neutral: 0,
}

// ---- Route word ----
//
// bits 3*i..3*i+2: the block at run position i (i = 0..4); bits 15..17: how
// many of the five run before the amp. Zero / invalid = default.

export const ROUTABLE: number[] = [
  BLOCK.gate,
  BLOCK.compressor,
  BLOCK.overdrive,
  BLOCK.modulation,
  BLOCK.delay,
]
export const ROUTE_DEFAULT = encodeRoute(
  [BLOCK.gate, BLOCK.compressor, BLOCK.modulation, BLOCK.overdrive],
  [BLOCK.delay],
)

export function routeValid(route: number): boolean {
  if (route >>> 18 !== 0 || ((route >>> 15) & 7) > 5) return false
  let seen = 0
  for (let i = 0; i < 5; i++) {
    const b = (route >>> (3 * i)) & 7
    if (b > 5 || b === BLOCK.reverb || seen & (1 << b)) return false
    seen |= 1 << b
  }
  return true
}

export function encodeRoute(beforeAmp: number[], afterAmp: number[]): number {
  const order = [...beforeAmp, ...afterAmp]
  if (order.length !== 5) throw new Error('a route names five blocks')
  let word = 0
  order.forEach((b, i) => (word |= b << (3 * i)))
  word |= beforeAmp.length << 15
  if (!routeValid(word)) throw new Error('a route names each routable block once')
  return word >>> 0
}

export function decodeRoute(route: number): { before: number[]; after: number[] } {
  const r = routeValid(route) ? route : ROUTE_DEFAULT
  const order = [0, 1, 2, 3, 4].map((i) => (r >>> (3 * i)) & 7)
  const split = (r >>> 15) & 7
  return { before: order.slice(0, split), after: order.slice(split) }
}

/** The chain as a list with 'amp' where the profile sits (reverb is always last). */
export function chainOf(route: number): (number | 'amp')[] {
  const { before, after } = decodeRoute(route)
  return [...before, 'amp', ...after]
}

export function routeOfChain(chain: (number | 'amp')[]): number {
  const at = chain.indexOf('amp')
  const blocks = chain.filter((x): x is number => x !== 'amp')
  return encodeRoute(blocks.slice(0, at), blocks.slice(at))
}

// ---- Value formatting, as the pedal's panel shows them ----

export function formatValue(value: number, unit: string): string {
  switch (unit) {
    case 'dB/10':
      return `${(value / 10).toFixed(1)} dB`
    case 'ms':
      return value >= 1000 ? `${(value / 1000).toFixed(2)} s` : `${value} ms`
    case '%':
      return `${value}%`
    case 'ratio/10':
      return `${(value / 10).toFixed(1)}:1`
    case 'Hz':
      return value >= 1000 ? `${(value / 1000).toFixed(1)} kHz` : `${value} Hz`
    case 'Hz/10':
      return `${(value / 10).toFixed(1)} Hz`
    case 'mode':
      return ['Stereo', 'Mono', 'Left', 'Right'][value] ?? String(value)
    default:
      return String(value)
  }
}

// Names travel percent-encoded so a command line never needs quoting.
export function encodeName(name: string): string {
  return Array.from(new TextEncoder().encode(name))
    .map((b) =>
      b > 0x20 && b < 0x7f && b !== 0x25
        ? String.fromCharCode(b)
        : '%' + b.toString(16).padStart(2, '0'),
    )
    .join('')
}
