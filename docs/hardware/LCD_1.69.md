# Waveshare ESP32-S3-Touch-LCD-1.69 with an I2S ADC and DAC

This build runs CoyoPedal on the Waveshare
[ESP32-S3-Touch-LCD-1.69](https://github.com/waveshareteam/ESP32-S3-Touch-LCD-1.69)
(ESP32-S3R8, 16 MB flash, 8 MB PSRAM, 240 × 280 ST7789V2 touch LCD) with audio
over I2S instead of a USB audio interface:

- **Input:** an I2S ADC module (the EBTools "I2S ADC Audio Card", a WM8782S
  board with a 24.576 MHz oscillator, 3.5 mm input).
- **Output:** an I2S DAC module. Any PCM5102A board works; this is an extra
  part, because the ADC module only records and the LCD 1.69 has no codec.
- **Power:** a 1S LiPo on the board's BAT socket.

![Wiring diagram](lcd-1.69-wiring.svg)

## Wiring

All signals are 3.3 V logic. The board's free pins are on the 11-pin edge
header (`18 17 3 2 SCL SDA TX RX 3V3 G 5V`); everything else is taken by the
LCD, touch, IMU, RTC, buzzer and power latch.

| Signal            | ADC module | ESP32-S3 (header) | DAC (PCM5102A)              |
| ----------------- | ---------- | ----------------- | --------------------------- |
| Bit clock         | BICK (out) | GPIO17 (in)       | BCK (in)                    |
| Word clock        | LRCK (out) | GPIO18 (in)       | LCK (in)                    |
| ADC data          | DATA (out) | GPIO3 (in)        |                             |
| DAC data          |            | GPIO2 (out)       | DIN (in)                    |
| Master clock      | MCLK       | not connected     | SCK → GND                   |
| Ground            | GND, DGND  | G                 | GND                         |
| Supply            | VCC = 5 V  | 5V (USB only)     | VIN ← 3V3                   |
| DAC mute / config |            |                   | XSMT high, FLT/DEMP/FMT low |

Notes:

- **The ADC is the clock master.** It drives BCLK and LRCK; the ESP32 and the
  DAC both follow it, so input and output can never drift apart. Set the ADC
  module's jumpers to **master**, **I2S format**, **24-bit**, **96 kHz**.
- **96 kHz, not 48 kHz.** With its 24.576 MHz oscillator the WM8782 can only be
  a master at 96 or 192 kHz (LRCK = MCLK/256 or MCLK/128). The NAM engine runs
  at 48 kHz, so the firmware decimates the input 96 → 48 kHz and interpolates
  the output 48 → 96 kHz with a 47-tap half-band filter (flat to 18 kHz, −0.1 dB
  at 20 kHz, more than 75 dB rejection above 30 kHz). This adds about 0.5 ms of
  latency. If you use a master that runs at 48 kHz, set
  `COYOPEDAL_I2S_RATE_RATIO` to `1` (see below).
- **5 V rail.** The ADC module and the guitar preamp need 5 V. The header's 5V
  pin is USB VBUS and is live only while USB is plugged in, so a small 5 V boost
  module (Pololu U1V11F5 or similar) makes 5 V from the board's 3V3. Because 3V3
  comes from the battery through the board, the board's power key switches the
  whole rig off. Never connect the boost output to the 5V pin. Together the ADC
  and preamp draw roughly 40 mA at 5 V, about 70 mA from 3V3.
- **DAC jumpers.** Most PCM5102A boards have four solder jumpers on the back:
  H1L (FLT) = L, H2L (DEMP) = L, H3L (XSMT) = H, H4L (FMT) = L. Tie SCK to
  ground so the chip derives its clock from BCK.
- **Guitar preamp.** The ADC's input is line level (about 10 kΩ), which would
  load a passive guitar's pickups and dull them. The preamp in the diagram is a
  single-supply op-amp buffer (MCP6022, rail-to-rail, on the filtered 5 V rail
  with a 2.5 V bias). It presents 1 MΩ to the guitar and drives the ADC through
  a 10 µF coupling capacitor. Jumper J1 sets the gain: open is ×1 (start here),
  closed is ×2 (+6 dB) for weak single coils. If the ADC clips on hard playing,
  open J1. Its output goes to the ADC's 3.5 mm input on the tip, with ground on
  the sleeve. The DAC's line out (about 2 V rms) suits an amp's effects return,
  a line input or headphones.

| Part   | Value                  | Part   | Value                  |
| ------ | ---------------------- | ------ | ---------------------- |
| U1     | MCP6022 (DIP-8)        | C1     | 47 nF film             |
| R1     | 10 MΩ (input pulldown) | C2, C4 | 100 pF C0G             |
| R2     | 1 MΩ (input bias)      | C3     | 10 µF 16 V (bias)      |
| R3     | 1 kΩ                   | C5     | 10 µF 16 V (gain leg)  |
| R4, R5 | 100 kΩ (2.5 V bias)    | C6     | 10 µF 16 V (output)    |
| R6, R7 | 10 kΩ (gain)           | C7     | 100 µF 16 V (supply)   |
| R8     | 100 kΩ (output bleed)  | C8     | 100 nF (U1 decoupling) |
| R9     | 100 Ω                  | J1     | 2-pin header + jumper  |
| R10    | 47 Ω (supply filter)   | Jack   | 1/4" mono              |

U1's second half is unused: tie pin 5 to the bias node and pin 6 to pin 7.

To build it on perfboard, follow [preamp-perf-layout.png](preamp-perf-layout.png)
(component side on top, the mirrored solder side below) with the parts in
[preamp-bom.md](preamp-bom.md) (also as [CSV](preamp-bom.csv)). The hole
positions and wires live in `tools/preamp_perf_layout.py`.

## Battery

The board charges a 1S LiPo through its ETA6098 charger whenever USB is
connected, and its BAT socket is a 2-pin 1.25 mm connector with **+ on the
right-hand pin** (silkscreen `-` and `+` beside the socket). The smaller socket
labelled **RTC** is for a backup cell for the clock chip, not for the LiPo.

**Check the plug polarity with a meter before connecting.** "JST 1.25" plugs
are wired both ways by different vendors, and a reversed LiPo can destroy the
board. If red does not line up with `+`, swap the two crimp pins in the plug
housing (lift each latch tab with a needle) rather than forcing it.

On battery, the board stays on because the firmware drives SYS_EN (GPIO41) high
at boot. Hold **PWR** for two seconds to switch off.

The charge level shows on the Setup and Maintenance screens ("Battery 78%").
It is an estimate from the battery voltage on BAT_ADC (GPIO1, 3.3 V empty to
4.2 V full), so it sags under load and reads near 100% while USB is charging.
The charger's status pin is not wired to the ESP32, so charging is not shown.
For a true fuel gauge, a MAX17048 breakout on the I2C pins (SCL 10, SDA 11)
is the accurate upgrade.

## Controls

The 1.69 has BOOT, PWR and RESET buttons and the touchscreen. **BOOT** is the
footswitch, as on every CoyoPedal board: tap to engage or bypass, hold 1.5 s for
maintenance mode. The UI runs in landscape (280 × 240).

There is no SD card slot, so captures come from the factory set, or are
uploaded over Wi-Fi in maintenance mode.

## Knobs and stomp switch

Two plain rotary encoder boards (CLK, DT, SW, +, GND; KY-040 style) and a
momentary stomp switch connect through one PCF8574 I/O expander module on the
shared I2C bus. The board has only two spare pins after audio, so the expander
is what makes room for the seven signals.

| PCF8574 pin | Connects to                                |
| ----------- | ------------------------------------------ |
| VCC, GND    | 3V3, G on the edge header                  |
| SCL, SDA    | SCL (GPIO10), SDA (GPIO11)                 |
| INT         | RX (GPIO44)                                |
| P0, P1, P2  | left encoder CLK, DT, SW                   |
| P3, P4, P5  | right encoder CLK, DT, SW                  |
| P6          | stomp switch (other leg to GND)            |
| A0, A1, A2  | all low (address 0x20; a PCF8574A is 0x38) |

Power the encoder boards' `+` from 3V3 too. If a knob turns the wrong way,
swap its CLK and DT wires. Two Adafruit 4991 I2C encoder boards also work:
build with `COYOPEDAL_ENCODER_PCF8574=0`.

## Playing live

With knobs fitted, the screen is cut into three large zones, because the glass
is only about 33 mm across:

- **Top band**: with a setlist on, the song number ("3 / 12"), the song and
  its preset; otherwise the preset and its amp. An amber dot means unsaved
  edits. **BYPASS** in red when the pedal is bypassed. Tap it for the song
  list (or the preset list).
- **Two halves**: the parameter each knob turns and its value. On an effect
  page each half is a button: tap it to switch that effect on or off. Amp
  pages are not buttons, so a stray tap can't bypass the amp.
- **Status line**: the page ("Delay 1/2"), the stomp switch's job and the
  battery. Tap it for the page picker. Messages ("Saved", "Loading amp...")
  show here too.

| Control      | Turn            | Click                      | Hold                                                 |
| ------------ | --------------- | -------------------------- | ---------------------------------------------------- |
| Left knob    | left parameter  | page picker                | 0.6 s: back to Amp 1                                 |
| Right knob   | right parameter | next song (or next preset) | 1 s: save the preset (a bar fills; let go to cancel) |
| Stomp switch |                 | its job (below)            | 1 s: tuner; any press closes it                      |
| Both knobs   |                 |                            | 5 s: restart                                         |

A fast spin takes bigger steps. In the page picker and the lists either knob
scrolls, a left click picks and a right click closes; you can also tap a row.
The picker closes by itself after 4 s.

Pages (the picker's last row is Setup):

| Page     | Left knob | Right knob |
| -------- | --------- | ---------- |
| Amp 1    | Gain      | Volume     |
| Amp 2    | Treble    | Bass       |
| Amp 3    | Mid       | Presence   |
| Amp 4    | Model     | Input      |
| Drive 1  | Drive     | Tone       |
| Drive 2  | Level     |            |
| Delay 1  | Time      | Feedback   |
| Delay 2  | Mix       |            |
| Reverb 1 | Mix       | Decay      |
| Reverb 2 | Damping   | Predelay   |
| Chorus 1 | Rate      | Depth      |
| Chorus 2 | Delay     | Mix        |
| Comp 1   | Threshold | Ratio      |
| Comp 2   | Attack    | Release    |
| Comp 3   | Makeup    |            |
| Gate     | Threshold | Release    |

On Amp 4 the left knob scrolls through the amp captures; the one you stop on
loads after the knob rests for 1 s. Presence is a broad band around 4.8 kHz
after the tone stack. NAM captures have no controls of their own, so this,
like bass, mid and treble, is CoyoPedal's EQ around the model. Presets keep it.

**Setup** has four rows: the stomp switch's job (tap to step through: next
song, bypass all, drive, delay, chorus, reverb, or boost, which adds +6 dB gain
and +3 dB volume until pressed again), setlist on or off, reverb output (mono
or stereo), and the Wi-Fi portal. Toggles such as bypass and effects switch on
the press; next song switches on release, so a long press can be the tuner.

Changing song loads its preset straight away. Only a song whose preset uses a
different amp capture takes a moment ("Loading amp..."). Unsaved edits are
dropped when the song changes, so save with a right-knob hold first.

Both buttons held at power-on opens the portal (below).

## Models, presets and the setlist over Wi-Fi

1. Power on (or reset) with **both knob buttons held**. The pedal starts in
   maintenance and the screen shows a network name like `CoyoPedal-3A7F`.
   While it is running, holding both knob buttons for 5 s restarts it, so
   keep holding through the restart. Holding BOOT for 1.5 s, or Setup, then
   Maintenance mode, also works.
2. Join that network from a phone or laptop. It is open (no password) and only
   exists in maintenance mode. Most devices pop up the model manager on their
   own; otherwise open `http://192.168.4.1`.
3. Tap **Add NAM models** and pick `.nam` files (several at once is fine).
   Each one is uploaded, converted and tuned on the pedal, then saved to its
   own slot. Standard A2-Full ("WaveNet standard") captures are supported;
   other architectures are rejected with a message. `.namb` files also work.
4. Delete a model with **Delete**, then **Confirm**.
5. **Presets** tab: tap a name to rename it, use the arrows to reorder, or
   delete one. Changes save straight away.
6. **Setlist** tab: add songs and pick each one's preset, or paste a list with
   one `Song - Preset` per line. Reorder with the arrows, switch the setlist on
   or off, then **Save setlist to the pedal**. Up to 60 songs; it is kept in
   the flash `storage` partition, separate from the presets.
7. Tap **Done, back to the pedal** (or hold BOOT again). The pedal restarts
   into audio with the new models, presets and setlist.

There are 9 user slots. The portal replaces the authenticated station-mode
maintenance service only when no `remote_config.h` is provisioned; boards
enable it with `COYOPEDAL_MODEL_PORTAL=1`.

## Building and flashing

`npm ci` copies `boards/esp32-s3-touch-lcd-1.69` into the installed
`@geastack/targets` package and registers the target (see
`scripts/install-board-targets.mjs`); the target reuses that package's ST7789,
CST816 and QMI8658 drivers. Then:

```bash
npm run build:firmware:lcd169
npm run flash:firmware:lcd169 -- --port COM5 # your board's serial port
```

The I2S pins and options are `gea.targets.esp32.boards["esp32-s3-touch-lcd-1.69"].defines`
in `package.json`:

| Define                        | Default | Meaning                                                |
| ----------------------------- | ------- | ------------------------------------------------------ |
| `COYOPEDAL_AUDIO_I2S`         | 1       | Use the I2S transport instead of the USB host          |
| `COYOPEDAL_I2S_RATE_RATIO`    | 2       | Bus rate ÷ 48 kHz: 2 for a 96 kHz master, 1 for 48 kHz |
| `COYOPEDAL_I2S_INPUT_CHANNEL` | 0       | 0 left, 1 right, 2 average of both                     |
| `COYOPEDAL_I2S_BCLK_GPIO`     | 17      | Bit clock input                                        |
| `COYOPEDAL_I2S_WS_GPIO`       | 18      | Word clock input                                       |
| `COYOPEDAL_I2S_DIN_GPIO`      | 3       | Data from the ADC                                      |
| `COYOPEDAL_I2S_DOUT_GPIO`     | 2       | Data to the DAC                                        |

On boot the serial log prints `I2S slave transport: bus 96000 Hz ...`. If the
ADC's clocks are missing it repeats
`I2S: no clock from the ADC on BCLK=17 WS=18`; check the ADC's power and its
master jumper. The 5-second `audio:` heartbeat lines show input and output
peaks, as with a USB interface.

## What has and has not been checked

Checked: the firmware compiles and links for this target with ESP-IDF 6.0.2
(3.3 MB image, 17% of the 4 MB OTA slot free); the resampling filters were
tested on a host build; pin assignments follow Waveshare's V2.1 schematic and
examples. The model portal, battery label and knob support compile and pass
the UI layout check, and the knob screen was checked in the browser preview.

Not checked on hardware: everything else. In particular the touch orientation
in landscape, the panel offset (row 20 of the controller's 240 × 320 memory),
the ADC module's jumper labels and its behaviour on 3.3 V versus 5 V, DSP
headroom with the resampler on core 0, the battery plug's polarity, the
captive portal on real phones, on-device tuning time for an upload, and the
encoders (turn direction, step size, and whether saving from a knob works
while audio is running).
