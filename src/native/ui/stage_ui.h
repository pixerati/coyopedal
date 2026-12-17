#pragma once
// The stage UI for boards with two knobs and a stomp switch (COYOPEDAL_ENCODERS).
//
//   Play (screen 12)   Top band: song "3 / 12" and name with its preset, or
//                      the preset and its amp. Two halves name what the knobs
//                      turn; on an effect page a tap on either half switches
//                      that effect. Status line: page, stomp job, battery.
//   Left knob          Turn: left parameter. Click: page picker. Hold: Amp 1.
//   Right knob         Turn: right parameter. Click: next song (or preset).
//                      Hold 1 s: save the preset (a bar fills; let go to cancel).
//   Stomp              Its job (Setup): next song, bypass, an effect, or a
//                      boost. Hold 1 s: tuner. Any press closes the tuner.
//   List (screen 13)   Page picker, song list or preset list, three rows.
//                      Either knob scrolls, left click picks, right click closes.
//   Setup (screen 15)  Stomp job, setlist on/off, reverb output, Wi-Fi portal.
//
// Knob and stomp events arrive on the encoder task (PSRAM stack). Anything that
// touches flash -- loading a preset or an amp, saving, NVS -- is queued and run
// on the UI task from coyopedal_stage_run_jobs(), the task the touch panel
// already does the same work on.

#include <cstddef>

// Boot task (internal stack): stomp job and setlist from flash.
void coyopedal_stage_init();
void coyopedal_stage_start(bool audio);
bool coyopedal_stage_present();

// Encoder task.
void coyopedal_stage_turn(unsigned side, int detents);
void coyopedal_stage_buttons(bool left, bool right, bool combo);
void coyopedal_stage_stomp(bool down);
void coyopedal_stage_tick();
void coyopedal_stage_message(const char* text, unsigned ms);

// UI task.
unsigned coyopedal_stage_revision();
void coyopedal_stage_run_jobs();
double coyopedal_stage_get(int key);
void coyopedal_stage_label(int kind, unsigned index, char* out, std::size_t capacity);
void coyopedal_stage_action(int action, int index, double value);
const char* coyopedal_stage_stomp_name();
void coyopedal_stage_next_stomp();
// A preset was loaded or saved some other way (touch); keeps the song in step.
void coyopedal_stage_preset_changed();
// The setlist position (-1 with no setlist), and a jump to a song. UI task.
int coyopedal_stage_song();
bool coyopedal_stage_select_song(int index);

// Runs fn(arg) on the UI task and waits for it; false if the UI task did not
// take it within five seconds (no panel running). Any task but the UI task.
bool coyopedal_stage_call(void (*fn)(void*), void* arg);
// UI task, every frame: runs a pending coyopedal_stage_call.
void coyopedal_stage_service_host();
