// Where captures come from.
//
// TONE3000 (the main NAM library) is searched live through its official API
// with the player's own account. Its API terms do not allow mirroring or
// caching the catalog, or building a competing catalog, so nothing from a
// search is stored: only captures the player chooses to download go into the
// local library, with their creator, license and link kept beside them, and
// the app shows "Powered by TONE3000". https://www.tone3000.com/api/terms
//
// GitHub repositories and local folders of .nam files are indexed in full:
// their files are already on disk or published under the repository's own
// license, and only names and paths are indexed until one is downloaded.

import { desktop } from '../lib/desktop'
import type { LibraryEntry } from '../lib/desktop'

export interface ToneResult {
  source: 'tone3000' | 'github' | 'folder' | 'library'
  id: string
  title: string
  subtitle: string
  creator?: string
  license?: string
  url?: string
  image?: string
  gear?: string
  makes?: string[]
  tags?: string[]
  downloads?: number
  favorites?: number
  a2Count?: number
  /** For GitHub and folders: where the file is. */
  location?: string
}

export interface Capture {
  id: string
  name: string
  size?: string
  architecture?: string | null
  url?: string
  location?: string
}

// ---- TONE3000 ----

const T3K = 'https://www.tone3000.com/api/v1'

async function t3kJson<T>(path: string): Promise<T> {
  const r = await desktop.net.fetch(T3K + path, { auth: 'tone3000' })
  if (r.status === 401) throw new Error('Sign in to TONE3000 in Settings to search it.')
  if (r.status === 429)
    throw new Error('TONE3000 is rate-limiting searches; wait a minute and try again.')
  if (r.status >= 400) throw new Error(`TONE3000 answered ${r.status}.`)
  return JSON.parse(r.body ?? '{}') as T
}

interface T3kTone {
  id: number
  title: string
  description?: string
  gear?: string
  images?: string[] | null
  license?: string
  makes?: { id: number; name: string }[]
  tags?: { id: number; name: string }[] | string[]
  user?: { username?: string; display_name?: string }
  a2_models_count?: number
  models_count?: number
  downloads_count?: number
  favorites_count?: number
  url?: string
}
interface Page<T> {
  data: T[]
  page: number
  total: number
  total_pages: number
}

const GEAR_NAMES: Record<string, string> = {
  amp: 'Amp',
  'amp-cab': 'Amp + cab',
  full_rig: 'Full rig',
  pedal: 'Pedal',
  outboard: 'Outboard',
  cab: 'Cab IR',
}

export async function searchTone3000(
  query: string,
  opts: { page?: number; gears?: string[] } = {},
) {
  const params = new URLSearchParams({
    query,
    page: String(opts.page ?? 1),
    page_size: '25',
    format: 'nam',
    // A2 only: the pedal runs A2-Full and nothing else.
    architecture: '2',
  })
  if (opts.gears?.length) params.set('gears', opts.gears.join('_'))
  const page = await t3kJson<Page<T3kTone>>(`/tones/search?${params}`)
  const results: ToneResult[] = page.data.map((t) => ({
    source: 'tone3000',
    id: String(t.id),
    title: t.title,
    subtitle: [GEAR_NAMES[t.gear ?? ''] ?? t.gear, t.makes?.map((m) => m.name).join(', ')]
      .filter(Boolean)
      .join(' · '),
    creator: t.user?.display_name || t.user?.username,
    license: t.license,
    url: t.url ?? `https://www.tone3000.com/tones/${t.id}`,
    image: t.images?.[0],
    gear: t.gear,
    makes: t.makes?.map((m) => m.name),
    tags: (t.tags ?? []).map((x) => (typeof x === 'string' ? x : x.name)),
    downloads: t.downloads_count,
    favorites: t.favorites_count,
    a2Count: t.a2_models_count,
  }))
  return { results, page: page.page, pages: page.total_pages, total: page.total }
}

export async function tone3000Captures(toneId: string): Promise<Capture[]> {
  const page = await t3kJson<
    Page<{
      id: number
      name: string
      size: string
      architecture_version: string | null
      model_url: string
    }>
  >(`/models?tone_id=${encodeURIComponent(toneId)}&architecture=2&page_size=100`)
  return page.data.map((m) => ({
    id: String(m.id),
    name: m.name,
    size: m.size,
    architecture: m.architecture_version,
    url: m.model_url,
  }))
}

export async function downloadTone3000(capture: Capture): Promise<Uint8Array> {
  const r = await desktop.net.fetch(capture.url!, { auth: 'tone3000', binary: true })
  if (r.status >= 400 || !r.data) throw new Error(`Download failed (${r.status}).`)
  return r.data
}

// ---- GitHub repositories ----

export interface RepoIndex {
  repo: string
  branch: string
  files: { path: string; size: number }[]
  indexed: number
}

export async function indexGitHubRepo(repo: string): Promise<RepoIndex> {
  if (!/^[\w.-]+\/[\w.-]+$/.test(repo)) throw new Error('Name a repository as owner/name.')
  const info = await desktop.net.fetch(`https://api.github.com/repos/${repo}`)
  if (info.status >= 400) throw new Error(`GitHub could not find ${repo} (${info.status}).`)
  const branch = JSON.parse(info.body!).default_branch as string
  const tree = await desktop.net.fetch(
    `https://api.github.com/repos/${repo}/git/trees/${encodeURIComponent(branch)}?recursive=1`,
  )
  if (tree.status >= 400) throw new Error(`GitHub refused the file list (${tree.status}).`)
  const files = (JSON.parse(tree.body!).tree as { path: string; type: string; size?: number }[])
    .filter((e) => e.type === 'blob' && e.path.toLowerCase().endsWith('.nam'))
    .map((e) => ({ path: e.path, size: e.size ?? 0 }))
  return { repo, branch, files, indexed: Date.now() }
}

export async function downloadGitHub(
  repo: string,
  branch: string,
  path: string,
): Promise<Uint8Array> {
  const url = `https://raw.githubusercontent.com/${repo}/${encodeURIComponent(branch)}/${path.split('/').map(encodeURIComponent).join('/')}`
  const r = await desktop.net.fetch(url, { binary: true })
  if (r.status >= 400 || !r.data) throw new Error(`Download failed (${r.status}).`)
  return r.data
}

export function titleFromPath(path: string): string {
  const file = path.split('/').pop() ?? path
  return file
    .replace(/\.nam$/i, '')
    .replace(/[_]+/g, ' ')
    .trim()
}

// ---- Library helpers ----

export function libraryKey(source: string, id: string): string {
  return `${source}-${id}`.replace(/[^a-zA-Z0-9_.-]/g, '_').slice(0, 120) + '.nam'
}

export function entrySubtitle(e: LibraryEntry): string {
  return [e.creator, e.license, e.source === 'tone3000' ? 'TONE3000' : e.source]
    .filter(Boolean)
    .join(' · ')
}
