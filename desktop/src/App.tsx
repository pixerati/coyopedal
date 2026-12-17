import { useState } from 'react'
import { PedalProvider, usePedal } from './pedal/store'
import { Rig } from './views/Rig'
import { Presets } from './views/Presets'
import { Setlist } from './views/Setlist'
import { Tones } from './views/Tones'
import { Models } from './views/Models'
import { Firmware } from './views/Firmware'
import { Settings } from './views/Settings'

const PAGES = [
  { id: 'rig', label: 'Rig', view: Rig },
  { id: 'presets', label: 'Presets', view: Presets },
  { id: 'setlist', label: 'Setlist', view: Setlist },
  { id: 'tones', label: 'Tone Finder', view: Tones },
  { id: 'models', label: 'Captures', view: Models },
  { id: 'firmware', label: 'Firmware', view: Firmware },
  { id: 'settings', label: 'Settings', view: Settings },
] as const
type PageId = (typeof PAGES)[number]['id']

function StatusBar() {
  const {
    status,
    kind,
    hello,
    state,
    presets,
    busy,
    error,
    setError,
    run,
    setState,
    disconnect,
    connect,
  } = usePedal()
  const name = presets && state ? presets.presets[state.preset]?.name : undefined
  return (
    <footer className="statusbar">
      <span className={'dot ' + status} />
      <span>
        {status === 'connected'
          ? `${kind === 'simulated' ? 'Demo pedal' : 'CoyoPedal'} · ${hello?.mode === 'audio' ? 'playing' : 'maintenance mode'}`
          : status === 'restarting'
            ? 'Pedal restarting…'
            : status === 'connecting'
              ? 'Connecting…'
              : 'Not connected'}
      </span>
      {state && (
        <>
          <span className="preset-name">
            {name ?? '—'}
            {state.edited && <span className="edited">edited</span>}
          </span>
          <button
            className={'pill ' + (state.engaged ? 'on' : '')}
            onClick={() => {
              setState({ ...state, engaged: !state.engaged })
              void run('', (c) => c.engage(!state.engaged))
            }}
          >
            {state.engaged ? 'Engaged' : 'Bypassed'}
          </button>
          <button
            className={'pill ' + (state.tuner ? 'on' : '')}
            onClick={() => {
              setState({ ...state, tuner: !state.tuner })
              void run('', (c) => c.tuner(!state.tuner))
            }}
          >
            Tuner
          </button>
          {state.tuner && state.meters.voiced && (
            <span className="tuner">
              {
                ['C', 'C♯', 'D', 'D♯', 'E', 'F', 'F♯', 'G', 'G♯', 'A', 'A♯', 'B'][
                  state.meters.note % 12
                ]
              }
              {state.meters.octave} {state.meters.cents > 0 ? '+' : ''}
              {Math.round(state.meters.cents)}¢
            </span>
          )}
          {state.edited && (
            <button className="pill primary" onClick={() => void run('Saving…', (c) => c.save())}>
              Save
            </button>
          )}
        </>
      )}
      <span className="grow" />
      {busy && <span className="busy">{busy}</span>}
      {error && (
        <span className="error" onClick={() => setError('')} title="Dismiss">
          {error} ✕
        </span>
      )}
      {status === 'connected' ? (
        <button className="pill" onClick={() => void disconnect()}>
          Disconnect
        </button>
      ) : status === 'disconnected' ? (
        <button className="pill" onClick={() => void connect('serial')}>
          Connect
        </button>
      ) : null}
    </footer>
  )
}

function Shell() {
  const [page, setPage] = useState<PageId>('rig')
  const View = PAGES.find((p) => p.id === page)!.view
  return (
    <div className="app">
      <nav className="sidebar">
        <div className="brand">
          <span className="brand-mark" />
          CoyoPedal
        </div>
        {PAGES.map((p) => (
          <button key={p.id} className={page === p.id ? 'on' : ''} onClick={() => setPage(p.id)}>
            {p.label}
          </button>
        ))}
      </nav>
      <main className="content">
        <View />
      </main>
      <StatusBar />
    </div>
  )
}

export function App() {
  return (
    <PedalProvider>
      <Shell />
    </PedalProvider>
  )
}
