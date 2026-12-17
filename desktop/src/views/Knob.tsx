import { useEffect, useRef, useState } from 'react'
import type { ParamInfo } from '../pedal/protocol'
import { formatValue } from '../pedal/protocol'

// A rotary knob: drag up/down (Shift for fine), scroll, arrow keys, double-click
// to reset. Sends on release and at most every 60 ms while dragging.
export function Knob({
  info,
  value,
  onChange,
  size = 54,
  style = 'chrome',
  disabled,
}: {
  info: ParamInfo
  value: number
  onChange: (v: number) => void
  size?: number
  style?: 'chrome' | 'chicken' | 'black'
  disabled?: boolean
}) {
  const [local, setLocal] = useState(value)
  const dragging = useRef<{ y: number; v: number } | null>(null)
  const lastSent = useRef(0)
  const pendingSend = useRef<ReturnType<typeof setTimeout> | null>(null)

  useEffect(() => {
    if (!dragging.current) setLocal(value)
  }, [value])

  const clamp = (v: number) => {
    const stepped = Math.round((v - info.min) / info.step) * info.step + info.min
    return Math.max(info.min, Math.min(info.max, stepped))
  }
  const send = (v: number, now = false) => {
    if (pendingSend.current) clearTimeout(pendingSend.current)
    const wait = now ? 0 : Math.max(0, 60 - (Date.now() - lastSent.current))
    pendingSend.current = setTimeout(() => {
      lastSent.current = Date.now()
      onChange(v)
    }, wait)
  }
  const set = (v: number, now = false) => {
    const c = clamp(v)
    setLocal(c)
    send(c, now)
  }

  const span = info.max - info.min || 1
  const t = (local - info.min) / span
  const angle = -135 + 270 * t
  const r = size / 2

  return (
    <div
      className={`knob knob-${style}${disabled ? ' knob-disabled' : ''}`}
      style={{ width: size + 18 }}
    >
      <svg
        width={size}
        height={size}
        viewBox={`0 0 ${size} ${size}`}
        tabIndex={0}
        role="slider"
        aria-label={info.label}
        aria-valuemin={info.min}
        aria-valuemax={info.max}
        aria-valuenow={local}
        onPointerDown={(e) => {
          if (disabled) return
          ;(e.target as Element).setPointerCapture(e.pointerId)
          dragging.current = { y: e.clientY, v: local }
        }}
        onPointerMove={(e) => {
          const d = dragging.current
          if (!d) return
          const pixels = e.shiftKey ? 600 : 160
          set(d.v + ((d.y - e.clientY) / pixels) * span)
        }}
        onPointerUp={() => {
          if (dragging.current) send(local, true)
          dragging.current = null
        }}
        onDoubleClick={() => !disabled && set(info.neutral, true)}
        onWheel={(e) =>
          !disabled && set(local - Math.sign(e.deltaY) * info.step * (e.shiftKey ? 1 : 4), true)
        }
        onKeyDown={(e) => {
          if (disabled) return
          if (e.key === 'ArrowUp' || e.key === 'ArrowRight') set(local + info.step, true)
          if (e.key === 'ArrowDown' || e.key === 'ArrowLeft') set(local - info.step, true)
        }}
      >
        <defs>
          <radialGradient id="kg" cx="35%" cy="30%" r="80%">
            <stop offset="0%" stopColor="#fdfdfd" />
            <stop offset="45%" stopColor="#b9bcc0" />
            <stop offset="100%" stopColor="#55595e" />
          </radialGradient>
          <radialGradient id="kb" cx="35%" cy="30%" r="80%">
            <stop offset="0%" stopColor="#5b5b5b" />
            <stop offset="100%" stopColor="#0c0c0c" />
          </radialGradient>
        </defs>
        {/* scale ticks */}
        {Array.from({ length: 11 }, (_, i) => {
          const a = ((-135 + 27 * i - 90) * Math.PI) / 180
          return (
            <line
              key={i}
              x1={r + Math.cos(a) * (r - 1)}
              y1={r + Math.sin(a) * (r - 1)}
              x2={r + Math.cos(a) * (r - 5)}
              y2={r + Math.sin(a) * (r - 5)}
              className="knob-tick"
            />
          )
        })}
        <g transform={`rotate(${angle} ${r} ${r})`}>
          {style === 'chicken' ? (
            <>
              <circle cx={r} cy={r} r={r * 0.58} fill="url(#kb)" stroke="#000" />
              <path
                d={`M ${r - r * 0.16} ${r} L ${r} ${r * 0.18} L ${r + r * 0.16} ${r} Z`}
                fill="#1a1a1a"
                stroke="#000"
              />
              <line
                x1={r}
                y1={r * 0.28}
                x2={r}
                y2={r * 0.75}
                stroke="#f2efe6"
                strokeWidth={2.2}
                strokeLinecap="round"
              />
            </>
          ) : (
            <>
              <circle
                cx={r}
                cy={r}
                r={r * 0.72}
                fill={style === 'black' ? 'url(#kb)' : 'url(#kg)'}
                stroke="#222"
                strokeWidth={1}
              />
              <circle cx={r} cy={r} r={r * 0.5} fill="none" stroke="rgba(0,0,0,.25)" />
              <line
                x1={r}
                y1={r * 0.36}
                x2={r}
                y2={r * 0.8}
                stroke={style === 'black' ? '#fff' : '#222'}
                strokeWidth={2.4}
                strokeLinecap="round"
              />
            </>
          )}
        </g>
      </svg>
      <div className="knob-label">{info.label}</div>
      <div className="knob-value">{formatValue(local, info.unit)}</div>
    </div>
  )
}
