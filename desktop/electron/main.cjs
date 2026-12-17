// Electron main process: the window, USB serial access for the pedal, file
// dialogs, settings, the local tone library on disk, and the network calls
// the tone finder makes (TONE3000 and GitHub), kept here so tokens never sit
// in page storage and CORS does not apply.

const { app, BrowserWindow, ipcMain, dialog, session, safeStorage, shell } = require('electron')
const path = require('node:path')
const fs = require('node:fs/promises')
const crypto = require('node:crypto')

const ESPRESSIF_VID = '303a'
const ALLOWED_HOSTS = new Set([
  'www.tone3000.com',
  'tone3000.com',
  'api.tone3000.com',
  'api.github.com',
  'raw.githubusercontent.com',
  'codeload.github.com',
])

let win
const userDir = () => app.getPath('userData')
const libraryDir = () => path.join(userDir(), 'library')

function createWindow() {
  win = new BrowserWindow({
    width: 1480,
    height: 920,
    minWidth: 1100,
    minHeight: 720,
    backgroundColor: '#17130f',
    titleBarStyle: process.platform === 'darwin' ? 'hiddenInset' : 'default',
    webPreferences: {
      preload: path.join(__dirname, 'preload.cjs'),
      contextIsolation: true,
      sandbox: true,
    },
  })
  const dev = process.env.VITE_DEV_SERVER_URL
  if (dev) win.loadURL(dev)
  else win.loadFile(path.join(__dirname, '..', 'dist', 'index.html'))
  win.webContents.setWindowOpenHandler(({ url }) => {
    if (/^https:\/\//.test(url)) shell.openExternal(url)
    return { action: 'deny' }
  })
}

function grantSerial() {
  const ses = session.defaultSession
  // The pedal is the only serial device the editor wants: pick the Espressif
  // USB Serial/JTAG port without a chooser, or report none.
  ses.on('select-serial-port', (event, ports, _wc, callback) => {
    event.preventDefault()
    const pedal = ports.find((p) => (p.vendorId || '').toLowerCase() === ESPRESSIF_VID)
    callback(pedal ? pedal.portId : '')
  })
  ses.on('serial-port-added', () => win && win.webContents.send('serial:changed'))
  ses.on('serial-port-removed', () => win && win.webContents.send('serial:changed'))
  ses.setPermissionCheckHandler(
    (_wc, permission) => permission === 'serial' || permission === 'media',
  )
  ses.setDevicePermissionHandler((details) => details.deviceType === 'serial')
  ses.setPermissionRequestHandler((_wc, permission, callback) => callback(permission === 'media'))
}

// ---- Settings (secrets encrypted with the OS keychain via safeStorage) ----

const settingsPath = () => path.join(userDir(), 'settings.json')
async function readSettings() {
  try {
    return JSON.parse(await fs.readFile(settingsPath(), 'utf8'))
  } catch {
    return {}
  }
}
async function writeSettings(s) {
  await fs.mkdir(userDir(), { recursive: true })
  await fs.writeFile(settingsPath(), JSON.stringify(s, null, 2))
}
function seal(text) {
  if (!text) return ''
  return safeStorage.isEncryptionAvailable()
    ? 'enc:' + safeStorage.encryptString(text).toString('base64')
    : 'raw:' + text
}
function unseal(text) {
  if (!text) return ''
  if (text.startsWith('enc:'))
    return safeStorage.decryptString(Buffer.from(text.slice(4), 'base64'))
  return text.replace(/^raw:/, '')
}

ipcMain.handle('settings:get', async () => {
  const s = await readSettings()
  return { ...s, tone3000Tokens: undefined, signedIn: !!s.tone3000Tokens }
})
ipcMain.handle('settings:set', async (_e, patch) => {
  const s = await readSettings()
  const next = { ...s, ...patch }
  delete next.signedIn
  await writeSettings(next)
  return true
})

// ---- Files ----

ipcMain.handle('file:save', async (_e, { name, data, filters }) => {
  const r = await dialog.showSaveDialog(win, { defaultPath: name, filters })
  if (r.canceled || !r.filePath) return null
  await fs.writeFile(r.filePath, Buffer.from(data))
  return r.filePath
})
ipcMain.handle('file:saveMany', async (_e, { files }) => {
  const r = await dialog.showOpenDialog(win, {
    properties: ['openDirectory', 'createDirectory'],
    title: 'Choose a folder for the backup',
  })
  if (r.canceled || !r.filePaths[0]) return null
  for (const f of files) await fs.writeFile(path.join(r.filePaths[0], f.name), Buffer.from(f.data))
  return r.filePaths[0]
})
ipcMain.handle('file:open', async (_e, { filters, multi }) => {
  const r = await dialog.showOpenDialog(win, {
    filters,
    properties: multi ? ['openFile', 'multiSelections'] : ['openFile'],
  })
  if (r.canceled) return []
  return Promise.all(
    r.filePaths.map(async (p) => ({
      name: path.basename(p),
      path: p,
      data: new Uint8Array(await fs.readFile(p)),
    })),
  )
})
ipcMain.handle('folder:scan', async () => {
  const r = await dialog.showOpenDialog(win, {
    properties: ['openDirectory'],
    title: 'Choose a folder of .nam files',
  })
  if (r.canceled || !r.filePaths[0]) return null
  const root = r.filePaths[0]
  const found = []
  async function walk(dir, depth) {
    if (depth > 6 || found.length > 5000) return
    for (const entry of await fs.readdir(dir, { withFileTypes: true })) {
      const full = path.join(dir, entry.name)
      if (entry.isDirectory() && !entry.name.startsWith('.')) await walk(full, depth + 1)
      else if (entry.isFile() && entry.name.toLowerCase().endsWith('.nam')) {
        const st = await fs.stat(full)
        found.push({ path: full, rel: path.relative(root, full), size: st.size })
      }
    }
  }
  await walk(root, 0)
  return { root, files: found }
})
ipcMain.handle('file:read', async (_e, p) => new Uint8Array(await fs.readFile(p)))

// ---- Local library: models the player downloaded or imported, with their
// creator and license kept beside them (TONE3000's terms require that). ----

const indexPath = () => path.join(libraryDir(), 'index.json')
async function readIndex() {
  try {
    return JSON.parse(await fs.readFile(indexPath(), 'utf8'))
  } catch {
    return { entries: [], sources: [] }
  }
}
async function writeIndex(index) {
  await fs.mkdir(libraryDir(), { recursive: true })
  await fs.writeFile(indexPath(), JSON.stringify(index, null, 2))
}
ipcMain.handle('library:index', async () => readIndex())
ipcMain.handle('library:saveIndex', async (_e, index) => writeIndex(index))
ipcMain.handle('library:put', async (_e, { key, data }) => {
  const file = path.join(libraryDir(), 'models', key.replace(/[^a-zA-Z0-9_.-]/g, '_'))
  await fs.mkdir(path.dirname(file), { recursive: true })
  await fs.writeFile(file, Buffer.from(data))
  return file
})
ipcMain.handle('library:get', async (_e, key) => {
  try {
    return new Uint8Array(
      await fs.readFile(path.join(libraryDir(), 'models', key.replace(/[^a-zA-Z0-9_.-]/g, '_'))),
    )
  } catch {
    return null
  }
})
ipcMain.handle('library:remove', async (_e, key) => {
  await fs.rm(path.join(libraryDir(), 'models', key.replace(/[^a-zA-Z0-9_.-]/g, '_')), {
    force: true,
  })
  return true
})

// ---- Network ----

async function tone3000Token() {
  const s = await readSettings()
  if (!s.tone3000Tokens) return null
  let tokens = JSON.parse(unseal(s.tone3000Tokens))
  if (tokens.expires_at && Date.now() > tokens.expires_at - 60000 && tokens.refresh_token) {
    const r = await fetch('https://www.tone3000.com/api/v1/oauth/token', {
      method: 'POST',
      headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
      body: new URLSearchParams({
        grant_type: 'refresh_token',
        refresh_token: tokens.refresh_token,
        client_id: s.tone3000ClientId || '',
      }),
    })
    if (!r.ok) {
      await writeSettings({ ...s, tone3000Tokens: undefined })
      return null
    }
    tokens = await r.json()
    tokens.expires_at = Date.now() + (tokens.expires_in || 3600) * 1000
    await writeSettings({ ...s, tone3000Tokens: seal(JSON.stringify(tokens)) })
  }
  return tokens.access_token
}

ipcMain.handle('net:fetch', async (_e, { url, auth, binary }) => {
  const u = new URL(url)
  if (u.protocol !== 'https:' || !ALLOWED_HOSTS.has(u.hostname))
    throw new Error(`The editor does not fetch from ${u.hostname}.`)
  const headers = { 'User-Agent': 'CoyoPedal-Editor' }
  if (auth === 'tone3000') {
    const token = await tone3000Token()
    if (!token) return { status: 401, body: 'Sign in to TONE3000 first.' }
    headers.Authorization = `Bearer ${token}`
  }
  const r = await fetch(url, { headers, redirect: 'follow' })
  if (binary) return { status: r.status, data: new Uint8Array(await r.arrayBuffer()) }
  return { status: r.status, body: await r.text() }
})

// TONE3000 sign-in: OAuth 2.0 authorization code with PKCE, in a window of
// the editor's own. The redirect is caught before it loads, so the custom
// scheme never needs registering with the OS.
ipcMain.handle('tone3000:signIn', async () => {
  const s = await readSettings()
  const clientId = s.tone3000ClientId
  if (!clientId) throw new Error('Enter your TONE3000 publishable key in Settings first.')
  const redirect = s.tone3000Redirect || 'coyopedal-editor://tone3000'
  const verifier = crypto.randomBytes(48).toString('base64url')
  const challenge = crypto.createHash('sha256').update(verifier).digest('base64url')
  const state = crypto.randomBytes(16).toString('hex')
  const authUrl =
    'https://www.tone3000.com/api/v1/oauth/authorize?' +
    new URLSearchParams({
      client_id: clientId,
      redirect_uri: redirect,
      response_type: 'code',
      code_challenge: challenge,
      code_challenge_method: 'S256',
      state,
    })
  const code = await new Promise((resolve, reject) => {
    const auth = new BrowserWindow({
      width: 520,
      height: 760,
      parent: win,
      modal: true,
      webPreferences: { sandbox: true },
    })
    let done = false
    const check = (event, url) => {
      if (!url.startsWith(redirect)) return
      event.preventDefault()
      done = true
      const q = new URL(url).searchParams
      auth.close()
      if (q.get('state') !== state) reject(new Error('TONE3000 sign-in failed (state mismatch).'))
      else if (q.get('error')) reject(new Error(`TONE3000 sign-in: ${q.get('error')}`))
      else resolve(q.get('code'))
    }
    auth.webContents.on('will-redirect', check)
    auth.webContents.on('will-navigate', check)
    auth.on('closed', () => !done && reject(new Error('Sign-in window closed.')))
    auth.loadURL(authUrl)
  })
  const r = await fetch('https://www.tone3000.com/api/v1/oauth/token', {
    method: 'POST',
    headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
    body: new URLSearchParams({
      grant_type: 'authorization_code',
      code,
      code_verifier: verifier,
      redirect_uri: redirect,
      client_id: clientId,
    }),
  })
  if (!r.ok) throw new Error(`TONE3000 token exchange failed (${r.status}).`)
  const tokens = await r.json()
  tokens.expires_at = Date.now() + (tokens.expires_in || 3600) * 1000
  await writeSettings({ ...(await readSettings()), tone3000Tokens: seal(JSON.stringify(tokens)) })
  return true
})
ipcMain.handle('tone3000:signOut', async () => {
  const s = await readSettings()
  delete s.tone3000Tokens
  await writeSettings(s)
  return true
})
ipcMain.handle('open:external', async (_e, url) => {
  if (/^https:\/\//.test(url)) await shell.openExternal(url)
})

app.whenReady().then(() => {
  grantSerial()
  createWindow()
  app.on('activate', () => BrowserWindow.getAllWindows().length === 0 && createWindow())
})
app.on('window-all-closed', () => {
  if (process.platform !== 'darwin') app.quit()
})
