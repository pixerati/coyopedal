// Backup, firmware updates and restore, over the pedal's USB-C port.
// None of it needs the BOOT button: esptool resets the ESP32-S3 into its
// ROM bootloader through the USB Serial/JTAG controller.

import { useState } from 'react'
import { usePedal } from '../pedal/store'
import { desktop } from '../lib/desktop'
import { backupFlash, flashFirmware, restoreFlash } from '../flash/esp'
import type { AppImage } from '../flash/image'
import { imageProblems, parseAppImage } from '../flash/image'
import { NotConnected } from './Rig'

const stamp = () => new Date().toISOString().slice(0, 16).replace(/[:T]/g, '-')

export function Firmware() {
  const { hello, kind, client, withPortReleased, presets, setlist } = usePedal()
  const [log, setLog] = useState<string[]>([])
  const [progress, setProgress] = useState<{ f: number; label: string } | null>(null)
  const [pending, setPending] = useState<{
    name: string
    data: Uint8Array
    image: AppImage
    problems: string[]
  } | null>(null)
  const [working, setWorking] = useState(false)
  const [error, setError] = useState('')
  const [telemetry, setTelemetry] = useState(false)

  if (!hello) return <NotConnected />
  const simulated = kind === 'simulated'
  const add = (line: string) => setLog((l) => [...l.slice(-300), line])
  const onProgress = (f: number, label: string) => setProgress({ f, label })

  const job = async (fn: () => Promise<void>) => {
    setError('')
    setWorking(true)
    setLog([])
    try {
      await fn()
    } catch (e) {
      setError((e as Error).message)
      add('Error: ' + (e as Error).message)
    } finally {
      setWorking(false)
      setProgress(null)
    }
  }

  const backup = () =>
    job(async () => {
      // The readable copies first, while the link is up; then the whole flash.
      const files: { name: string; data: Uint8Array }[] = []
      const base = `coyopedal-backup-${stamp()}`
      if (client) {
        add('Saving presets and setlist as readable files…')
        files.push({
          name: `${base}-presets.json`,
          data: new TextEncoder().encode(await client.presetsDocument()),
        })
        files.push({
          name: `${base}-setlist.json`,
          data: new TextEncoder().encode(
            JSON.stringify(setlist ?? (await client.setlist()), null, 2),
          ),
        })
      }
      if (simulated) {
        add('The demo pedal has no flash to read; saved its presets and setlist only.')
      } else {
        const { image } = await withPortReleased((port) => backupFlash(port, add, onProgress))
        files.push({ name: `${base}-flash.bin`, data: image })
      }
      const where = await desktop.files.saveMany(files)
      if (where) add(`Saved ${files.length} files to ${where}.`)
    })

  const pickFirmware = async () => {
    setError('')
    const [f] = await desktop.files.open([{ name: 'Firmware', extensions: ['bin'] }])
    if (!f) return
    try {
      const image = parseAppImage(f.data)
      setPending({ name: f.name, data: f.data, image, problems: imageProblems(image) })
    } catch (e) {
      setPending(null)
      setError(`${f.name} is not a firmware image: ${(e as Error).message}`)
    }
  }

  const install = () =>
    job(async () => {
      if (!pending) return
      add(`Installing ${pending.name}. Presets, captures and the setlist stay as they are.`)
      const { slot } = await withPortReleased((port) =>
        flashFirmware(port, pending.data, add, onProgress),
      )
      add(`Installed into ${slot}. The pedal is restarting into it.`)
      setPending(null)
    })

  const restore = () =>
    job(async () => {
      const [f] = await desktop.files.open([{ name: 'Full backup', extensions: ['bin'] }])
      if (!f) return
      if (
        !confirm(
          `Write ${f.name} over the whole pedal? Everything on it now (firmware, presets, captures, setlist) is replaced by the backup.`,
        )
      )
        return
      await withPortReleased((port) => restoreFlash(port, f.data, add, onProgress))
      add('Restored. The pedal is restarting.')
    })

  return (
    <div className="page firmware">
      <header className="page-head">
        <div>
          <h1>Firmware and backup</h1>
          <p>
            {hello.project} {hello.version} · built {hello.built} · {hello.device} ·{' '}
            {hello.mode === 'audio' ? 'playing' : 'maintenance mode'}
          </p>
        </div>
      </header>
      <p className="muted">
        Everything here works over the USB-C cable with the pedal closed up: no BOOT button needed.
        Keep the cable in until it says done.
      </p>
      {simulated && (
        <p className="warn">
          You are on the demo pedal. Backup saves its presets and setlist; flashing needs the real
          pedal.
        </p>
      )}

      <div className="cards">
        <section className="card">
          <h2>Back up</h2>
          <p>
            Saves the whole 16 MB flash (firmware, presets, captures, setlist and settings) as one
            .bin you can restore, plus your presets ({presets?.presets.length ?? 0}) and setlist as
            readable files. Takes about two minutes.
          </p>
          <button className="primary" disabled={working} onClick={backup}>
            Back up the pedal…
          </button>
        </section>

        <section className="card">
          <h2>Update firmware</h2>
          <p>
            Installs a new firmware .bin (the app image, such as pedalboard.bin) into the pedal's
            spare slot. The running firmware stays as a fallback: if the new one does not start, the
            pedal goes back to it by itself.
          </p>
          <button disabled={working || simulated} onClick={pickFirmware}>
            Choose firmware…
          </button>
          {pending && (
            <div className="image-info">
              <b>{pending.name}</b>
              <small>
                {pending.image.project} {pending.image.version} · built {pending.image.date}{' '}
                {pending.image.time} · ESP-IDF {pending.image.idf} ·{' '}
                {(pending.data.length / 1048576).toFixed(2)} MB
              </small>
              {pending.problems.map((p) => (
                <p key={p} className="error">
                  {p}
                </p>
              ))}
              <div className="row">
                <button
                  className="primary"
                  disabled={working || pending.problems.length > 0}
                  onClick={install}
                >
                  Install
                </button>
                <button onClick={() => setPending(null)}>Cancel</button>
              </div>
            </div>
          )}
        </section>

        <section className="card">
          <h2>Restore a backup</h2>
          <p>
            Writes a full .bin backup from this editor back over the whole pedal, including the
            bootloader. Use it to undo everything.
          </p>
          <button className="danger" disabled={working || simulated} onClick={restore}>
            Restore…
          </button>
        </section>

        <section className="card">
          <h2>Diagnostics</h2>
          <label className="check">
            <input
              type="checkbox"
              checked={telemetry}
              disabled={!client || hello.mode !== 'audio'}
              onChange={async (e) => {
                setTelemetry(e.target.checked)
                await client?.telemetry(e.target.checked).catch(() => {})
              }}
            />
            Measure DSP load (shown under the rig)
          </label>
          <p className="muted small">
            Measuring costs a little CPU itself; switch it off when you are done.
          </p>
        </section>
      </div>

      {progress && (
        <div className="progress labelled">
          <div style={{ width: `${progress.f * 100}%` }} />
          <span>{progress.label}</span>
        </div>
      )}
      {error && <p className="error">{error}</p>}
      {log.length > 0 && <pre className="log">{log.join('\n')}</pre>}
    </div>
  )
}
