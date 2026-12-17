// The captures on the pedal: factory ones, and the user slots.

import { useState } from 'react'
import { usePedal } from '../pedal/store'
import { desktop } from '../lib/desktop'
import { modelId } from '../pedal/client'
import { checkNam } from '../audio/engine'
import { ModeButton, NotConnected } from './Rig'

export function Models() {
  const { hello, models, state, run, refresh, setState } = usePedal()
  const [progress, setProgress] = useState(0)
  const [note, setNote] = useState('')
  if (!hello) return <NotConnected />
  if (!models) return <div className="empty">Loading captures…</div>
  const live = hello.mode === 'audio'
  const slotsLeft = models.userSlots - models.userModels.length

  const upload = async () => {
    setNote('')
    const files = await desktop.files.open([{ name: 'NAM capture', extensions: ['nam'] }], true)
    for (const f of files.slice(0, slotsLeft)) {
      const check = await checkNam(f.data)
      if (!check.ok) {
        setNote(`${f.name}: ${check.error ?? 'the pedal cannot run this capture'}`)
        continue
      }
      const name = f.name.replace(/\.nam$/i, '').slice(0, 31)
      const ok = await run(`Sending ${name}…`, (c) =>
        c.uploadModel(modelId(name), name, f.data, setProgress),
      )
      setProgress(0)
      if (ok !== undefined) setNote(`${name} is on the pedal.`)
    }
    await refresh()
  }

  return (
    <div className="page">
      <header className="page-head">
        <div>
          <h1>Amp captures</h1>
          <p>
            {models.models.length} on the pedal · {models.userModels.length} of {models.userSlots}{' '}
            user slots used.{' '}
            {live ? 'Click one to play through it.' : 'Add or remove your own captures here.'}
          </p>
        </div>
        <div className="row">
          {!live && (
            <button className="primary" disabled={slotsLeft <= 0} onClick={upload}>
              Add .nam captures…
            </button>
          )}
          <ModeButton />
        </div>
      </header>
      {live && (
        <p className="muted">
          To add or remove captures, restart the pedal in maintenance mode. Find new ones in Tone
          Finder.
        </p>
      )}
      {progress > 0 && (
        <div className="progress">
          <div style={{ width: `${progress * 100}%` }} />
        </div>
      )}
      {note && <p className="ok">{note}</p>}
      <ul className="list">
        {models.models.map((m, i) => {
          const user = models.userModels.find((u) => u.id === m.id)
          const active = live ? state?.model === i : models.active === i
          return (
            <li key={m.id} className={active ? 'on' : ''}>
              <button
                className="name"
                disabled={!live}
                onClick={async () => {
                  if (!state) return
                  setState({ ...state, model: i })
                  await run(`Loading ${m.name}…`, (c) => c.model(i))
                }}
              >
                <b>{m.name}</b>
                <small>
                  {[
                    m.user ? `your capture · slot ${(user?.slot ?? 0) + 1}` : 'factory',
                    m.cab ? 'includes cab' : '',
                  ]
                    .filter(Boolean)
                    .join(' · ')}
                </small>
              </button>
              {m.user && !live && (
                <button
                  className="danger"
                  onClick={async () => {
                    if (
                      !confirm(
                        `Delete ${m.name} from the pedal? Presets that use it fall back to the first capture.`,
                      )
                    )
                      return
                    await run(`Deleting ${m.name}…`, (c) => c.deleteModel(m.id))
                    await refresh()
                  }}
                >
                  Delete
                </button>
              )}
            </li>
          )
        })}
      </ul>
    </div>
  )
}
