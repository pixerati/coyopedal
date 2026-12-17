#include "stage_ui.h"

#include "encoders.h"

#if COYOPEDAL_ENCODERS

#include "audio/effects.h"
#include "audio/usb_frame_processor.h"
#include "control.h"
#include "model_catalog.h"
#include "panel_presets.hpp"
#include "power.h"
#include "remote_service.h"
#include "setlist.h"

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

void s3_v1_ui_wake();
// board_bridge.cpp
int pedalboard_panel_screen();
void pedalboard_panel_show(int screen);
void pedalboard_panel_begin_new_preset();

namespace {
constexpr const char* kTag = "stage";
constexpr int kPlay = 12, kList = 13, kSetup = 15, kMaintenanceConfirm = 10;
constexpr std::uint8_t kAmp = COYOPEDAL_CONTROL_AMP_BLOCK;
constexpr std::uint8_t kModel = 0xFF; // Amp 4's left knob browses captures
constexpr int kAmpStep = 5;           // tenths of a dB

// ---- Pages: every parameter, two to a page, grouped by block ----
struct Param {
    std::uint8_t block, index;
    const char* name;
};
struct Page {
    const char* block_name;
    std::uint8_t block, number, of;
    Param left, right; // right.name == nullptr: one parameter on this page
};
constexpr Page kPages[] = {
    {"Amp", kAmp, 1, 4, {kAmp, 1, "Gain"}, {kAmp, 2, "Volume"}},
    {"Amp", kAmp, 2, 4, {kAmp, 5, "Treble"}, {kAmp, 3, "Bass"}},
    {"Amp", kAmp, 3, 4, {kAmp, 4, "Mid"}, {kAmp, COYOPEDAL_CONTROL_AMP_PRESENCE, "Presence"}},
    {"Amp", kAmp, 4, 4, {kAmp, kModel, "Model"}, {kAmp, 0, "Input"}},
    {"Drive",
     COYOPEDAL_FX_OVERDRIVE,
     1,
     2,
     {COYOPEDAL_FX_OVERDRIVE, 0, "Drive"},
     {COYOPEDAL_FX_OVERDRIVE, 1, "Tone"}},
    {"Drive", COYOPEDAL_FX_OVERDRIVE, 2, 2, {COYOPEDAL_FX_OVERDRIVE, 2, "Level"}, {0, 0, nullptr}},
    {"Delay",
     COYOPEDAL_FX_DELAY,
     1,
     2,
     {COYOPEDAL_FX_DELAY, 0, "Time"},
     {COYOPEDAL_FX_DELAY, 1, "Feedback"}},
    {"Delay", COYOPEDAL_FX_DELAY, 2, 2, {COYOPEDAL_FX_DELAY, 2, "Mix"}, {0, 0, nullptr}},
    {"Reverb",
     COYOPEDAL_FX_REVERB,
     1,
     2,
     {COYOPEDAL_FX_REVERB, 1, "Mix"},
     {COYOPEDAL_FX_REVERB, 2, "Decay"}},
    {"Reverb",
     COYOPEDAL_FX_REVERB,
     2,
     2,
     {COYOPEDAL_FX_REVERB, 3, "Damping"},
     {COYOPEDAL_FX_REVERB, 4, "Predelay"}},
    {"Chorus",
     COYOPEDAL_FX_MODULATION,
     1,
     2,
     {COYOPEDAL_FX_MODULATION, 0, "Rate"},
     {COYOPEDAL_FX_MODULATION, 1, "Depth"}},
    {"Chorus",
     COYOPEDAL_FX_MODULATION,
     2,
     2,
     {COYOPEDAL_FX_MODULATION, 2, "Delay"},
     {COYOPEDAL_FX_MODULATION, 3, "Mix"}},
    {"Comp",
     COYOPEDAL_FX_COMPRESSOR,
     1,
     3,
     {COYOPEDAL_FX_COMPRESSOR, 0, "Threshold"},
     {COYOPEDAL_FX_COMPRESSOR, 1, "Ratio"}},
    {"Comp",
     COYOPEDAL_FX_COMPRESSOR,
     2,
     3,
     {COYOPEDAL_FX_COMPRESSOR, 2, "Attack"},
     {COYOPEDAL_FX_COMPRESSOR, 3, "Release"}},
    {"Comp",
     COYOPEDAL_FX_COMPRESSOR,
     3,
     3,
     {COYOPEDAL_FX_COMPRESSOR, 4, "Makeup"},
     {0, 0, nullptr}},
    {"Gate",
     COYOPEDAL_FX_GATE,
     1,
     1,
     {COYOPEDAL_FX_GATE, 0, "Threshold"},
     {COYOPEDAL_FX_GATE, 1, "Release"}},
};
constexpr unsigned kPageCount = sizeof kPages / sizeof kPages[0];
constexpr unsigned kPickerRows = kPageCount + 1; // the last row opens Setup

// ---- Stomp jobs ----
enum Stomp : unsigned { NextSong, BypassAll, Overdrive, Delay, Chorus, Reverb, Boost, StompCount };
constexpr const char* kStompNames[StompCount] = {"Next song", "Bypass all", "Drive", "Delay",
                                                 "Chorus",    "Reverb",     "Boost"};
constexpr const char* kNvsNamespace = "coyopedal";
constexpr const char* kStompKey = "stomp";
constexpr int kBoostGain = 60, kBoostVolume = 30; // +6 dB in, +3 dB out

// ---- Gesture timing ----
constexpr std::int64_t kClickMaxMs = 350, kLeftHoldMs = 600, kSaveShowMs = 300, kSaveMs = 1000,
                       kStompHoldMs = 1000, kModelRestMs = 1000, kPickerIdleMs = 4000;

// ---- Jobs: run on the UI task ----
enum class Job : std::uint8_t { None, Song, Preset, Save, Model, Stomp, Setlist, Maintenance };
struct Pending {
    Job job;
    int arg;
};
constexpr unsigned kQueue = 4;
Pending queue[kQueue]{};
unsigned queue_head{}, queue_tail{};
// Frames to wait before a job runs, so a "Loading amp" veil is on screen
// before the UI task stalls in the load.
int defer_frames{};

SemaphoreHandle_t mutex{};
struct Lock {
    Lock() {
        if (mutex)
            xSemaphoreTake(mutex, portMAX_DELAY);
    }
    ~Lock() {
        if (mutex)
            xSemaphoreGive(mutex);
    }
};

bool audio{}, started{};
std::atomic<unsigned> revision{1};
std::atomic<unsigned> page{0};
// Lists
int list_kind{}; // 0 page picker, 1 songs, 2 presets
int list_cursor{};
std::int64_t list_touched{};
bool list_from_knob{};
int setup_cursor{-1};
// Setlist position
std::atomic<int> song{0};
// Feedback
char message[48]{};
std::int64_t message_until{};
std::atomic<int> save_progress{0};
std::atomic<bool> veil{false};
// Amp 4: the capture the left knob has scrolled to, not yet loaded
std::atomic<int> pending_model{-1};
std::int64_t pending_since{};
// Stomp
std::atomic<unsigned> stomp_job{NextSong};
bool boosted{};
// Buttons
std::int64_t pressed_at[2]{};
bool down[2]{}, consumed[2]{};
std::int64_t stomp_at{};
bool stomp_down{}, stomp_consumed{}, stomp_fired_on_press{};

std::int64_t now_ms() {
    return esp_timer_get_time() / 1000;
}
void changed() {
    revision.fetch_add(1, std::memory_order_relaxed);
#if !defined(GEA_EMBEDDED_NO_DISPLAY) || !GEA_EMBEDDED_NO_DISPLAY
    s3_v1_ui_wake();
#endif
}
void say(const char* text, unsigned ms = 1500) {
    std::snprintf(message, sizeof message, "%s", text);
    message_until = now_ms() + ms;
    changed();
}
void post(Job job, int arg = 0, int defer = 0) {
    Lock lock;
    const unsigned next = (queue_tail + 1) % kQueue;
    if (next == queue_head) {
        say("Busy");
        return;
    }
    queue[queue_tail] = {job, arg};
    queue_tail = next;
    defer_frames = std::max(defer_frames, defer);
    changed();
}

int screen() {
    return pedalboard_panel_screen();
}
void show(int s) {
    pedalboard_panel_show(s);
    changed();
}

// ---- Values ----
int current(const Param& p) {
    if (p.block == kAmp && p.index == COYOPEDAL_CONTROL_AMP_PRESENCE)
        return coyopedal_ui_control_presence();
    if (p.block == kAmp) {
        coyopedal_control_state_t state{};
        coyopedal_ui_control_state(&state);
        return state.amp[p.index];
    }
    return coyopedal_fx_param(static_cast<coyopedal_fx_block_t>(p.block), p.index);
}
void format(const Param& p, char* out, std::size_t capacity) {
    if (!p.name) {
        out[0] = 0;
        return;
    }
    if (p.index == kModel) {
        const int pending = pending_model.load();
        const unsigned model = pending >= 0 ? unsigned(pending) : coyopedal_active_model();
        std::snprintf(out, capacity, "%s",
                      model < coyopedal_model_count ? coyopedal_models[model].name : "None");
        return;
    }
    const int value = current(p);
    if (p.block == kAmp) {
        std::snprintf(out, capacity, "%+.1f dB", value / 10.0);
        return;
    }
    const auto* info = coyopedal_fx_param_info(static_cast<coyopedal_fx_block_t>(p.block), p.index);
    switch (info ? info->unit : COYOPEDAL_FX_UNIT_PERCENT) {
    case COYOPEDAL_FX_UNIT_DECIBEL_TENTHS:
        std::snprintf(out, capacity, "%.1f dB", value / 10.0);
        break;
    case COYOPEDAL_FX_UNIT_MILLISECONDS:
        std::snprintf(out, capacity, "%d ms", value);
        break;
    case COYOPEDAL_FX_UNIT_RATIO_TENTHS:
        std::snprintf(out, capacity, "%.1f:1", value / 10.0);
        break;
    case COYOPEDAL_FX_UNIT_HERTZ:
        std::snprintf(out, capacity, "%d Hz", value);
        break;
    case COYOPEDAL_FX_UNIT_HERTZ_TENTHS:
        std::snprintf(out, capacity, "%.1f Hz", value / 10.0);
        break;
    default:
        std::snprintf(out, capacity, "%d%%", value);
        break;
    }
}
void nudge(const Param& p, int detents) {
    if (!p.name)
        return;
    const int steps = detents * (std::abs(detents) >= 3 ? 4 : 1);
    if (p.index == kModel) {
        if (!coyopedal_model_count)
            return;
        const int from = pending_model.load() >= 0 ? pending_model.load()
                                                   : static_cast<int>(coyopedal_active_model());
        const int to = std::clamp(from + detents, 0, static_cast<int>(coyopedal_model_count) - 1);
        pending_model.store(to == static_cast<int>(coyopedal_active_model()) ? -1 : to);
        pending_since = now_ms();
        if (pending_model.load() >= 0)
            say("Loads when the knob rests", 60000);
        else
            message[0] = 0;
        changed();
        return;
    }
    if (p.block == kAmp) {
        (void)coyopedal_ui_control_set_param(p.block, p.index, current(p) + steps * kAmpStep);
    } else {
        const auto block = static_cast<coyopedal_fx_block_t>(p.block);
        const auto* info = coyopedal_fx_param_info(block, p.index);
        if (!info)
            return;
        const int next =
            std::clamp(current(p) + steps * info->step, static_cast<int>(info->minimum),
                       static_cast<int>(info->maximum));
        (void)coyopedal_ui_control_set_param(p.block, p.index, next);
    }
    changed();
}

// ---- Songs and presets ----
unsigned song_count() {
    return coyopedal_setlist_active() ? coyopedal_setlist_count() : 0;
}
int song_preset(unsigned index) {
    return panel_presets::find(coyopedal_setlist_entry(index)->preset);
}
const char* model_name_of(const char* profile) {
    for (unsigned i = 0; i < coyopedal_model_count; ++i)
        if (!std::strcmp(coyopedal_models[i].id, profile))
            return coyopedal_models[i].name;
    return profile;
}
bool model_changes(int preset) {
    const unsigned active = coyopedal_active_model();
    return preset >= 0 &&
           (active >= coyopedal_model_count ||
            std::strcmp(coyopedal_models[active].id, panel_presets::profile(preset)) != 0);
}
void request_preset(int preset, Job job, int arg) {
    const bool slow = model_changes(preset);
    if (slow) {
        veil.store(true);
        say("Loading amp...", 60000);
    }
    post(job, arg, slow ? 2 : 0);
}
void request_song(int index) {
    const int count = static_cast<int>(song_count());
    if (!count)
        return;
    index = std::clamp(index, 0, count - 1);
    const int preset = song_preset(index);
    request_preset(preset, Job::Song, index);
}
void next_song_or_preset() {
    if (song_count()) {
        if (song.load() + 1 >= static_cast<int>(song_count())) {
            say("End of the setlist");
            return;
        }
        request_song(song.load() + 1);
        return;
    }
    const unsigned count = panel_presets::count();
    if (count < 2)
        return;
    const int next = static_cast<int>((panel_presets::active() + 1) % count);
    request_preset(next, Job::Preset, next);
}

// ---- Stomp ----
void toggle(coyopedal_fx_block_t block) {
    (void)coyopedal_ui_control_set_enabled(block, !coyopedal_fx_enabled(block));
}
void stomp_toggle() {
    switch (stomp_job.load()) {
    case BypassAll: {
        coyopedal_control_state_t state{};
        coyopedal_ui_control_state(&state);
        (void)coyopedal_ui_control_set_engaged(state.engaged == 0U);
        break;
    }
    case Overdrive:
        toggle(COYOPEDAL_FX_OVERDRIVE);
        break;
    case Delay:
        toggle(COYOPEDAL_FX_DELAY);
        break;
    case Chorus:
        toggle(COYOPEDAL_FX_MODULATION);
        break;
    case Reverb:
        toggle(COYOPEDAL_FX_REVERB);
        break;
    case Boost: {
        coyopedal_control_state_t state{};
        coyopedal_ui_control_state(&state);
        const int sign = boosted ? -1 : 1;
        boosted = !boosted;
        (void)coyopedal_ui_control_set_param(kAmp, 1, state.amp[1] + sign * kBoostGain);
        (void)coyopedal_ui_control_set_param(kAmp, 2, state.amp[2] + sign * kBoostVolume);
        say(boosted ? "Boost on" : "Boost off");
        break;
    }
    default:
        break;
    }
    changed();
}

// ---- Lists ----
int list_length() {
    if (list_kind == 0)
        return kPickerRows;
    if (list_kind == 1)
        return static_cast<int>(song_count());
    return static_cast<int>(panel_presets::count()) + 1; // + New preset
}
int list_top() {
    const int n = list_length();
    return std::clamp(list_cursor - 1, 0, std::max(0, n - 3));
}
void open_list(int kind, bool from_knob) {
    list_kind = kind;
    list_from_knob = from_knob;
    list_cursor = kind == 0   ? static_cast<int>(page.load())
                  : kind == 1 ? song.load()
                              : static_cast<int>(panel_presets::active());
    list_cursor = std::clamp(list_cursor, 0, std::max(0, list_length() - 1));
    list_touched = now_ms();
    show(kList);
}
void open_songs_or_presets(bool from_knob) {
    open_list(song_count() ? 1 : 2, from_knob);
}
void choose(int index) {
    const int n = list_length();
    if (index < 0 || index >= n)
        return;
    if (list_kind == 0) {
        if (index == static_cast<int>(kPageCount)) {
            setup_cursor = list_from_knob ? 0 : -1;
            show(kSetup);
            return;
        }
        page.store(static_cast<unsigned>(index));
        pending_model.store(-1);
        show(kPlay);
        return;
    }
    show(kPlay);
    if (list_kind == 1) {
        request_song(index);
        return;
    }
    if (index == static_cast<int>(panel_presets::count())) {
        pedalboard_panel_begin_new_preset();
        changed();
        return;
    }
    if (index != static_cast<int>(panel_presets::active()))
        request_preset(index, Job::Preset, index);
}
void scroll(int detents) {
    list_cursor = std::clamp(list_cursor + detents, 0, std::max(0, list_length() - 1));
    list_touched = now_ms();
    changed();
}

// ---- Setup ----
void setup_activate(int row, bool from_knob) {
    switch (row) {
    case 0:
        post(Job::Stomp);
        break;
    case 1:
        post(Job::Setlist);
        break;
    case 2: {
        const auto info_value = coyopedal_fx_param(COYOPEDAL_FX_REVERB, 0);
        (void)coyopedal_ui_control_set_param(COYOPEDAL_FX_REVERB, 0, info_value ? 0 : 1);
        changed();
        break;
    }
    case 3:
        // The touch row asks the panel's own flow; the knob gets the same
        // choice when there are edits to lose.
        if (from_knob) {
            if (panel_presets::edited())
                show(kMaintenanceConfirm);
            else
                post(Job::Maintenance);
        }
        break;
    }
}

void run(const Pending& job) {
    switch (job.job) {
    case Job::Song: {
        const int preset = song_preset(job.arg);
        if (preset < 0) {
            song.store(job.arg);
            char text[48];
            std::snprintf(text, sizeof text, "No preset \"%s\"",
                          coyopedal_setlist_entry(job.arg)->preset);
            say(text, 3000);
            break;
        }
        if ((preset != static_cast<int>(panel_presets::active()) || panel_presets::edited()) &&
            !panel_presets::load(preset)) {
            say(panel_presets::error(), 3000);
            break;
        }
        boosted = false;
        song.store(job.arg);
        message[0] = 0;
        break;
    }
    case Job::Preset:
        if (!panel_presets::load(job.arg)) {
            say(panel_presets::error(), 3000);
            break;
        }
        boosted = false;
        message[0] = 0;
        break;
    case Job::Save: {
        char text[48];
        if (panel_presets::save())
            std::snprintf(text, sizeof text, "Saved \"%s\"",
                          panel_presets::name(panel_presets::active()));
        else
            std::snprintf(text, sizeof text, "%s", panel_presets::error());
        say(text, 2000);
        break;
    }
    case Job::Model:
        if (job.arg >= 0 && static_cast<unsigned>(job.arg) != coyopedal_active_model() &&
            !coyopedal_ui_control_set_model(static_cast<unsigned>(job.arg)))
            say("Could not load that amp", 3000);
        else
            message[0] = 0;
        pending_model.store(-1);
        break;
    case Job::Stomp:
        coyopedal_stage_next_stomp();
        break;
    case Job::Setlist:
        if (!coyopedal_setlist_set_flag(!coyopedal_setlist_flag()))
            say("Could not save", 2000);
        break;
    case Job::Maintenance:
        if (panel_presets::remember_active())
            coyopedal_remote_toggle_mode();
        else
            say(panel_presets::error(), 3000);
        break;
    case Job::None:
        break;
    }
    veil.store(false);
    changed();
}

// The song whose preset is the one now loaded, so the setlist picks up where
// the pedal is rather than at the top.
void align_song() {
    const unsigned count = song_count();
    if (!count)
        return;
    const char* active = panel_presets::name(panel_presets::active());
    if (!std::strcmp(coyopedal_setlist_entry(song.load())->preset, active))
        return;
    for (unsigned i = 0; i < count; ++i)
        if (!std::strcmp(coyopedal_setlist_entry(i)->preset, active)) {
            song.store(static_cast<int>(i));
            return;
        }
}
} // namespace

void coyopedal_stage_init() {
    if (!mutex)
        mutex = xSemaphoreCreateMutex();
    nvs_handle_t handle{};
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) == ESP_OK) {
        std::uint8_t value = 0;
        if (nvs_get_u8(handle, kStompKey, &value) == ESP_OK && value < StompCount)
            stomp_job.store(value);
        nvs_close(handle);
    }
    (void)coyopedal_setlist_init();
}

void coyopedal_stage_start(bool audio_mode) {
    audio = audio_mode;
    started = coyopedal_encoders_present();
    if (started && audio)
        align_song();
}

bool coyopedal_stage_present() {
    return started;
}

void coyopedal_stage_turn(unsigned side, int detents) {
    if (!audio || !detents)
        return;
    const int s = screen();
    if (s == kList) {
        scroll(detents);
        return;
    }
    if (s == kSetup) {
        setup_cursor = std::clamp(setup_cursor < 0 ? 0 : setup_cursor + detents, 0, 3);
        changed();
        return;
    }
    if (s != kPlay) {
        if (s != 0)
            return; // a keyboard, a confirmation, the amp browser: leave it be
        show(kPlay);
    }
    const Page& p = kPages[page.load() % kPageCount];
    nudge(side ? p.right : p.left, detents);
}

void coyopedal_stage_buttons(bool left, bool right, bool combo) {
    const std::int64_t now = now_ms();
    const bool state[2] = {left, right};
    if (combo) {
        // Both knobs: the restart gesture, which encoders.cpp owns.
        for (unsigned side = 0; side < 2; ++side) {
            down[side] = state[side];
            consumed[side] = true;
        }
        if (save_progress.exchange(0))
            changed();
        return;
    }
    if (!audio)
        return;
    for (unsigned side = 0; side < 2; ++side) {
        if (state[side] && !down[side]) {
            down[side] = true;
            consumed[side] = false;
            pressed_at[side] = now;
            continue;
        }
        if (!down[side])
            continue;
        const std::int64_t held = now - pressed_at[side];
        const int s = screen();
        if (state[side]) {
            if (consumed[side])
                continue;
            if (side == 0 && held >= kLeftHoldMs && (s == kPlay || s == kList || s == kSetup)) {
                consumed[side] = true;
                page.store(0);
                pending_model.store(-1);
                show(kPlay);
                say("Amp 1");
            } else if (side == 1 && s == kPlay && held >= kSaveShowMs) {
                const int progress = static_cast<int>(std::min<std::int64_t>(
                    100, (held - kSaveShowMs) * 100 / (kSaveMs - kSaveShowMs)));
                if (progress >= 100) {
                    consumed[side] = true;
                    save_progress.store(0);
                    post(Job::Save);
                } else if (progress != save_progress.exchange(progress)) {
                    changed();
                }
            }
            continue;
        }
        // Released.
        down[side] = false;
        if (save_progress.exchange(0))
            changed();
        if (consumed[side] || held > kClickMaxMs)
            continue;
        if (s == kList) {
            if (side == 0)
                choose(list_cursor);
            else
                show(kPlay);
        } else if (s == kSetup) {
            if (side == 0)
                setup_activate(std::max(0, setup_cursor), true);
            else
                show(kPlay);
        } else if (s == kPlay || s == 0) {
            if (side == 0)
                open_list(0, true);
            else
                next_song_or_preset();
        }
    }
}

void coyopedal_stage_stomp(bool pressed) {
    if (!audio)
        return;
    const std::int64_t now = now_ms();
    if (pressed && !stomp_down) {
        stomp_down = true;
        stomp_at = now;
        stomp_consumed = false;
        stomp_fired_on_press = false;
        if (coyopedal_pedal_dsp_tuner_active()) {
            (void)coyopedal_ui_control_set_tuner(false);
            stomp_consumed = true;
            changed();
            return;
        }
        // Switching something on or off must not wait for the foot to lift.
        if (stomp_job.load() != NextSong) {
            stomp_toggle();
            stomp_fired_on_press = true;
        }
        return;
    }
    if (pressed && stomp_down && !stomp_consumed && now - stomp_at >= kStompHoldMs) {
        // A long press is the tuner; take back what the press switched.
        stomp_consumed = true;
        if (stomp_fired_on_press)
            stomp_toggle();
        message[0] = 0;
        (void)coyopedal_ui_control_set_tuner(true);
        changed();
        return;
    }
    if (!pressed && stomp_down) {
        stomp_down = false;
        if (!stomp_consumed && !stomp_fired_on_press)
            next_song_or_preset();
    }
}

void coyopedal_stage_tick() {
    if (!audio)
        return;
    const std::int64_t now = now_ms();
    if (message[0] && now > message_until && !veil.load()) {
        message[0] = 0;
        changed();
    }
    const int pending = pending_model.load();
    if (pending >= 0 && now - pending_since >= kModelRestMs) {
        veil.store(true);
        say("Loading amp...", 60000);
        post(Job::Model, pending, 2);
        pending_since = INT64_MAX / 2;
    }
    if (screen() == kList && list_kind == 0 && list_from_knob && now - list_touched > kPickerIdleMs)
        show(kPlay);
}

void coyopedal_stage_message(const char* text, unsigned ms) {
    say(text ? text : "", ms);
}

unsigned coyopedal_stage_revision() {
    return revision.load(std::memory_order_relaxed) + coyopedal_setlist_revision();
}

void coyopedal_stage_run_jobs() {
    if (!started)
        return;
    Pending job{};
    {
        Lock lock;
        if (queue_head == queue_tail)
            return;
        if (defer_frames > 0) {
            --defer_frames;
            return;
        }
        job = queue[queue_head];
        queue_head = (queue_head + 1) % kQueue;
    }
    run(job);
}

double coyopedal_stage_get(int key) {
    const Page& p = kPages[page.load() % kPageCount];
    switch (key) {
    case 200: // the halves switch the effect (not on amp pages)
        return p.block != kAmp;
    case 201:
        return p.block != kAmp && coyopedal_fx_enabled(static_cast<coyopedal_fx_block_t>(p.block));
    case 202: // colour: the effect's block number, 6 for the amp
        return p.block == kAmp ? 6 : p.block;
    case 203:
        return panel_presets::edited();
    case 204:
        return coyopedal_pedal_dsp_pedal_bypassed();
    case 205:
        return save_progress.load();
    case 206:
        return veil.load();
    case 207:
        return std::min(3, list_length());
    case 208:
        return list_cursor - list_top();
    case 209:
        return list_kind;
    case 210:
        return song_count() != 0;
    case 211:
        return setup_cursor;
    case 212:
        return p.right.name != nullptr;
    case 213:
        return list_length() > 3;
    default:
        return 0;
    }
}

void coyopedal_stage_label(int kind, unsigned index, char* out, std::size_t capacity) {
    out[0] = 0;
    const Page& p = kPages[page.load() % kPageCount];
    const unsigned songs = song_count();
    const int s = std::min(song.load(), static_cast<int>(songs) - 1);
    const auto* entry = coyopedal_setlist_entry(static_cast<unsigned>(std::max(0, s)));
    switch (kind) {
    case 34:
        if (songs)
            std::snprintf(out, capacity, "%d / %u", s + 1, songs);
        break;
    case 35:
        std::snprintf(out, capacity, "%s",
                      songs ? entry->song : panel_presets::name(panel_presets::active()));
        break;
    case 36: {
        if (songs) {
            std::snprintf(out, capacity, song_preset(s) >= 0 ? "%s" : "Missing: %s", entry->preset);
        } else {
            const unsigned m = coyopedal_active_model();
            std::snprintf(out, capacity, "%s",
                          m < coyopedal_model_count ? coyopedal_models[m].name : "");
        }
        break;
    }
    case 37:
    case 40:
        std::snprintf(out, capacity, "%s", (kind == 37 || p.right.name) ? p.block_name : "");
        break;
    case 38:
        std::snprintf(out, capacity, "%s", p.left.name);
        break;
    case 41:
        std::snprintf(out, capacity, "%s", p.right.name ? p.right.name : "");
        break;
    case 39:
        format(p.left, out, capacity);
        break;
    case 42:
        format(p.right, out, capacity);
        break;
    case 43:
        std::snprintf(out, capacity, "%s %u/%u", p.block_name, p.number, p.of);
        break;
    case 44: {
        const int percent = gea::platform::power::Power::batteryPercent();
        if (percent >= 0)
            std::snprintf(out, capacity, "Stomp: %s  %d%%", coyopedal_stage_stomp_name(), percent);
        else
            std::snprintf(out, capacity, "Stomp: %s", coyopedal_stage_stomp_name());
        break;
    }
    case 45:
        if (coyopedal_pedal_dsp_pedal_bypassed() && !message[0])
            std::snprintf(out, capacity, "%s",
                          stomp_job.load() == BypassAll ? "Press stomp to engage" : "Bypassed");
        else
            std::snprintf(out, capacity, "%s", message);
        break;
    case 46:
        std::snprintf(out, capacity, "%s",
                      list_kind == 0   ? "Go to page"
                      : list_kind == 1 ? "Setlist"
                                       : "Presets");
        break;
    case 47:
    case 48: {
        const int row = list_top() + static_cast<int>(index);
        if (row >= list_length())
            break;
        const bool title = kind == 47;
        if (list_kind == 0) {
            if (row == static_cast<int>(kPageCount)) {
                std::snprintf(out, capacity, "%s", title ? "Setup" : "Stomp, setlist, Wi-Fi");
            } else {
                const Page& q = kPages[row];
                if (title)
                    std::snprintf(out, capacity, "%s %u", q.block_name, q.number);
                else if (q.right.name)
                    std::snprintf(out, capacity, "%s / %s", q.left.name, q.right.name);
                else
                    std::snprintf(out, capacity, "%s", q.left.name);
            }
        } else if (list_kind == 1) {
            const auto* e = coyopedal_setlist_entry(static_cast<unsigned>(row));
            if (title)
                std::snprintf(out, capacity, "%d  %s", row + 1, e->song);
            else
                std::snprintf(out, capacity, "%s", e->preset);
        } else if (row == static_cast<int>(panel_presets::count())) {
            std::snprintf(out, capacity, "%s", title ? "+ New preset" : "Save the current sound");
        } else {
            std::snprintf(out, capacity, "%s",
                          title ? panel_presets::name(row)
                                : model_name_of(panel_presets::profile(row)));
        }
        break;
    }
    case 49: {
        const int n = list_kind == 2 ? list_length() - 1 : list_length();
        const int at = std::min(list_cursor, n - 1) + 1;
        if (list_kind == 0)
            std::snprintf(out, capacity, "Turn, then click  %d/%d", list_cursor + 1, list_length());
        else
            std::snprintf(out, capacity, "%d/%d", std::max(at, 1), n);
        break;
    }
    case 50:
        switch (index) {
        case 0:
            std::snprintf(out, capacity, "%s", coyopedal_stage_stomp_name());
            break;
        case 1:
            std::snprintf(out, capacity, "%s",
                          !coyopedal_setlist_count() ? "Empty"
                          : coyopedal_setlist_flag() ? "On"
                                                     : "Off");
            break;
        case 2:
            std::snprintf(out, capacity, "%s",
                          coyopedal_fx_param(COYOPEDAL_FX_REVERB, 0) ? "Stereo" : "Mono");
            break;
        default:
            std::snprintf(out, capacity, "Restart >");
            break;
        }
        break;
    }
}

void coyopedal_stage_action(int action, int index, double value) {
    switch (action) {
    case 21: { // tap a half on an effect page
        const Page& p = kPages[page.load() % kPageCount];
        if (p.block != kAmp)
            toggle(static_cast<coyopedal_fx_block_t>(p.block));
        changed();
        break;
    }
    case 22:
        open_songs_or_presets(false);
        break;
    case 23:
        open_list(0, false);
        break;
    case 24:
        choose(list_top() + index);
        break;
    case 25:
        scroll(static_cast<int>(value) * 3);
        break;
    case 26:
        show(kPlay);
        break;
    case 27:
        setup_activate(index, false);
        break;
    }
    (void)value;
}

const char* coyopedal_stage_stomp_name() {
    return kStompNames[stomp_job.load() % StompCount];
}

void coyopedal_stage_next_stomp() {
    if (boosted)
        stomp_toggle(); // leave the amp as it was before the boost
    const unsigned next = (stomp_job.load() + 1) % StompCount;
    stomp_job.store(next);
    nvs_handle_t handle{};
    if (nvs_open(kNvsNamespace, NVS_READWRITE, &handle) == ESP_OK) {
        if (nvs_set_u8(handle, kStompKey, static_cast<std::uint8_t>(next)) == ESP_OK)
            (void)nvs_commit(handle);
        nvs_close(handle);
    }
    ESP_LOGI(kTag, "stomp: %s", kStompNames[next]);
    changed();
}

void coyopedal_stage_preset_changed() {
    boosted = false;
    align_song();
    changed();
}

int coyopedal_stage_song() {
    return song_count() ? song.load() : -1;
}

bool coyopedal_stage_select_song(int index) {
    if (index < 0 || index >= static_cast<int>(song_count()))
        return false;
    // Already on the UI task (coyopedal_stage_call): run the job directly.
    run({Job::Song, index});
    return true;
}

#else

void coyopedal_stage_init() {}
void coyopedal_stage_start(bool) {}
bool coyopedal_stage_present() {
    return false;
}
void coyopedal_stage_turn(unsigned, int) {}
void coyopedal_stage_buttons(bool, bool, bool) {}
void coyopedal_stage_stomp(bool) {}
void coyopedal_stage_tick() {}
void coyopedal_stage_message(const char*, unsigned) {}
unsigned coyopedal_stage_revision() {
    return 0;
}
void coyopedal_stage_run_jobs() {}
double coyopedal_stage_get(int) {
    return 0;
}
void coyopedal_stage_label(int, unsigned, char* out, std::size_t capacity) {
    if (capacity)
        out[0] = 0;
}
void coyopedal_stage_action(int, int, double) {}
const char* coyopedal_stage_stomp_name() {
    return "";
}
void coyopedal_stage_next_stomp() {}
void coyopedal_stage_preset_changed() {}
int coyopedal_stage_song() {
    return -1;
}
bool coyopedal_stage_select_song(int) {
    return false;
}

#endif

// ---- Host calls ----
//
// The desktop link (services/usb_link.cpp) hands its sound-changing work to
// the UI task through one slot, so a host edit never runs beside a touch or a
// knob job. The UI task services the slot every frame (board_bridge.cpp).
// The browser build has no link and no FreeRTOS: nothing is ever queued.
#if defined(ESP_PLATFORM)
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include <atomic>

void s3_v1_ui_wake();

namespace {
struct HostCall {
    void (*fn)(void*);
    void* arg;
};
std::atomic<HostCall*> host_call{nullptr};
SemaphoreHandle_t host_done{};
SemaphoreHandle_t host_lock{};
} // namespace

bool coyopedal_stage_call(void (*fn)(void*), void* arg) {
    if (!host_done) {
        // First use; only the link task calls this, so creation cannot race.
        host_done = xSemaphoreCreateBinary();
        host_lock = xSemaphoreCreateMutex();
        if (!host_done || !host_lock)
            return false;
    }
    xSemaphoreTake(host_lock, portMAX_DELAY);
    HostCall call{fn, arg};
    host_call.store(&call, std::memory_order_release);
#if !defined(GEA_EMBEDDED_NO_DISPLAY) || !GEA_EMBEDDED_NO_DISPLAY
    s3_v1_ui_wake();
#endif
    bool ran = xSemaphoreTake(host_done, pdMS_TO_TICKS(5000)) == pdTRUE;
    if (!ran) {
        // Withdraw it if the UI task has not taken it yet; if it has, it is
        // running now and `call` must outlive it, so wait it out.
        HostCall* expected = &call;
        if (!host_call.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel))
            ran = xSemaphoreTake(host_done, portMAX_DELAY) == pdTRUE;
    }
    xSemaphoreGive(host_lock);
    return ran;
}

void coyopedal_stage_service_host() {
    HostCall* call = host_call.exchange(nullptr, std::memory_order_acq_rel);
    if (!call)
        return;
    call->fn(call->arg);
    xSemaphoreGive(host_done);
}

#else

bool coyopedal_stage_call(void (*fn)(void*), void* arg) {
    fn(arg);
    return true;
}
void coyopedal_stage_service_host() {}

#endif
