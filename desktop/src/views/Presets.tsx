import { useState } from 'react'
import { usePedal } from '../pedal/store'
import { desktop } from '../lib/desktop'
import { NotConnected } from './Rig'

export function Presets() {
  const { hello, presets, models, state, run, setPresets } = usePedal()
  const [editing, setEditing] = useState<number | null>(null)
  const [name, setName] = useState('')
  const [newName, setNewName] = useState('')
  const [dragFrom, setDragFrom] = useState<number | null>(null)
  if (!hello) return <NotConnected />
  if (!presets) return <div className="empty">Loading presets…</div>
  const live = hello.mode === 'audio'
  const ampName = (profile: string) => models?.models.find((m) => m.id === profile)?.name ?? profile

  const update = async (label: string, fn: Parameters<typeof run>[1]) => {
    const r = (await run(label, fn)) as typeof presets | undefined
    if (r && 'presets' in r) setPresets(r)
  }

  return (
    <div className="page">
      <header className="page-head">
        <div>
          <h1>Presets</h1>
          <p>
            {presets.presets.length} of {hello.presetMax}. Click to recall. Drag to reorder.
          </p>
        </div>
        <div className="row">
          <button
            onClick={async () => {
              const doc = await run('Reading presets…', (c) => c.presetsDocument())
              if (doc)
                await desktop.files.save('coyopedal-presets.json', new TextEncoder().encode(doc), [
                  { name: 'Preset file', extensions: ['json'] },
                ])
            }}
          >
            Export all…
          </button>
          <button
            onClick={async () => {
              const [file] = await desktop.files.open([
                { name: 'Preset file', extensions: ['json'] },
              ])
              if (!file) return
              const text = new TextDecoder().decode(file.data)
              if (
                !confirm(
                  `Replace all ${presets.presets.length} presets on the pedal with the ones in ${file.name}?`,
                )
              )
                return
              const r = await run('Importing presets…', (c) => c.importPresets(text))
              if (r) setPresets(r)
            }}
          >
            Import…
          </button>
        </div>
      </header>

      {live && state && (
        <div className="savebar">
          <div>
            <b>{presets.presets[presets.active]?.name ?? '—'}</b>
            {state.edited && <span className="edited">edited</span>}
          </div>
          <button
            className="primary"
            disabled={!state.edited}
            onClick={() => update('Saving…', (c) => c.save())}
          >
            Save
          </button>
          <form
            className="row"
            onSubmit={(e) => {
              e.preventDefault()
              if (!newName.trim()) return
              void update('Saving…', (c) => c.saveAs(newName.trim()))
              setNewName('')
            }}
          >
            <input
              placeholder="New preset name"
              maxLength={23}
              value={newName}
              onChange={(e) => setNewName(e.target.value)}
            />
            <button
              type="submit"
              disabled={!newName.trim() || presets.presets.length >= hello.presetMax}
            >
              Save as new
            </button>
          </form>
        </div>
      )}

      <ol className="preset-list">
        {presets.presets.map((p, i) => (
          <li
            key={`${i}-${p.name}`}
            className={`${i === presets.active ? 'active' : ''}${dragFrom === i ? ' dragging' : ''}`}
            draggable={editing === null}
            onDragStart={() => setDragFrom(i)}
            onDragOver={(e) => e.preventDefault()}
            onDrop={() => {
              if (dragFrom !== null && dragFrom !== i)
                void update('Reordering…', (c) => c.move(dragFrom, i))
              setDragFrom(null)
            }}
            onDragEnd={() => setDragFrom(null)}
          >
            <span className="num">{i + 1}</span>
            {editing === i ? (
              <form
                className="row grow"
                onSubmit={(e) => {
                  e.preventDefault()
                  void update('Renaming…', (c) => c.rename(i, name.trim()))
                  setEditing(null)
                }}
              >
                <input
                  autoFocus
                  maxLength={23}
                  value={name}
                  onChange={(e) => setName(e.target.value)}
                />
                <button type="submit">OK</button>
                <button type="button" onClick={() => setEditing(null)}>
                  Cancel
                </button>
              </form>
            ) : (
              <button
                className="preset-name grow"
                disabled={!live}
                onClick={() => run('Recalling…', (c) => c.load(i))}
                title={live ? 'Recall' : 'Restart to play to recall'}
              >
                <b>{p.name}</b>
                <small>{ampName(p.profile)}</small>
              </button>
            )}
            {editing !== i && (
              <>
                <button
                  className="ghost"
                  onClick={() => {
                    setEditing(i)
                    setName(p.name)
                  }}
                >
                  Rename
                </button>
                <button
                  className="ghost danger"
                  disabled={presets.presets.length <= 1}
                  onClick={() =>
                    confirm(`Delete "${p.name}" from the pedal?`) &&
                    update('Deleting…', (c) => c.remove(i))
                  }
                >
                  Delete
                </button>
              </>
            )}
          </li>
        ))}
      </ol>
    </div>
  )
}
