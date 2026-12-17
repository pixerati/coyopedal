# USB link (desktop editor protocol)

The LCD 1.69 build (`COYOPEDAL_USB_LINK=1`) answers a small line protocol on
the ESP32-S3's USB Serial/JTAG port, the same USB-C port that flashes the
board. The desktop editor in [`desktop/`](../desktop/README.md) is its client.
Source: `src/native/services/usb_link.cpp`.

## Framing

```
host:   ~<id> <VERB> [args...]\n
pedal:  ~<id> ok [json]\n          or          ~<id> err <message>\n
```

- Every line meant for the host starts with `~`. A host ignores everything
  else (boot ROM text, stray logs).
- After a `HELLO`, the pedal holds back its log output until the host has been
  silent for 5 seconds, so a log line can't split a reply.
- One request at a time. Lines are at most 8 KB.
- Names (presets, songs, captures) are percent-encoded in arguments, so a
  space is `%20`.
- The baud rate is ignored (USB). The host must not toggle DTR/RTS when it
  opens the port: on the USB Serial/JTAG port those lines reset the chip. That
  reset is exactly how esptool enters the bootloader without the BOOT button.

## Verbs

| Verb                                 | Arguments                           | Reply                                                                                                                                                                                                            |
| ------------------------------------ | ----------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `HELLO`                              |                                     | `{protocol, device, project, version, built, image, mode, blocks[], setlistMax, presetMax}`. `blocks` lists each effect's parameters (label, unit, min, max, step, neutral).                                     |
| `BYE`, `PING`                        |                                     | `ok`                                                                                                                                                                                                             |
| `STATE`                              |                                     | Live state: `rev`, `engaged`, `tuner`, `preset`, `edited`, `model`, `amp{on,present,gains[6],presence}`, `blocks[{present,on,params[]}]`, `route`, `chain`, `cabinet`, `song`, `meters`, `dsp`. Audio mode only. |
| `MODELS`                             |                                     | `{active, models[{id,name,user,cab}], userSlots, userModels[{id,name,slot}]}`                                                                                                                                    |
| `PRESETS`                            |                                     | `{active, edited, presets[{name,profile}]}`                                                                                                                                                                      |
| `PRESETS_DOC`                        |                                     | The whole preset document (JSON v3), base64                                                                                                                                                                      |
| `SETLIST`                            |                                     | `{on, max, songs[{song,preset}]}`                                                                                                                                                                                |
| `SET`                                | block param value                   | Sets one parameter (block 6 is the amp: 0 to 5 are its gains, 6 is presence)                                                                                                                                     |
| `ENABLE`                             | block 0/1                           | Switches a block (or the amp, block 6) on or off                                                                                                                                                                 |
| `ROUTE`                              | word                                | Reorders the chain (see below)                                                                                                                                                                                   |
| `ENGAGE`, `TUNER`                    | 0/1                                 |                                                                                                                                                                                                                  |
| `CAB`                                | 0/1 level                           | Cabinet IR on/off and level                                                                                                                                                                                      |
| `MODEL`                              | index                               | Loads a capture                                                                                                                                                                                                  |
| `LOAD`                               | index                               | Recalls a preset                                                                                                                                                                                                 |
| `SAVE`                               |                                     | Saves over the active preset; replies with `PRESETS`                                                                                                                                                             |
| `SAVEAS`, `RENAME`, `DELETE`, `MOVE` | name / index name / index / from to | Reply with `PRESETS`                                                                                                                                                                                             |
| `SONG`                               | index                               | Goes to a setlist song (recalls its preset)                                                                                                                                                                      |
| `UPLOAD`                             | kind bytes [id name]                | Starts an upload. Kinds: `presets` (JSON document, replaces all), `setlist` (text: first line `1`/`0` for on/off, then `song<TAB>preset` per line), `model` (an original `.nam` file; maintenance mode only)     |
| `CHUNK`                              | base64                              | Next part of the upload                                                                                                                                                                                          |
| `COMMIT`                             |                                     | Stores it. A model is parsed and prepared on the pedal, which can take a minute.                                                                                                                                 |
| `DELMODEL`                           | id                                  | Deletes a user capture (maintenance mode)                                                                                                                                                                        |
| `TELEMETRY`                          | 0/1                                 | DSP cycle counts in `STATE.dsp`                                                                                                                                                                                  |
| `MODE`                               | audio/maintenance                   | Replies, then restarts into that mode                                                                                                                                                                            |
| `REBOOT`                             |                                     | Replies, then restarts                                                                                                                                                                                           |

## Routing word

Five routable blocks (gate 0, compressor 1, overdrive 2, modulation 4, delay 5) in run order, three bits each at bits `3*i`, and at bits 15 to 17 how many
of them run before the amp. Reverb is stereo and always last. `0` or any
invalid word means the default, which is how every preset stored before
routing existed plays:

```
gate -> compressor -> modulation -> overdrive -> [amp] -> delay -> reverb
```

Presets store the route (preset store version 5; a version 4 store migrates on
first boot). The preset JSON carries it as an optional `"chain"` array, for
example `["gate", "amp", "overdrive", "compressor", "modulation", "delay"]`,
written only when it differs from the default.

Moving blocks changes which DSP core runs them (blocks before the amp run with
the first half of the amp on core A; blocks after it run on the output side).
That has not been measured on the hardware yet: watch `STATE.dsp` with
`TELEMETRY 1` after rewiring.

## Flashing without the BOOT button

The editor never needs the BOOT button:

1. esptool-js resets the ESP32-S3 into its ROM bootloader over USB
   Serial/JTAG (`default_reset`).
2. The new app image goes into the OTA slot that is **not** running. The
   bootloader, partition table, presets, captures and setlist are not touched.
3. Only after the image is written and verified does the editor write a new
   OTA selector (state `NEW`) pointing at it.
4. Rollback is on (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`). The new firmware
   marks itself valid once audio is running; if it crashes or resets first,
   the bootloader goes back to the old slot.
5. The editor refuses images built for another chip, or without the marker
   `COYOPEDAL-IMAGE board=esp32-s3-touch-lcd-1.69 usb-link=1`, because a build
   that did not bring the USB port back would need the button.

The ROM bootloader itself is in mask ROM and can't be broken by a flash, so
even a firmware that crashes at boot can be reflashed over USB, as long as it
does not take the USB port over for something else.
