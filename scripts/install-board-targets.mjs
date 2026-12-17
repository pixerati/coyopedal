#!/usr/bin/env node
// Installs the board targets this repository carries under boards/ into the
// installed @geastack/targets package, and registers them in its targets.json,
// so `gea build --target <id>` and `gea setup` can find them.
//
// A board target here is a full ESP-IDF project directory in the layout
// @geastack/targets uses. Its sources include shared drivers from sibling
// target directories by relative path (../../esp32-s3-.../main/display.cpp), so
// it has to live next to them rather than in this repository. npm runs this
// after every install; run it by hand after deleting node_modules/@geastack.
import { cpSync, existsSync, readFileSync, readdirSync, rmSync, writeFileSync } from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const boardsDir = path.join(root, 'boards')
const targetsPackage = path.join(root, 'node_modules', '@geastack', 'targets')
const catalogPath = path.join(targetsPackage, 'targets.json')

// targets.json entries for each board directory under boards/.
const entries = {
  'esp32-s3-touch-lcd-1.69': {
    adapter: 'esp32-idf',
    targetPath: 'targets/esp32-s3-touch-lcd-1.69',
    flashSize: '16MB',
    appPlatform: 'esp32',
    idfTarget: 'esp32s3',
    esptoolChip: 'esp32s3',
    ipcTaskStackSize: '4096',
  },
}

if (!existsSync(catalogPath)) {
  console.warn('install-board-targets: @geastack/targets is not installed; skipping')
  process.exit(0)
}

const catalog = JSON.parse(readFileSync(catalogPath, 'utf8'))
let changed = false
for (const id of readdirSync(boardsDir)) {
  const entry = entries[id]
  if (!entry) {
    console.warn(`install-board-targets: boards/${id} has no catalog entry; skipping`)
    continue
  }
  const destination = path.join(targetsPackage, entry.targetPath)
  rmSync(destination, { recursive: true, force: true })
  cpSync(path.join(boardsDir, id), destination, { recursive: true })
  if (JSON.stringify(catalog[id]) !== JSON.stringify(entry)) {
    catalog[id] = entry
    changed = true
  }
  console.log(`install-board-targets: ${id} -> ${path.relative(root, destination)}`)
}
if (changed) {
  writeFileSync(catalogPath, `${JSON.stringify(catalog, null, 2)}\n`)
}
