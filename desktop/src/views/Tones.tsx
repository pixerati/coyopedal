// Tone Finder: search captures, audition them through the pedal's own DSP,
// keep the ones you like and send them to the pedal.

import { useEffect, useMemo, useRef, useState } from 'react'
import MiniSearch from 'minisearch'
import { desktop } from '../lib/desktop'
import type { LibraryEntry, LibraryIndex, Settings } from '../lib/desktop'
import { audition, checkNam, inputDevices, pluckedRiff } from '../audio/engine'
import type { Source } from '../audio/engine'
import { usePedal } from '../pedal/store'
import { modelId } from '../pedal/client'
import type { Capture, RepoIndex, ToneResult } from '../tones/sources'
import {
  downloadGitHub,
  downloadTone3000,
  entrySubtitle,
  indexGitHubRepo,
  libraryKey,
  searchTone3000,
  titleFromPath,
  tone3000Captures,
} from '../tones/sources'

type Tab = 'tone3000' | 'local'

interface FolderIndex {
  kind: 'folder'
  root: string
  files: { path: string; rel: string; size: number }[]
  indexed: number
}
type SourceIndex = (RepoIndex & { kind?: 'github' }) | FolderIndex

interface Doc {
  id: string
  title: string
  where: string
  creator: string
  tags: string
  result: ToneResult
}

/** What is loaded in the audition player. */
interface Loaded {
  key: string
  title: string
  capture: string
  nam: Uint8Array
  result: ToneResult
  capturedFrom?: Capture
}

function docsOf(index: LibraryIndex): Doc[] {
  const docs: Doc[] = index.entries.map((e) => ({
    id: 'lib:' + e.key,
    title: e.title,
    where: 'My library',
    creator: e.creator ?? '',
    tags: [e.gear, ...(e.makes ?? []), ...(e.tags ?? [])].filter(Boolean).join(' '),
    result: {
      source: 'library',
      id: e.key,
      title: e.title,
      subtitle: entrySubtitle(e),
      creator: e.creator,
      license: e.license,
      url: e.url,
      gear: e.gear,
      makes: e.makes,
      tags: e.tags,
    },
  }))
  for (const s of index.sources as SourceIndex[]) {
    if (s.kind === 'folder') {
      for (const f of s.files)
        docs.push({
          id: 'folder:' + f.path,
          title: titleFromPath(f.rel),
          where: s.root,
          creator: '',
          tags: f.rel.split('/').slice(0, -1).join(' '),
          result: {
            source: 'folder',
            id: f.path,
            title: titleFromPath(f.rel),
            subtitle: f.rel,
            location: f.path,
          },
        })
    } else {
      for (const f of s.files)
        docs.push({
          id: `gh:${s.repo}:${f.path}`,
          title: titleFromPath(f.path),
          where: s.repo,
          creator: s.repo.split('/')[0],
          tags: f.path.split('/').slice(0, -1).join(' '),
          result: {
            source: 'github',
            id: `${s.repo}:${f.path}`,
            title: titleFromPath(f.path),
            subtitle: `${s.repo} · ${f.path}`,
            creator: s.repo.split('/')[0],
            url: `https://github.com/${s.repo}/blob/${s.branch}/${f.path}`,
            location: `${s.repo}\u0000${s.branch}\u0000${f.path}`,
          },
        })
    }
  }
  return docs
}

export function Tones() {
  const [tab, setTab] = useState<Tab>('local')
  const [query, setQuery] = useState('')
  const [settings, setSettings] = useState<Settings>({})
  const [index, setIndex] = useState<LibraryIndex>({ entries: [], sources: [] })
  const [results, setResults] = useState<ToneResult[]>([])
  const [page, setPage] = useState({ page: 1, pages: 1, total: 0 })
  const [selected, setSelected] = useState<ToneResult | null>(null)
  const [captures, setCaptures] = useState<Capture[] | null>(null)
  const [loaded, setLoaded] = useState<Loaded | null>(null)
  const [problems, setProblems] = useState<Record<string, string>>({})
  const [busy, setBusy] = useState('')
  const [error, setError] = useState('')

  useEffect(() => {
    void desktop.settings.get().then(setSettings)
    void desktop.library.index().then(setIndex)
  }, [])

  const docs = useMemo(() => docsOf(index), [index])
  const search = useMemo(() => {
    const ms = new MiniSearch<Doc>({
      fields: ['title', 'where', 'creator', 'tags'],
      storeFields: ['id'],
      searchOptions: { prefix: true, fuzzy: 0.2, boost: { title: 3 } },
    })
    ms.addAll(docs)
    return ms
  }, [docs])

  // Local results update as you type; TONE3000 searches on Enter (its rate limit is tight).
  useEffect(() => {
    if (tab !== 'local') return
    const byId = new Map(docs.map((d) => [d.id, d]))
    const hits = query.trim()
      ? search.search(query).map((h) => byId.get(String(h.id))!)
      : docs.slice(0, 200)
    setResults(hits.slice(0, 300).map((d) => d.result))
  }, [tab, query, search, docs])

  const attempt = async (label: string, fn: () => Promise<void>) => {
    setBusy(label)
    setError('')
    try {
      await fn()
    } catch (e) {
      setError((e as Error).message)
    } finally {
      setBusy('')
    }
  }

  const runT3k = (p = 1) =>
    attempt('Searching TONE3000…', async () => {
      const r = await searchTone3000(query.trim(), { page: p })
      setResults(r.results)
      setPage({ page: r.page, pages: r.pages, total: r.total })
    })

  const pick = (r: ToneResult) => {
    setSelected(r)
    setCaptures(null)
    if (r.source === 'tone3000')
      void attempt('Listing captures…', async () => {
        setCaptures(await tone3000Captures(r.id))
      })
    else setCaptures([{ id: r.id, name: r.title, location: r.location }])
  }

  const fetchNam = async (r: ToneResult, c: Capture): Promise<Uint8Array> => {
    if (r.source === 'library') {
      const data = await desktop.library.get(r.id)
      if (!data) throw new Error('This capture is missing from the library folder.')
      return data
    }
    if (r.source === 'folder') return desktop.files.read(r.location!)
    if (r.source === 'github') {
      const [repo, branch, path] = r.location!.split('\u0000')
      return downloadGitHub(repo, branch, path)
    }
    return downloadTone3000(c)
  }

  const play = (r: ToneResult, c: Capture) =>
    attempt(`Loading ${c.name}…`, async () => {
      const key =
        r.source === 'library' ? r.id : libraryKey(r.source, r.source === 'tone3000' ? c.id : r.id)
      const nam = await fetchNam(r, c)
      const check = await checkNam(nam)
      if (!check.ok) {
        setProblems((p) => ({ ...p, [key]: check.error ?? 'Not a capture the pedal can run.' }))
        throw new Error(`${c.name}: ${check.error ?? 'the pedal cannot run this capture.'}`)
      }
      await audition.load(nam, c.name)
      setLoaded({ key, title: r.title, capture: c.name, nam, result: r, capturedFrom: c })
    })

  const saveIndex = async (next: LibraryIndex) => {
    setIndex(next)
    await desktop.library.saveIndex(next)
  }

  const keep = (l: Loaded) =>
    attempt('Saving to your library…', async () => {
      if (index.entries.some((e) => e.key === l.key)) return
      await desktop.library.put(l.key, l.nam)
      const r = l.result
      const entry: LibraryEntry = {
        key: l.key,
        title:
          r.source === 'tone3000' && l.capture !== r.title ? `${r.title} – ${l.capture}` : r.title,
        model: l.capture,
        source: r.source === 'library' ? 'file' : r.source,
        creator: r.creator,
        license: r.license,
        url: r.url,
        gear: r.gear,
        makes: r.makes,
        tags: r.tags,
        path: r.source === 'folder' ? r.location : undefined,
        added: Date.now(),
        pedalOk: true,
      }
      await saveIndex({ ...index, entries: [entry, ...index.entries] })
    })

  const forget = (key: string) =>
    attempt('Removing…', async () => {
      await desktop.library.remove(key)
      await saveIndex({ ...index, entries: index.entries.filter((e) => e.key !== key) })
      if (selected?.id === key) setSelected(null)
    })

  const addFile = () =>
    attempt('Adding captures…', async () => {
      const files = await desktop.files.open([{ name: 'NAM capture', extensions: ['nam'] }], true)
      const entries: LibraryEntry[] = []
      for (const f of files) {
        const check = await checkNam(f.data)
        const key = libraryKey('file', f.name + '-' + f.data.length)
        await desktop.library.put(key, f.data)
        entries.push({
          key,
          title: titleFromPath(f.name),
          model: f.name,
          source: 'file',
          added: Date.now(),
          pedalOk: check.ok,
          error: check.error,
        })
      }
      const fresh = entries.filter((e) => !index.entries.some((x) => x.key === e.key))
      await saveIndex({ ...index, entries: [...fresh, ...index.entries] })
    })

  const addFolder = () =>
    attempt('Indexing folder…', async () => {
      const scan = await desktop.files.scanFolder()
      if (!scan) return
      const sources = (index.sources as SourceIndex[]).filter(
        (s) => !(s.kind === 'folder' && s.root === scan.root),
      )
      sources.push({ kind: 'folder', root: scan.root, files: scan.files, indexed: Date.now() })
      await saveIndex({ ...index, sources })
    })

  const refreshRepos = () =>
    attempt('Indexing GitHub repositories…', async () => {
      const repos = settings.githubSources ?? []
      if (!repos.length) throw new Error('Add GitHub repositories of .nam files in Settings first.')
      const keepers = (index.sources as SourceIndex[]).filter((s) => s.kind === 'folder')
      const fresh: SourceIndex[] = []
      const failed: string[] = []
      for (const repo of repos) {
        try {
          fresh.push({ kind: 'github', ...(await indexGitHubRepo(repo)) })
        } catch (e) {
          failed.push(`${repo}: ${(e as Error).message}`)
        }
      }
      await saveIndex({ ...index, sources: [...keepers, ...fresh] })
      if (failed.length) throw new Error(failed.join(' '))
    })

  const repoCount = (index.sources as SourceIndex[]).reduce((n, s) => n + s.files.length, 0)

  return (
    <div className="page tones">
      <header className="page-head">
        <div>
          <h1>Tone Finder</h1>
          <p>
            Search captures, play them through the pedal's own amp engine, and send the ones you
            like to the pedal.
          </p>
        </div>
        <div className="tabs">
          <button className={tab === 'local' ? 'on' : ''} onClick={() => setTab('local')}>
            Library and repositories
          </button>
          <button
            className={tab === 'tone3000' ? 'on' : ''}
            onClick={() => {
              setTab('tone3000')
              setResults([])
            }}
          >
            TONE3000
          </button>
        </div>
      </header>

      <form
        className="searchbar"
        onSubmit={(e) => {
          e.preventDefault()
          if (tab === 'tone3000' && query.trim()) void runT3k(1)
        }}
      >
        <input
          autoFocus
          type="search"
          placeholder={
            tab === 'tone3000'
              ? 'Search TONE3000, e.g. Vox AC30, and press Enter'
              : 'Search your library and indexed repositories'
          }
          value={query}
          onChange={(e) => setQuery(e.target.value)}
        />
        {tab === 'tone3000' ? (
          <button type="submit" className="primary" disabled={!query.trim() || !!busy}>
            Search
          </button>
        ) : (
          <>
            <button type="button" onClick={addFile}>
              Add .nam files…
            </button>
            {desktop.isElectron && (
              <button type="button" onClick={addFolder}>
                Index a folder…
              </button>
            )}
            <button
              type="button"
              onClick={refreshRepos}
              title={(settings.githubSources ?? []).join(', ')}
            >
              Refresh GitHub
            </button>
          </>
        )}
      </form>

      {tab === 'tone3000' && (
        <div className="credit">
          <a onClick={() => desktop.openExternal('https://www.tone3000.com')}>
            Powered by TONE3000
          </a>
          <span>
            Results come live from TONE3000 and are not stored. Only A2 captures are shown, because
            the pedal runs only those.
            {!settings.signedIn && ' Sign in to TONE3000 in Settings to search.'}
          </span>
        </div>
      )}
      {tab === 'local' && (
        <div className="credit">
          <span>
            {index.entries.length} in your library · {repoCount} files indexed from repositories and
            folders. Captures that are not A2 (most older uploads) can't run on the pedal; the
            editor says so when you try one.
          </span>
        </div>
      )}
      {error && <p className="error">{error}</p>}

      <div className="finder">
        <div className="results">
          {busy && <div className="busy-line">{busy}</div>}
          {!results.length && !busy && (
            <div className="empty small">
              {tab === 'tone3000' ? 'Type a search and press Enter.' : 'Nothing here yet.'}
            </div>
          )}
          {results.map((r) => {
            const key = r.source === 'library' ? r.id : libraryKey(r.source, r.id)
            return (
              <button
                key={r.source + r.id}
                className={'result' + (selected?.id === r.id ? ' on' : '')}
                onClick={() => pick(r)}
              >
                {r.image ? (
                  <img src={r.image} alt="" />
                ) : (
                  <div className={'thumb thumb-' + r.source} />
                )}
                <div>
                  <b>{r.title}</b>
                  <small>
                    {[r.subtitle, r.creator && r.source === 'tone3000' ? `by ${r.creator}` : '']
                      .filter(Boolean)
                      .join(' · ')}
                  </small>
                  {problems[key] && <small className="warn">{problems[key]}</small>}
                </div>
                {r.downloads !== undefined && (
                  <span className="count">{r.downloads.toLocaleString()} ↓</span>
                )}
              </button>
            )
          })}
          {tab === 'tone3000' && page.pages > 1 && (
            <div className="row pager">
              <button disabled={page.page <= 1 || !!busy} onClick={() => runT3k(page.page - 1)}>
                Previous
              </button>
              <span>
                Page {page.page} of {page.pages} · {page.total} tones
              </span>
              <button
                disabled={page.page >= page.pages || !!busy}
                onClick={() => runT3k(page.page + 1)}
              >
                Next
              </button>
            </div>
          )}
        </div>

        <div className="detail">
          {selected ? (
            <>
              <h2>{selected.title}</h2>
              <p className="muted">
                {[selected.subtitle, selected.creator && `by ${selected.creator}`, selected.license]
                  .filter(Boolean)
                  .join(' · ')}
              </p>
              {selected.url && (
                <p>
                  <a onClick={() => desktop.openExternal(selected.url!)}>Open its page</a>
                </p>
              )}
              <h3>Captures</h3>
              {!captures && <div className="busy-line">Loading…</div>}
              {captures && !captures.length && (
                <p className="muted">No A2 captures in this tone.</p>
              )}
              <ul className="captures">
                {captures?.map((c) => {
                  const key =
                    selected.source === 'library'
                      ? selected.id
                      : libraryKey(
                          selected.source,
                          selected.source === 'tone3000' ? c.id : selected.id,
                        )
                  const playing = loaded?.key === key
                  return (
                    <li key={c.id} className={playing ? 'on' : ''}>
                      <span>
                        {c.name}
                        {c.size && <small> · {c.size}</small>}
                        {problems[key] && <small className="warn"> · {problems[key]}</small>}
                      </span>
                      <button
                        className={playing ? 'primary' : ''}
                        disabled={!!busy}
                        onClick={() => play(selected, c)}
                      >
                        {playing ? 'Playing' : 'Audition'}
                      </button>
                    </li>
                  )
                })}
              </ul>
              {selected.source === 'library' && (
                <button className="danger" onClick={() => forget(selected.id)}>
                  Remove from library
                </button>
              )}
            </>
          ) : (
            <div className="empty small">Pick a tone to see its captures.</div>
          )}
        </div>

        <AuditionPanel
          loaded={loaded}
          onKeep={keep}
          inLibrary={!!loaded && index.entries.some((e) => e.key === loaded.key)}
        />
      </div>
    </div>
  )
}

function AuditionPanel({
  loaded,
  onKeep,
  inLibrary,
}: {
  loaded: Loaded | null
  onKeep: (l: Loaded) => void
  inLibrary: boolean
}) {
  const { hello, state, models, run, refresh, switchMode, busy } = usePedal()
  const [devices, setDevices] = useState<MediaDeviceInfo[]>([])
  const [source, setSource] = useState<'riff' | 'clip' | 'live'>('riff')
  const [clip, setClip] = useState<Source | null>(null)
  const [deviceId, setDeviceId] = useState('')
  const [channel, setChannel] = useState(0)
  const [withPedals, setWithPedals] = useState(true)
  const [on, setOn] = useState(false)
  const [peak, setPeak] = useState(0)
  const [sent, setSent] = useState('')
  const [progress, setProgress] = useState(0)
  const meter = useRef(0)

  useEffect(() => {
    void desktop.settings.get().then((s) => {
      if (s.inputDeviceId) setDeviceId(s.inputDeviceId)
      if (s.inputChannel !== undefined) setChannel(s.inputChannel)
    })
    audition.onMeter = (p) => {
      meter.current = Math.max(p, meter.current * 0.85)
    }
    const t = setInterval(() => setPeak(meter.current), 80)
    return () => {
      clearInterval(t)
      audition.onMeter = undefined
    }
  }, [])

  // Follow the pedal's pedals, order and amp knobs while auditioning.
  useEffect(() => {
    audition.mirror(state, withPedals)
  }, [state, withPedals, loaded])

  useEffect(() => {
    audition.setEngaged(on)
  }, [on, loaded])

  const useSource = async (kind: 'riff' | 'clip' | 'live', id = deviceId, ch = channel) => {
    setSource(kind)
    await audition.start()
    if (kind === 'live') {
      await audition.useSource({ kind: 'live', deviceId: id || undefined, channel: ch })
      setDevices(await inputDevices())
    } else if (kind === 'clip' && clip) await audition.useSource(clip)
    else
      await audition.useSource({ kind: 'clip', name: 'Built-in riff', samples: pluckedRiff(48000) })
  }

  const send = async () => {
    if (!loaded) return
    setSent('')
    const name = (
      loaded.result.source === 'tone3000' && loaded.capture !== loaded.title
        ? `${loaded.title} ${loaded.capture}`
        : loaded.title
    ).slice(0, 31)
    const id = modelId(name)
    const r = await run(`Sending ${name} to the pedal…`, (c) =>
      c.uploadModel(id, name, loaded.nam, setProgress),
    )
    setProgress(0)
    if (r !== undefined) {
      setSent(`${name} is on the pedal. Restart to play, then pick it on the amp.`)
      await refresh()
    }
  }

  const slotsLeft = models ? models.userSlots - models.userModels.length : 0

  return (
    <div className="audition">
      <h3>Audition</h3>
      <div className="now">
        {loaded ? <b>{loaded.capture}</b> : <span className="muted">Nothing loaded</span>}
      </div>
      <div className="row">
        <button
          className={'big ' + (on ? 'primary' : '')}
          disabled={!loaded}
          onClick={async () => {
            await audition.start()
            setOn(!on)
          }}
        >
          {on ? '■ Stop' : '▶ Play'}
        </button>
        <div className="meter">
          <div
            style={{ width: `${Math.min(100, peak * 100)}%` }}
            className={peak > 0.98 ? 'clip' : ''}
          />
        </div>
      </div>
      <label>
        Play
        <select
          value={source}
          onChange={(e) => void useSource(e.target.value as 'riff' | 'clip' | 'live')}
        >
          <option value="riff">the built-in riff</option>
          <option value="clip" disabled={!clip}>
            {clip?.kind === 'clip' ? clip.name : 'a DI recording'}
          </option>
          <option value="live">my guitar (audio input)</option>
        </select>
      </label>
      <button
        onClick={async () => {
          const [f] = await desktop.files.open([
            { name: 'DI recording', extensions: ['wav', 'aif', 'aiff', 'mp3', 'flac', 'm4a'] },
          ])
          if (!f) return
          const c = await audition.loadClipFile(f.name, f.data)
          setClip(c)
          setSource('clip')
          await audition.start()
          await audition.useSource(c)
        }}
      >
        Load a DI recording…
      </button>
      {source === 'live' && (
        <>
          <label>
            Input
            <select
              value={deviceId}
              onChange={(e) => {
                setDeviceId(e.target.value)
                void desktop.settings.set({ inputDeviceId: e.target.value })
                void useSource('live', e.target.value)
              }}
            >
              <option value="">Default input</option>
              {devices.map((d) => (
                <option key={d.deviceId} value={d.deviceId}>
                  {d.label || 'Audio input'}
                </option>
              ))}
            </select>
          </label>
          <label>
            Channel
            <select
              value={channel}
              onChange={(e) => {
                const ch = Number(e.target.value)
                setChannel(ch)
                void desktop.settings.set({ inputChannel: ch })
                void useSource('live', deviceId, ch)
              }}
            >
              <option value={0}>1 (left)</option>
              <option value={1}>2 (right)</option>
            </select>
          </label>
          <p className="muted small">
            Use headphones: the speakers would feed back into the guitar input.
          </p>
        </>
      )}
      <label className="check">
        <input
          type="checkbox"
          checked={withPedals}
          onChange={(e) => setWithPedals(e.target.checked)}
          disabled={!state}
        />
        Use the pedal's current stompboxes and amp knobs
      </label>
      {!state && (
        <p className="muted small">
          Connect the pedal while it is playing to hear its knobs and pedals here too.
        </p>
      )}

      <hr />
      <button disabled={!loaded || inLibrary} onClick={() => loaded && onKeep(loaded)}>
        {inLibrary ? 'In your library' : 'Keep in my library'}
      </button>
      {loaded?.result.source === 'tone3000' && (
        <p className="muted small">Keeps its creator, license and link with it.</p>
      )}
      {hello?.mode === 'maintenance' ? (
        <>
          <button className="primary" disabled={!loaded || !!busy || slotsLeft <= 0} onClick={send}>
            Send to pedal
          </button>
          <p className="muted small">
            {slotsLeft} of {models?.userSlots ?? 0} capture slots free. The pedal tunes the capture
            after it arrives; that takes about a minute.
          </p>
        </>
      ) : hello ? (
        <>
          <button disabled={!!busy} onClick={() => switchMode('maintenance')}>
            Restart pedal to receive captures
          </button>
          <p className="muted small">
            The pedal takes new captures in maintenance mode, when it is not playing.
          </p>
        </>
      ) : (
        <p className="muted small">Connect the pedal to send captures to it.</p>
      )}
      {progress > 0 && (
        <div className="progress">
          <div style={{ width: `${progress * 100}%` }} />
        </div>
      )}
      {sent && <p className="ok">{sent}</p>}
    </div>
  )
}
