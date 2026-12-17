// The preload bridge (electron/preload.cjs), with browser fallbacks so the
// renderer also runs in a plain browser (vite dev, tests) on the demo pedal.

export interface FileResult {
  name: string
  path?: string
  data: Uint8Array
}
export interface Settings {
  tone3000ClientId?: string
  tone3000Redirect?: string
  signedIn?: boolean
  githubSources?: string[]
  inputDeviceId?: string
  inputChannel?: number
}
export interface LibraryIndex {
  entries: LibraryEntry[]
  sources: unknown[]
}
export interface LibraryEntry {
  key: string
  title: string
  model: string
  source: 'tone3000' | 'github' | 'folder' | 'file'
  creator?: string
  license?: string
  url?: string
  gear?: string
  makes?: string[]
  tags?: string[]
  path?: string
  added: number
  pedalOk?: boolean
  error?: string
}

interface Bridge {
  isElectron: boolean
  platform: string
  settings: { get(): Promise<Settings>; set(p: Partial<Settings>): Promise<boolean> }
  files: {
    save(
      name: string,
      data: Uint8Array,
      filters?: { name: string; extensions: string[] }[],
    ): Promise<string | null>
    saveMany(files: { name: string; data: Uint8Array }[]): Promise<string | null>
    open(filters?: { name: string; extensions: string[] }[], multi?: boolean): Promise<FileResult[]>
    scanFolder(): Promise<{
      root: string
      files: { path: string; rel: string; size: number }[]
    } | null>
    read(path: string): Promise<Uint8Array>
  }
  library: {
    index(): Promise<LibraryIndex>
    saveIndex(i: LibraryIndex): Promise<void>
    put(key: string, data: Uint8Array): Promise<string>
    get(key: string): Promise<Uint8Array | null>
    remove(key: string): Promise<boolean>
  }
  net: {
    fetch(
      url: string,
      opts?: { auth?: 'tone3000'; binary?: boolean },
    ): Promise<{ status: number; body?: string; data?: Uint8Array }>
  }
  tone3000: { signIn(): Promise<boolean>; signOut(): Promise<boolean> }
  openExternal(url: string): Promise<void>
  onSerialChanged(fn: () => void): void
}

declare global {
  interface Window {
    desktop?: Bridge
  }
}

const memory = new Map<string, Uint8Array>()
let memoryIndex: LibraryIndex = { entries: [], sources: [] }
let memorySettings: Settings = {}

function pick(filters?: { extensions: string[] }[], multi = false): Promise<FileResult[]> {
  return new Promise((resolve) => {
    const input = document.createElement('input')
    input.type = 'file'
    input.multiple = multi
    if (filters) input.accept = filters.flatMap((f) => f.extensions.map((e) => '.' + e)).join(',')
    input.onchange = async () => {
      const files = Array.from(input.files ?? [])
      resolve(
        await Promise.all(
          files.map(async (f) => ({ name: f.name, data: new Uint8Array(await f.arrayBuffer()) })),
        ),
      )
    }
    input.click()
  })
}

function download(name: string, data: Uint8Array) {
  const url = URL.createObjectURL(new Blob([data as BlobPart]))
  const a = document.createElement('a')
  a.href = url
  a.download = name
  a.click()
  setTimeout(() => URL.revokeObjectURL(url), 1000)
}

const browser: Bridge = {
  isElectron: false,
  platform: 'browser',
  settings: {
    get: async () => memorySettings,
    set: async (p) => {
      memorySettings = { ...memorySettings, ...p }
      return true
    },
  },
  files: {
    save: async (name, data) => (download(name, data), name),
    saveMany: async (files) => (files.forEach((f) => download(f.name, f.data)), 'Downloads'),
    open: (filters, multi) => pick(filters, multi),
    scanFolder: async () => null,
    read: async () => new Uint8Array(),
  },
  library: {
    index: async () => memoryIndex,
    saveIndex: async (i) => void (memoryIndex = i),
    put: async (k, d) => (memory.set(k, d), k),
    get: async (k) => memory.get(k) ?? null,
    remove: async (k) => memory.delete(k),
  },
  net: {
    fetch: async (url, opts) => {
      if (opts?.auth) return { status: 401, body: 'TONE3000 needs the desktop app.' }
      const r = await fetch(url)
      return opts?.binary
        ? { status: r.status, data: new Uint8Array(await r.arrayBuffer()) }
        : { status: r.status, body: await r.text() }
    },
  },
  tone3000: {
    signIn: async () => {
      throw new Error('TONE3000 sign-in needs the desktop app.')
    },
    signOut: async () => true,
  },
  openExternal: async (url) => void window.open(url, '_blank'),
  onSerialChanged: () => {},
}

export const desktop: Bridge =
  typeof window !== 'undefined' && window.desktop ? window.desktop : browser
