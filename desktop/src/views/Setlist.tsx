import { useEffect, useState } from 'react'
import { usePedal } from '../pedal/store'
import type { Setlist as SetlistT, Song } from '../pedal/protocol'
import { desktop } from '../lib/desktop'
import { NotConnected } from './Rig'

// The show's running order. Each song names a preset; the pedal steps through
// them with the right knob or the stomp switch. Edits stay here until "Send
// to pedal", so a set can be rearranged freely and sent once.
export function Setlist() {
  const { hello, setlist, presets, state, run, setSetlist, setPresets } = usePedal()
  const [draft, setDraft] = useState<SetlistT | null>(setlist)
  const [dragFrom, setDragFrom] = useState<number | null>(null)
  useEffect(() => setDraft(setlist), [setlist])
  if (!hello) return <NotConnected />
  if (!draft || !presets) return <div className="empty">Loading the setlist…</div>
  const names = presets.presets.map((p) => p.name)
  const dirty = JSON.stringify(draft) !== JSON.stringify(setlist)
  const live = hello.mode === 'audio'
  const songs = draft.songs
  const put = (s: Song[]) => setDraft({ ...draft, songs: s })

  const csv = () =>
    'song,preset\n' +
    songs
      .map((s) =>
        [s.song, s.preset]
          .map((x) => (/[",\n]/.test(x) ? `"${x.replace(/"/g, '""')}"` : x))
          .join(','),
      )
      .join('\n') +
    '\n'
  const parseCsv = (text: string): Song[] =>
    text
      .split(/\r?\n/)
      .slice(1)
      .filter((l) => l.trim())
      .map((l) => {
        const cells =
          l
            .match(/("([^"]|"")*"|[^,]*)(,|$)/g)
            ?.map((c) => c.replace(/,$/, '').replace(/^"|"$/g, '').replace(/""/g, '"')) ?? []
        return { song: (cells[0] ?? '').slice(0, 31), preset: (cells[1] ?? '').slice(0, 23) }
      })

  return (
    <div className="page">
      <header className="page-head">
        <div>
          <h1>Setlist</h1>
          <p>
            {songs.length} of {hello.setlistMax} songs. Each song recalls its preset when you step
            to it on the pedal.
          </p>
        </div>
        <div className="row">
          <label className="switch">
            <input
              type="checkbox"
              checked={draft.on}
              onChange={(e) => setDraft({ ...draft, on: e.target.checked })}
            />
            <span>Use the setlist on stage</span>
          </label>
          <button
            onClick={() =>
              desktop.files.save('setlist.csv', new TextEncoder().encode(csv()), [
                { name: 'CSV', extensions: ['csv'] },
              ])
            }
          >
            Export…
          </button>
          <button
            onClick={async () => {
              const [f] = await desktop.files.open([{ name: 'CSV', extensions: ['csv', 'txt'] }])
              if (f) put(parseCsv(new TextDecoder().decode(f.data)).slice(0, hello.setlistMax))
            }}
          >
            Import…
          </button>
          <button disabled={!dirty} onClick={() => setDraft(setlist)}>
            Revert
          </button>
          <button
            className="primary"
            disabled={!dirty}
            onClick={async () => {
              const r = await run('Sending the setlist…', (c) => c.storeSetlist(draft))
              if (r) setSetlist(r)
            }}
          >
            Send to pedal
          </button>
        </div>
      </header>

      <table className="setlist">
        <thead>
          <tr>
            <th />
            <th>#</th>
            <th>Song</th>
            <th>Preset</th>
            <th />
          </tr>
        </thead>
        <tbody>
          {songs.map((s, i) => {
            const missing = s.preset && !names.includes(s.preset)
            const current = live && state?.song === i && !dirty
            return (
              <tr
                key={i}
                className={`${current ? 'current' : ''}${dragFrom === i ? ' dragging' : ''}`}
                onDragOver={(e) => e.preventDefault()}
                onDrop={() => {
                  if (dragFrom === null || dragFrom === i) return
                  const next = [...songs]
                  const [m] = next.splice(dragFrom, 1)
                  next.splice(i, 0, m)
                  put(next)
                  setDragFrom(null)
                }}
              >
                <td
                  className="grip"
                  draggable
                  onDragStart={() => setDragFrom(i)}
                  onDragEnd={() => setDragFrom(null)}
                  title="Drag to reorder"
                >
                  ⋮⋮
                </td>
                <td className="num">{i + 1}</td>
                <td>
                  <input
                    value={s.song}
                    maxLength={31}
                    onChange={(e) =>
                      put(songs.map((x, j) => (j === i ? { ...x, song: e.target.value } : x)))
                    }
                  />
                </td>
                <td>
                  <select
                    className={missing ? 'missing' : ''}
                    value={s.preset}
                    onChange={(e) =>
                      put(songs.map((x, j) => (j === i ? { ...x, preset: e.target.value } : x)))
                    }
                  >
                    <option value="">— choose a preset —</option>
                    {missing && <option value={s.preset}>{s.preset} (missing)</option>}
                    {names.map((n) => (
                      <option key={n} value={n}>
                        {n}
                      </option>
                    ))}
                  </select>
                </td>
                <td className="row">
                  {live && !dirty && (
                    <button
                      className="ghost"
                      onClick={() => run('Going to the song…', (c) => c.song(i))}
                    >
                      Go
                    </button>
                  )}
                  {live && (
                    <button
                      className="ghost"
                      title="Save the pedal's current sound as a new preset named after this song, and assign it"
                      disabled={presets.presets.length >= hello.presetMax}
                      onClick={async () => {
                        const name = s.song.slice(0, 23) || `Song ${i + 1}`
                        const r = await run('Saving…', (c) => c.saveAs(name))
                        if (r) {
                          setPresets(r)
                          put(songs.map((x, j) => (j === i ? { ...x, preset: name } : x)))
                        }
                      }}
                    >
                      Save current sound for this song
                    </button>
                  )}
                  <button
                    className="ghost danger"
                    onClick={() => put(songs.filter((_, j) => j !== i))}
                  >
                    Remove
                  </button>
                </td>
              </tr>
            )
          })}
        </tbody>
      </table>
      <button
        disabled={songs.length >= hello.setlistMax}
        onClick={() =>
          put([...songs, { song: `Song ${songs.length + 1}`, preset: names[presets.active] ?? '' }])
        }
      >
        Add song
      </button>
    </div>
  )
}
