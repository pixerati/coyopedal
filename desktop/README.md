# CoyoPedal Editor

A desktop editor, flasher and tone finder for the CoyoPedal LCD 1.69 build.
It runs on macOS (made for a full-screen MacBook) and Windows, and talks to the
pedal over its USB-C cable.

- **Rig**: the whole signal chain as stompboxes, an amp head and a cab, with
  every knob. Drag a pedal or the amp to rewire the patch cables; pedals after
  the amp run in its effects loop. Reverb is stereo, so it stays last.
- **Presets**: recall, save, save as new, rename, reorder, delete, export and
  import.
- **Setlist**: songs in order, each with its preset. Drag to reorder, assign
  presets, save the current sound for a song, import and export CSV, then send
  it to the pedal.
- **Tone Finder**: search TONE3000 (live, with your own account), GitHub
  repositories of `.nam` files, folders on your computer and your own library.
  Audition captures through the pedal's own amp and effects code, with your
  guitar on the audio input or a DI recording, then send the one you like to
  the pedal.
- **Captures**: the captures on the pedal; add and delete your own.
- **Firmware**: back up the whole pedal (firmware, presets, captures, setlist,
  settings), install new firmware, restore a backup. No BOOT button needed; see
  [docs/USB_LINK.md](../docs/USB_LINK.md#flashing-without-the-boot-button).

The pedal needs firmware with the USB link (this branch's LCD 1.69 build).

## Install

Download the `CoyoPedal-Editor-mac` artifact from the latest **Desktop editor**
workflow run on GitHub Actions and open the `.dmg`. The app is not signed, so
the first time, right-click it in Applications and choose **Open**.

## Build it yourself

Node 22 and, for the audition engine, the
[Emscripten SDK](https://emscripten.org/docs/getting_started/downloads.html)
(4.0.x):

```bash
cd desktop
npm ci
npm run build:engine # public/audition.wasm, from the pedal's DSP sources
npm run start        # build the page and open the app
npm run dist:mac     # release/CoyoPedal Editor-<version>-<arch>.dmg
npm run dist:win     # release/*.exe
```

`npm run dev` serves the page alone at http://localhost:5173 in Chrome, where
the demo pedal and auditioning work (TONE3000 and folder indexing need the app).

`npm test` runs the unit tests: flashing safety (OTA selector, image checks),
the routing word and the client against the demo pedal.

## TONE3000

TONE3000's API terms allow searching and downloading on a user's request, but
not copying or caching its catalog. So the editor searches it live with your
own account, stores only the captures you keep (with their creator, license
and link), and credits "Powered by TONE3000". To use it, create a free
account, make a publishable API key with the redirect address
`coyopedal-editor://tone3000`, paste the key in **Settings** and sign in.

The pedal runs only A2 captures, so searches ask TONE3000 for A2 only. Most
captures on GitHub are older A1 captures, which the pedal can't run; the editor
says so when you try one.

## How it fits together

- `electron/`: the main process (window, serial port permission, files,
  library folder, TONE3000 sign-in and network requests) and the preload
  bridge.
- `src/pedal/`: the USB link client (Web Serial), the demo pedal and the app
  state.
- `src/flash/`: esptool-js flashing and backup, and the pure checks behind it.
- `src/audio/`, `public/audition-worklet.js`, `public/prepare-worker.js`,
  `engine/`: the audition player. `engine/audition.cpp` wraps the firmware's
  own `processor.cpp`, `effects.cpp` and NAM A2 engine, compiled to
  WebAssembly.
- `src/tones/`: TONE3000 and GitHub sources.
