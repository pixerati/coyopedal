import { useLayoutEffect, useRef, useState } from 'react'
import type { PointerEvent as ReactPointerEvent } from 'react'
import { Knob } from './Knob'
import { usePedal } from '../pedal/store'
import type { BlockInfo, PedalState } from '../pedal/protocol'
import {
  AMP_BLOCK,
  AMP_PARAMS,
  BLOCK,
  PRESENCE_PARAM,
  chainOf,
  routeOfChain,
} from '../pedal/protocol'

type Item = number | 'amp'

const LOOKS: Record<
  number,
  { color: string; name: string; sub: string; knob: 'chrome' | 'black' }
> = {
  [BLOCK.gate]: { color: '#2c2f33', name: 'HARD GATE', sub: 'noise gate', knob: 'chrome' },
  [BLOCK.compressor]: { color: '#1f4e8c', name: 'STUDIO VCA', sub: 'compressor', knob: 'chrome' },
  [BLOCK.overdrive]: { color: '#c9a227', name: 'KLON', sub: 'overdrive', knob: 'black' },
  [BLOCK.reverb]: { color: '#1d7a74', name: 'SPRING', sub: 'reverb', knob: 'chrome' },
  [BLOCK.modulation]: { color: '#6b3fa0', name: 'CHORUS', sub: 'modulation', knob: 'chrome' },
  [BLOCK.delay]: { color: '#3b7d3a', name: 'DIGITAL', sub: 'delay', knob: 'chrome' },
}

export function Rig() {
  const { state, hello, models, client, setState, run, status } = usePedal()
  const board = useRef<HTMLDivElement>(null)
  const [cables, setCables] = useState<string[]>([])
  const [drag, setDrag] = useState<{
    item: Item
    x: number
    y: number
    dx: number
    dy: number
    over: number | null
  } | null>(null)

  const chain: Item[] = state ? chainOf(state.route) : chainOf(0)
  const full: (Item | 'in' | 'reverb' | 'out')[] = ['in', ...chain, 'reverb', 'out']

  // Patch cables: from each item's output jack to the next item's input jack.
  useLayoutEffect(() => {
    const el = board.current
    if (!el) return
    const draw = () => {
      const box = el.getBoundingClientRect()
      const jack = (key: string, side: 'in' | 'out') => {
        const j = el.querySelector<HTMLElement>(`[data-jack="${key}-${side}"]`)
        if (!j) return null
        const r = j.getBoundingClientRect()
        return {
          x: r.left + r.width / 2 - box.left - el.clientLeft + el.scrollLeft,
          y: r.top + r.height / 2 - box.top - el.clientTop,
        }
      }
      const keys = full.map(String)
      const paths: string[] = []
      for (let i = 0; i + 1 < keys.length; i++) {
        const a = jack(keys[i], 'out')
        const b = jack(keys[i + 1], 'in')
        if (!a || !b) continue
        const sag = 38 + Math.abs(b.x - a.x) * 0.12
        paths.push(
          `M ${a.x} ${a.y} C ${a.x + 30} ${a.y + sag}, ${b.x - 30} ${b.y + sag}, ${b.x} ${b.y}`,
        )
      }
      setCables(paths)
    }
    draw()
    const ro = new ResizeObserver(draw)
    ro.observe(el)
    return () => ro.disconnect()
  }, [state?.route, status])

  if (!hello) return <NotConnected />
  if (hello.mode !== 'audio' || !state)
    return (
      <div className="empty">
        <h2>The pedal is in maintenance mode</h2>
        <p>Live editing works while it is playing.</p>
        <ModeButton />
      </div>
    )

  const info = (b: number): BlockInfo => hello.blocks[b]
  const patch = (fn: (s: PedalState) => PedalState) => setState(fn(structuredClone(state)))

  const setParam = (block: number, index: number, value: number) => {
    patch((s) => {
      if (block === AMP_BLOCK) {
        if (index === 6) s.amp.presence = value
        else s.amp.gains[index] = value
      } else s.blocks[block].params[index] = value
      return s
    })
    client?.set(block, index, value).catch(() => {})
  }
  const toggle = (block: number) => {
    const on = block === AMP_BLOCK ? !state.amp.on : !state.blocks[block].on
    patch((s) => {
      if (block === AMP_BLOCK) s.amp.on = on
      else s.blocks[block].on = on
      return s
    })
    client?.enable(block, on).catch(() => {})
  }

  // ---- Drag to rewire ----
  const startDrag = (item: Item, e: ReactPointerEvent) => {
    if ((e.target as HTMLElement).closest('.knob, button, select, .footswitch')) return
    const r = (e.currentTarget as HTMLElement).getBoundingClientRect()
    ;(e.currentTarget as HTMLElement).setPointerCapture(e.pointerId)
    setDrag({
      item,
      x: e.clientX,
      y: e.clientY,
      dx: e.clientX - r.left,
      dy: e.clientY - r.top,
      over: null,
    })
  }
  const moveDrag = (e: ReactPointerEvent) => {
    if (!drag) return
    const slots = Array.from(board.current?.querySelectorAll<HTMLElement>('[data-slot]') ?? [])
    let over: number | null = null
    let best = Infinity
    for (const s of slots) {
      const r = s.getBoundingClientRect()
      const d = Math.abs(r.left + r.width / 2 - e.clientX)
      if (d < best && e.clientY > r.top - 120 && e.clientY < r.bottom + 120) {
        best = d
        over = Number(s.dataset.slot)
      }
    }
    setDrag({ ...drag, x: e.clientX, y: e.clientY, over: best < 120 ? over : null })
  }
  const endDrag = () => {
    if (!drag) return
    const { item, over } = drag
    setDrag(null)
    if (over === null) return
    const from = chain.indexOf(item)
    const next = chain.filter((x) => x !== item)
    next.splice(over > from ? over - 1 : over, 0, item)
    if (next.join() === chain.join()) return
    const route = routeOfChain(next)
    patch((s) => ({ ...s, route, chain: next }))
    void run('Rewiring…', (c) => c.route(route))
  }

  const fxLoop = chain.indexOf('amp') < chain.length - 1
  const modelName = models?.models[state.model]?.name ?? 'No capture'

  return (
    <div className="rig">
      <div className="rig-hint">
        Drag a pedal or the amp to rewire. Pedals after the amp run in its effects loop. The reverb
        is the only stereo pedal, so it always comes last.
      </div>
      <div
        className={`board${drag ? ' dragging' : ''}`}
        ref={board}
        onPointerMove={moveDrag}
        onPointerUp={endDrag}
      >
        <svg className="cables">
          {cables.map((d, i) => (
            <g key={i}>
              <path d={d} className="cable-shadow" />
              <path d={d} className="cable" />
            </g>
          ))}
        </svg>
        <div className="jackbox" data-key="in">
          <div className="jack" data-jack="in-out" />
          <span>GUITAR</span>
        </div>
        {chain.map((item, i) => (
          <SlotAndItem key={String(item)} index={i} drag={drag} item={item}>
            {item === 'amp' ? (
              <div
                className={`amp${drag?.item === 'amp' ? ' lifted' : ''}`}
                onPointerDown={(e) => startDrag('amp', e)}
              >
                <div className="jack jack-in" data-jack="amp-in" />
                <div className="amp-head">
                  <div className="amp-top">
                    <span className="amp-logo">CoyoAmp</span>
                    <select
                      className="amp-model"
                      value={state.model}
                      onChange={(e) => {
                        const index = Number(e.target.value)
                        patch((s) => ({ ...s, model: index }))
                        void run('Loading the capture…', (c) => c.model(index))
                      }}
                    >
                      {models?.models.map((m, idx) => (
                        <option key={m.id} value={idx}>
                          {m.name}
                          {m.user ? ' (yours)' : ''}
                        </option>
                      ))}
                    </select>
                  </div>
                  <div className="amp-panel">
                    {AMP_PARAMS.map((p, idx) => (
                      <Knob
                        key={p.label}
                        info={p}
                        value={state.amp.gains[idx]}
                        style="chicken"
                        size={44}
                        onChange={(v) => setParam(AMP_BLOCK, idx, v)}
                      />
                    ))}
                    <Knob
                      info={PRESENCE_PARAM}
                      value={state.amp.presence}
                      style="chicken"
                      size={44}
                      onChange={(v) => setParam(AMP_BLOCK, 6, v)}
                    />
                    <div className="amp-switch">
                      <button
                        className={`toggle ${state.amp.on ? 'on' : ''}`}
                        onClick={() => toggle(AMP_BLOCK)}
                        title="Amp on / bypassed"
                      >
                        <span />
                      </button>
                      <div className={`jewel ${state.amp.on ? 'lit' : ''}`} />
                      <small>{state.amp.on ? 'ON' : 'BYPASS'}</small>
                    </div>
                  </div>
                  <div className="amp-plate" title={modelName}>
                    {modelName}
                  </div>
                </div>
                <div className="cab">
                  <div className="cab-grille" />
                  <div className="cab-controls">
                    <button
                      className={`mini ${state.cabinet.on ? 'on' : ''}`}
                      onClick={() => {
                        const on = !state.cabinet.on
                        patch((s) => ({ ...s, cabinet: { ...s.cabinet, on } }))
                        void run('', (c) => c.cabinet(on, state.cabinet.level))
                      }}
                    >
                      CAB IR {state.cabinet.on ? 'ON' : 'OFF'}
                    </button>
                    <small>
                      {state.cabinet.path ||
                        (models?.models[state.model]?.cab ? 'capture includes a cab' : 'no IR')}
                    </small>
                  </div>
                </div>
                <div className="jack jack-out" data-jack="amp-out" />
                {fxLoop && <div className="loop-label">FX LOOP →</div>}
              </div>
            ) : (
              <Stompbox
                id={item}
                info={info(item)}
                state={state.blocks[item]}
                lifted={drag?.item === item}
                onPointerDown={(e) => startDrag(item, e)}
                onParam={(idx, v) => setParam(item, idx, v)}
                onToggle={() => toggle(item)}
              />
            )}
          </SlotAndItem>
        ))}
        <div className="slot" data-slot={chain.length}>
          {drag?.over === chain.length && <div className="slot-marker" />}
        </div>
        <Stompbox
          id={BLOCK.reverb}
          info={info(BLOCK.reverb)}
          state={state.blocks[BLOCK.reverb]}
          fixed
          onParam={(idx, v) => setParam(BLOCK.reverb, idx, v)}
          onToggle={() => toggle(BLOCK.reverb)}
        />
        <div className="jackbox" data-key="out">
          <div className="jack" data-jack="out-in" />
          <span>OUT</span>
        </div>
        {drag && (
          <div className="drag-ghost" style={{ left: drag.x - drag.dx, top: drag.y - drag.dy }}>
            {drag.item === 'amp' ? 'AMP' : LOOKS[drag.item].name}
          </div>
        )}
      </div>
      <DspMeter state={state} />
    </div>
  )
}

function SlotAndItem({
  index,
  drag,
  item,
  children,
}: {
  index: number
  drag: { over: number | null } | null
  item: Item
  children: React.ReactNode
}) {
  return (
    <>
      <div className="slot" data-slot={index}>
        {drag?.over === index && <div className="slot-marker" />}
      </div>
      <div className="rig-item" data-key={String(item)}>
        {children}
      </div>
    </>
  )
}

function Stompbox({
  id,
  info,
  state,
  fixed,
  lifted,
  onPointerDown,
  onParam,
  onToggle,
}: {
  id: number
  info: BlockInfo
  state: { present: boolean; on: boolean; params: number[] }
  fixed?: boolean
  lifted?: boolean
  onPointerDown?: (e: ReactPointerEvent) => void
  onParam: (index: number, value: number) => void
  onToggle: () => void
}) {
  const look = LOOKS[id]
  return (
    <div
      className={`stomp${state.on ? ' on' : ''}${fixed ? ' fixed' : ''}${lifted ? ' lifted' : ''}${!state.present ? ' absent' : ''}`}
      style={{ ['--pedal' as string]: look.color }}
      onPointerDown={onPointerDown}
      data-key={fixed ? 'reverb' : String(id)}
    >
      <div className="jack jack-in" data-jack={`${fixed ? 'reverb' : id}-in`} />
      <div className="jack jack-out" data-jack={`${fixed ? 'reverb' : id}-out`} />
      <div className="stomp-knobs">
        {info.params.map((p, idx) => (
          <Knob
            key={p.label}
            info={p}
            value={state.params[idx] ?? p.neutral}
            size={info.params.length > 3 ? 40 : 46}
            style={look.knob}
            onChange={(v) => onParam(idx, v)}
          />
        ))}
      </div>
      <div className="stomp-name">
        <b>{look.name}</b>
        <small>{look.sub}</small>
      </div>
      <div className={`led ${state.on ? 'lit' : ''}`} />
      <button
        className="footswitch"
        onClick={onToggle}
        title={state.on ? 'Switch off' : 'Switch on'}
      />
      {fixed && <div className="fixed-tag">always last · stereo</div>}
      {!state.present && <div className="fixed-tag">not available</div>}
    </div>
  )
}

function DspMeter({ state }: { state: PedalState }) {
  if (!state.dsp) return null
  // Cycle counts are only filled in while telemetry is on (Firmware → Diagnostics).
  const budget = (240e6 * state.dsp.blockFrames) / 48000
  const a = state.dsp.a ? Math.round((100 * state.dsp.a) / budget) : null
  const b = state.dsp.b ? Math.round((100 * state.dsp.b) / budget) : null
  return (
    <div className="dsp">
      {a !== null && b !== null ? (
        <span>
          DSP core A {a}% · core B {b}%
        </span>
      ) : null}
      {state.dsp.misses > 0 && (
        <span className="warn">{state.dsp.misses} audio deadline misses since boot</span>
      )}
    </div>
  )
}

export function ModeButton() {
  const { hello, switchMode, busy } = usePedal()
  if (!hello) return null
  return hello.mode === 'audio' ? (
    <button disabled={!!busy} onClick={() => switchMode('maintenance')}>
      Restart in maintenance mode
    </button>
  ) : (
    <button className="primary" disabled={!!busy} onClick={() => switchMode('audio')}>
      Restart to play
    </button>
  )
}

export function NotConnected() {
  const { connect, status, error } = usePedal()
  return (
    <div className="empty">
      <h2>Connect your CoyoPedal</h2>
      <p>Plug the pedal into this Mac with a USB-C data cable. The editor finds it by itself.</p>
      <div className="row">
        <button
          className="primary"
          disabled={status === 'connecting'}
          onClick={() => connect('serial')}
        >
          {status === 'connecting' ? 'Connecting…' : 'Connect pedal'}
        </button>
        <button onClick={() => connect('simulated')}>Try the demo pedal</button>
      </div>
      {error && <p className="error">{error}</p>}
    </div>
  )
}
