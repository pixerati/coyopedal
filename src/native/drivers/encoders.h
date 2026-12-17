#pragma once

// Two rotary encoders on the board's shared I2C bus. Boards opt in with
// COYOPEDAL_ENCODERS=1.
//
// What the knobs and the stomp switch do while playing is in ui/stage_ui.h; this
// driver reads them and owns the one gesture that works in every mode:
//
//   Both held   at power-on: boot to maintenance (the model portal).
//               for 5 s while running: reboot. Keep holding through the
//               reboot to land in maintenance.
#ifndef COYOPEDAL_ENCODERS
#define COYOPEDAL_ENCODERS 0
#endif
// 0: two Adafruit 4991 seesaw boards at 0x36 / 0x37.
// 1: two plain CLK/DT/SW encoder boards (KY-040 style) through one PCF8574
//    I/O expander at 0x20 (or a PCF8574A at 0x38), INT to GPIO44 (RX).
#ifndef COYOPEDAL_ENCODER_PCF8574
#define COYOPEDAL_ENCODER_PCF8574 0
#endif

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>

// Called once from the native boot hook, before the audio/maintenance choice.
// Finds the boards and reports whether both buttons are held right now.
bool coyopedal_encoders_probe_boot_combo(void);
// Starts the polling task. In maintenance only the reboot gesture is live.
void coyopedal_encoders_start(bool audio_mode);
bool coyopedal_encoders_present(void);
// A momentary stomp switch on PCF8574 pin P6 (to ground). What it does is
// the stage UI's business (ui/stage_ui.h).
bool coyopedal_stomp_present(void);

#ifdef __cplusplus
}
#endif
