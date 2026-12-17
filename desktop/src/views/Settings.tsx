import { useEffect, useState } from 'react'
import { desktop } from '../lib/desktop'
import type { Settings as S } from '../lib/desktop'

export function Settings() {
  const [s, setS] = useState<S>({})
  const [repo, setRepo] = useState('')
  const [msg, setMsg] = useState('')
  const [error, setError] = useState('')

  useEffect(() => {
    void desktop.settings.get().then(setS)
  }, [])
  const save = async (patch: Partial<S>) => {
    const next = { ...s, ...patch }
    setS(next)
    await desktop.settings.set(patch)
  }

  return (
    <div className="page settings">
      <header className="page-head">
        <div>
          <h1>Settings</h1>
        </div>
      </header>

      <section>
        <h2>TONE3000</h2>
        <p className="muted">
          Searching TONE3000 needs your own free account and an API key. Create a publishable key in
          your TONE3000 account under API keys, with the redirect address below, then paste it here
          and sign in. The editor only searches live and downloads the captures you choose.
        </p>
        <label>
          Publishable key (client id)
          <input
            value={s.tone3000ClientId ?? ''}
            placeholder="t3k_pk_…"
            onChange={(e) => void save({ tone3000ClientId: e.target.value.trim() })}
          />
        </label>
        <label>
          Redirect address
          <input
            value={s.tone3000Redirect ?? ''}
            placeholder="coyopedal-editor://tone3000"
            onChange={(e) => void save({ tone3000Redirect: e.target.value.trim() })}
          />
        </label>
        <div className="row">
          {s.signedIn ? (
            <button
              onClick={async () => {
                await desktop.tone3000.signOut()
                await save({ signedIn: false })
              }}
            >
              Sign out of TONE3000
            </button>
          ) : (
            <button
              className="primary"
              disabled={!s.tone3000ClientId}
              onClick={async () => {
                setError('')
                try {
                  const ok = await desktop.tone3000.signIn()
                  setS(await desktop.settings.get())
                  setMsg(ok ? 'Signed in to TONE3000.' : 'Sign-in was cancelled.')
                } catch (e) {
                  setError((e as Error).message)
                }
              }}
            >
              Sign in to TONE3000
            </button>
          )}
          <a onClick={() => desktop.openExternal('https://www.tone3000.com/api')}>
            About the TONE3000 API
          </a>
        </div>
      </section>

      <section>
        <h2>GitHub repositories</h2>
        <p className="muted">
          Repositories of .nam files to index in Tone Finder, as owner/name. Only file names are
          indexed; a capture downloads when you audition it. Most older collections are A1 captures,
          which the pedal can't run.
        </p>
        <ul className="list compact">
          {(s.githubSources ?? []).map((r) => (
            <li key={r}>
              <span>{r}</span>
              <button
                onClick={() =>
                  void save({ githubSources: (s.githubSources ?? []).filter((x) => x !== r) })
                }
              >
                Remove
              </button>
            </li>
          ))}
        </ul>
        <form
          className="row"
          onSubmit={(e) => {
            e.preventDefault()
            const r = repo
              .trim()
              .replace(/^https:\/\/github\.com\//, '')
              .replace(/\/$/, '')
            if (!/^[\w.-]+\/[\w.-]+$/.test(r)) return setError('Name a repository as owner/name.')
            setError('')
            void save({ githubSources: [...new Set([...(s.githubSources ?? []), r])] })
            setRepo('')
          }}
        >
          <input placeholder="owner/name" value={repo} onChange={(e) => setRepo(e.target.value)} />
          <button type="submit">Add</button>
        </form>
      </section>

      {msg && <p className="ok">{msg}</p>}
      {error && <p className="error">{error}</p>}

      <section>
        <h2>About</h2>
        <p className="muted">
          CoyoPedal Editor {desktop.isElectron ? '' : '(browser preview) '}· {desktop.platform}. The
          audition engine is the pedal's own amp and effects code, compiled for this computer.
        </p>
      </section>
    </div>
  )
}
