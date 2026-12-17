// Connection and live state for the whole app.

import { createContext, useCallback, useContext, useEffect, useMemo, useRef, useState } from 'react'
import type { ReactNode } from 'react'
import { PedalClient } from './client'
import type { Hello, ModelList, PedalState, PresetList, Setlist } from './protocol'
import { SerialTransport, findPedalPort, requestPedalPort } from './serial'
import { SimTransport } from './sim'
import { desktop } from '../lib/desktop'

export type Status = 'disconnected' | 'connecting' | 'connected' | 'restarting'

interface PedalContext {
  status: Status
  kind: 'serial' | 'simulated' | null
  client: PedalClient | null
  port: SerialPort | null
  hello: Hello | null
  state: PedalState | null
  presets: PresetList | null
  models: ModelList | null
  setlist: Setlist | null
  error: string
  busy: string
  connect(kind: 'serial' | 'simulated'): Promise<void>
  disconnect(): Promise<void>
  /** Releases the port for esptool, then reconnects afterwards. */
  withPortReleased<T>(fn: (port: SerialPort) => Promise<T>): Promise<T>
  switchMode(mode: 'audio' | 'maintenance'): Promise<void>
  refresh(): Promise<void>
  run<T>(label: string, fn: (c: PedalClient) => Promise<T>): Promise<T | undefined>
  setState(s: PedalState): void
  setPresets(p: PresetList): void
  setSetlist(s: Setlist): void
  setError(e: string): void
}

const Ctx = createContext<PedalContext | null>(null)

export function usePedal(): PedalContext {
  const c = useContext(Ctx)
  if (!c) throw new Error('usePedal outside PedalProvider')
  return c
}

const sleep = (ms: number) => new Promise((r) => setTimeout(r, ms))

export function PedalProvider({ children }: { children: ReactNode }) {
  const [status, setStatus] = useState<Status>('disconnected')
  const [client, setClient] = useState<PedalClient | null>(null)
  const [port, setPort] = useState<SerialPort | null>(null)
  const [hello, setHello] = useState<Hello | null>(null)
  const [state, setState] = useState<PedalState | null>(null)
  const [presets, setPresets] = useState<PresetList | null>(null)
  const [models, setModels] = useState<ModelList | null>(null)
  const [setlist, setSetlist] = useState<Setlist | null>(null)
  const [error, setError] = useState('')
  const [busy, setBusy] = useState('')
  const kindRef = useRef<'serial' | 'simulated' | null>(null)
  const expectingRestart = useRef(false)
  const released = useRef(false)

  const attach = useCallback(async (kind: 'serial' | 'simulated', serial?: SerialPort | null) => {
    setStatus('connecting')
    setError('')
    let transport
    if (kind === 'simulated') transport = new SimTransport()
    else {
      const p = serial ?? (await findPedalPort()) ?? (await requestPedalPort())
      if (!p) {
        setStatus('disconnected')
        setError('No pedal found. Plug it in with a USB-C data cable.')
        return
      }
      setPort(p)
      transport = await SerialTransport.open(p)
    }
    const c = new PedalClient(transport)
    kindRef.current = kind
    try {
      // The first HELLO can race the pedal's boot; try a few times.
      let h: Hello | null = null
      for (let i = 0; i < 6 && !h; i++) {
        try {
          h = await c.hello()
        } catch (e) {
          if (i === 5) throw e
          await sleep(700)
        }
      }
      setHello(h)
      setClient(c)
      setStatus('connected')
      transport.onClose(() => {
        setClient(null)
        if (expectingRestart.current || released.current) {
          setStatus('restarting')
          return
        }
        setStatus('disconnected')
        setState(null)
        setError(kind === 'serial' ? 'The pedal disconnected.' : '')
      })
      const [m, p, s] = await Promise.all([c.models(), c.presets(), c.setlist()])
      setModels(m)
      setPresets(p)
      setSetlist(s)
      if (h!.mode === 'audio') setState(await c.state())
      else setState(null)
    } catch (e) {
      setStatus('disconnected')
      setError(
        `The pedal did not answer: ${(e as Error).message}. Is it running firmware with the USB link?`,
      )
      await transport.close()
    }
  }, [])

  const connect = useCallback((kind: 'serial' | 'simulated') => attach(kind), [attach])

  const disconnect = useCallback(async () => {
    expectingRestart.current = false
    await client?.close()
    setClient(null)
    setStatus('disconnected')
    setHello(null)
    setState(null)
    kindRef.current = null
  }, [client])

  // Wait for the pedal to come back after a restart (mode switch, flash).
  const reattach = useCallback(
    async (timeoutMs = 25000) => {
      const kind = kindRef.current ?? 'serial'
      const until = Date.now() + timeoutMs
      await sleep(kind === 'serial' ? 1500 : 200)
      while (Date.now() < until) {
        const p = kind === 'serial' ? await findPedalPort() : null
        if (kind === 'simulated' || p) {
          try {
            await attach(kind, p)
            return
          } catch {
            /* still booting */
          }
        }
        await sleep(800)
      }
      setStatus('disconnected')
      setError('The pedal did not come back after restarting. Unplug it and plug it in again.')
    },
    [attach],
  )

  const switchMode = useCallback(
    async (mode: 'audio' | 'maintenance') => {
      if (!client || hello?.mode === mode) return
      expectingRestart.current = true
      setBusy(
        mode === 'maintenance'
          ? 'Restarting the pedal in maintenance mode…'
          : 'Restarting the pedal to play…',
      )
      try {
        await client.mode(mode)
        setStatus('restarting')
        await reattach()
      } finally {
        expectingRestart.current = false
        setBusy('')
      }
    },
    [client, hello, reattach],
  )

  const withPortReleased = useCallback(
    async <T,>(fn: (port: SerialPort) => Promise<T>) => {
      let p = port
      if (!p) p = (await findPedalPort()) ?? (await requestPedalPort())
      if (!p) throw new Error('No pedal found. Plug it in with a USB-C data cable.')
      released.current = true
      try {
        if (client) await client.close()
        setClient(null)
        setStatus('restarting')
        return await fn(p)
      } finally {
        released.current = false
        kindRef.current = 'serial'
        void reattach(40000)
      }
    },
    [port, client, reattach],
  )

  const refresh = useCallback(async () => {
    if (!client) return
    const [m, p, s] = await Promise.all([client.models(), client.presets(), client.setlist()])
    setModels(m)
    setPresets(p)
    setSetlist(s)
    if (hello?.mode === 'audio') setState(await client.state())
  }, [client, hello])

  const run = useCallback(
    async <T,>(label: string, fn: (c: PedalClient) => Promise<T>) => {
      if (!client) {
        setError('Connect the pedal first.')
        return undefined
      }
      setBusy(label)
      setError('')
      try {
        return await fn(client)
      } catch (e) {
        setError((e as Error).message)
        return undefined
      } finally {
        setBusy('')
      }
    },
    [client],
  )

  // Poll the live state while playing; refetch lists when the revision moves.
  const lastRev = useRef(-1)
  useEffect(() => {
    if (!client || hello?.mode !== 'audio') return
    let stop = false
    const tick = async () => {
      while (!stop && !client.closed) {
        try {
          const s = await client.state()
          if (stop) break
          setState(s)
          if (s.rev !== lastRev.current) {
            lastRev.current = s.rev
            setPresets(await client.presets())
          }
        } catch {
          /* a slow reply; try again */
        }
        await sleep(document.hidden ? 1500 : 300)
      }
    }
    void tick()
    return () => {
      stop = true
    }
  }, [client, hello])

  // Plug-in detection (Electron tells us when a serial port appears).
  useEffect(() => {
    desktop.onSerialChanged(async () => {
      if (status === 'disconnected' && kindRef.current !== 'simulated') {
        const p = await findPedalPort()
        if (p) void attach('serial', p)
      }
    })
  }, [status, attach])

  const value = useMemo<PedalContext>(
    () => ({
      status,
      kind: client?.transport.kind ?? null,
      client,
      port,
      hello,
      state,
      presets,
      models,
      setlist,
      error,
      busy,
      connect,
      disconnect,
      withPortReleased,
      switchMode,
      refresh,
      run,
      setState,
      setPresets,
      setSetlist,
      setError,
    }),
    [
      status,
      client,
      port,
      hello,
      state,
      presets,
      models,
      setlist,
      error,
      busy,
      connect,
      disconnect,
      withPortReleased,
      switchMode,
      refresh,
      run,
    ],
  )
  return <Ctx.Provider value={value}>{children}</Ctx.Provider>
}
