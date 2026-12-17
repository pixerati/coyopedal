import { describe, expect, it } from 'vitest'
import {
  BLOCK,
  ROUTE_DEFAULT,
  chainOf,
  decodeRoute,
  routeOfChain,
  routeValid,
} from '../src/pedal/protocol'
import { PedalClient, fromBase64, modelId, toBase64 } from '../src/pedal/client'
import { SimPedal, SimTransport } from '../src/pedal/sim'

describe('routes', () => {
  it('matches the firmware default word (COYOPEDAL_FX_ROUTE_DEFAULT)', () => {
    expect(ROUTE_DEFAULT).toBe(0 | (1 << 3) | (4 << 6) | (2 << 9) | (5 << 12) | (4 << 15))
    expect(chainOf(0)).toEqual([
      BLOCK.gate,
      BLOCK.compressor,
      BLOCK.modulation,
      BLOCK.overdrive,
      'amp',
      BLOCK.delay,
    ])
  })
  it('round-trips a chain and rejects bad words', () => {
    const chain = [
      'amp',
      BLOCK.delay,
      BLOCK.overdrive,
      BLOCK.gate,
      BLOCK.modulation,
      BLOCK.compressor,
    ] as (number | 'amp')[]
    const word = routeOfChain(chain)
    expect(routeValid(word)).toBe(true)
    expect(chainOf(word)).toEqual(chain)
    expect(decodeRoute(word).before).toEqual([])
    expect(routeValid(0)).toBe(false)
    expect(() =>
      routeOfChain([
        BLOCK.reverb,
        BLOCK.gate,
        BLOCK.compressor,
        BLOCK.modulation,
        'amp',
        BLOCK.delay,
      ]),
    ).toThrow()
  })
})

describe('client against the demo pedal', () => {
  const client = () => new PedalClient(new SimTransport(new SimPedal(), 0))

  it('says hello and reads state', async () => {
    const c = client()
    const h = await c.hello()
    expect(h.protocol).toBe(1)
    expect(h.blocks).toHaveLength(6)
    const s = await c.state()
    expect(s.blocks).toHaveLength(6)
    expect(routeValid(s.route) || s.route === 0).toBe(true)
  })

  it('edits, rewires, saves and reorders presets', async () => {
    const c = client()
    const before = await c.presets()
    await c.set(BLOCK.overdrive, 0, 40)
    const word = routeOfChain([
      'amp',
      BLOCK.gate,
      BLOCK.compressor,
      BLOCK.modulation,
      BLOCK.overdrive,
      BLOCK.delay,
    ])
    await c.route(word)
    let s = await c.state()
    expect(s.route).toBe(word)
    expect(s.edited).toBe(true)
    const saved = await c.saveAs('Fuzz after amp')
    expect(saved.presets).toHaveLength(before.presets.length + 1)
    const moved = await c.move(saved.presets.length - 1, 0)
    expect(moved.presets[0].name).toBe('Fuzz after amp')
    await c.load(1)
    await c.load(0)
    s = await c.state()
    expect(s.route).toBe(word)
    await expect(c.request('NOPE')).rejects.toThrow()
  })

  it('uploads a setlist and a preset document', async () => {
    const c = client()
    const presets = await c.presets()
    const list = await c.storeSetlist({
      on: true,
      max: 60,
      songs: [{ song: 'Opener', preset: presets.presets[0].name }],
    })
    expect(list.songs).toEqual([{ song: 'Opener', preset: presets.presets[0].name }])
    const doc = await c.presetsDocument()
    const again = await c.importPresets(doc)
    expect(again.presets.map((p) => p.name)).toEqual(presets.presets.map((p) => p.name))
  })

  it('only takes models in maintenance mode', async () => {
    const pedal = new SimPedal()
    const c = new PedalClient(new SimTransport(pedal, 0))
    await expect(c.uploadModel('x', 'X', new Uint8Array(10))).rejects.toThrow(/maintenance/)
  })
})

describe('helpers', () => {
  it('base64 and model ids', () => {
    const bytes = new Uint8Array([0, 1, 2, 250, 255])
    expect(fromBase64(toBase64(bytes))).toEqual(bytes)
    expect(modelId('Vox AC30 – Top Boost!')).toMatch(/^[a-z0-9-]{1,23}$/)
  })
})
