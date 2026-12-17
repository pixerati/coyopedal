#pragma once

// Two Adafruit I2C rotary encoder boards (product 4991, "seesaw" firmware) on
// the board's shared I2C bus. Boards opt in with COYOPEDAL_ENCODERS=1.
//
//   Left knob   turns the left parameter of the current page; a click moves
//               to the next page (Amp gain/volume, Amp treble/bass, ...).
//   Right knob  turns the right parameter; a click saves the current preset.
//   Both held   at power-on: boot to maintenance (the model portal).
//               for 5 s while running: reboot. Keep holding through the
//               reboot to land in maintenance.
#ifndef COYOPEDAL_ENCODERS
#define COYOPEDAL_ENCODERS 0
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
// Bumped on every knob, page or status change; the panel watches it.
unsigned coyopedal_encoders_revision(void);
// side 0 = left, 1 = right. Text for the split screen.
const char* coyopedal_encoders_block(unsigned side);
const char* coyopedal_encoders_name(unsigned side);
void coyopedal_encoders_value(unsigned side, char* out, unsigned capacity);
void coyopedal_encoders_page_title(char* out, unsigned capacity);
const char* coyopedal_encoders_status(void);

#ifdef __cplusplus
}
#endif
