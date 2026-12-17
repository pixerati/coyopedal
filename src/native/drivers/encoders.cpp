// Two Adafruit I2C rotary encoder boards (4991, seesaw firmware) as the
// pedal's knobs. See encoders.h for what each control does.
//
// The seesaw counts detents itself, so a busy core never loses a step; this
// task only polls the accumulated delta and the button bit every 15 ms. Writes
// go through the same control calls the touch panel and the BOOT footswitch
// use, so presets and the remote API see one kind of edit.

#include "encoders.h"

#if COYOPEDAL_ENCODERS

#include "control.h"
#include "audio/effects.h"
#include "panel_presets.hpp"
#include "remote_service.h"

#include "driver/i2c_master.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "i2c.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifndef COYOPEDAL_ENCODER_LEFT_ADDRESS
#define COYOPEDAL_ENCODER_LEFT_ADDRESS 0x36
#endif
#ifndef COYOPEDAL_ENCODER_RIGHT_ADDRESS
#define COYOPEDAL_ENCODER_RIGHT_ADDRESS 0x37
#endif
// The seesaw counts counter-clockwise as positive; 1 makes clockwise raise
// the value.
#ifndef COYOPEDAL_ENCODER_INVERT
#define COYOPEDAL_ENCODER_INVERT 1
#endif

void s3_v1_ui_wake();
void pedalboard_panel_knobs_activity();

namespace {
constexpr const char* kTag = "encoders";
constexpr std::uint8_t kGpioBase = 0x01, kGpioDirClear = 0x03, kGpioBulk = 0x04,
                       kGpioBulkSet = 0x05, kGpioPullEnable = 0x0B;
constexpr std::uint8_t kStatusBase = 0x00, kStatusHwId = 0x01, kStatusReset = 0x7F;
constexpr std::uint8_t kEncoderBase = 0x11, kEncoderDelta = 0x40;
constexpr std::uint32_t kButtonMask = 1UL << 24; // the 4991's switch is seesaw pin 24
constexpr unsigned kPollMs = 15, kComboRebootMs = 5000;

struct Knob {
    std::uint8_t address;
    i2c_master_dev_handle_t device;
    bool present;
};
Knob knobs[2] = {{COYOPEDAL_ENCODER_LEFT_ADDRESS, nullptr, false},
                 {COYOPEDAL_ENCODER_RIGHT_ADDRESS, nullptr, false}};

// One page is a pair of parameters. Block 6 is the amp
// (COYOPEDAL_CONTROL_AMP_BLOCK): input, drive, level, bass, mid, treble.
struct Target {
    std::uint8_t block, index;
    const char* block_name;
    const char* name;
};
struct Page {
    Target left, right;
};
constexpr std::uint8_t kAmp = COYOPEDAL_CONTROL_AMP_BLOCK;
constexpr Page kPages[] = {
    {{kAmp, 1, "Amp", "Gain"}, {kAmp, 2, "Amp", "Volume"}},
    {{kAmp, 5, "Amp", "Treble"}, {kAmp, 3, "Amp", "Bass"}},
    {{kAmp, 4, "Amp", "Mid"}, {kAmp, 0, "Amp", "Input"}},
    {{COYOPEDAL_FX_DELAY, 0, "Delay", "Time"}, {COYOPEDAL_FX_DELAY, 1, "Delay", "Feedback"}},
    {{COYOPEDAL_FX_DELAY, 2, "Delay", "Mix"}, {COYOPEDAL_FX_REVERB, 1, "Reverb", "Mix"}},
    {{COYOPEDAL_FX_REVERB, 2, "Reverb", "Decay"}, {COYOPEDAL_FX_REVERB, 3, "Reverb", "Damping"}},
    {{COYOPEDAL_FX_OVERDRIVE, 0, "Drive", "Drive"}, {COYOPEDAL_FX_OVERDRIVE, 2, "Drive", "Level"}},
    {{COYOPEDAL_FX_MODULATION, 0, "Chorus", "Rate"},
     {COYOPEDAL_FX_MODULATION, 1, "Chorus", "Depth"}},
};
constexpr unsigned kPageCount = sizeof kPages / sizeof kPages[0];
constexpr int kAmpStep = 5; // tenths of a dB, as the panel steps it

std::atomic<unsigned> page{0}, revision{0};
std::atomic<bool> any_present{false};
const char* volatile status = "";
std::int64_t status_until = 0;
bool audio{};

void changed() {
    revision.fetch_add(1, std::memory_order_relaxed);
#if !defined(GEA_EMBEDDED_NO_DISPLAY) || !GEA_EMBEDDED_NO_DISPLAY
    s3_v1_ui_wake();
#endif
}

bool write(Knob& k, const std::uint8_t* data, std::size_t length) {
    return i2c_master_transmit(k.device, data, length, 20) == ESP_OK;
}
bool read(Knob& k, std::uint8_t base, std::uint8_t reg, std::uint8_t* out, std::size_t length) {
    const std::uint8_t command[2] = {base, reg};
    if (!write(k, command, sizeof command))
        return false;
    esp_rom_delay_us(300); // the seesaw needs a moment before the read
    return i2c_master_receive(k.device, out, length, 20) == ESP_OK;
}
std::int32_t be32(const std::uint8_t* p) {
    return static_cast<std::int32_t>((std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) |
                                     (std::uint32_t(p[2]) << 8) | p[3]);
}

bool attach(Knob& k) {
    const auto bus = gea::platform::i2c::Bus::primary();
    if (!bus.available())
        return false;
    if (!k.device) {
        i2c_device_config_t config{};
        config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        config.device_address = k.address;
        config.scl_speed_hz = 100000;
        if (i2c_master_bus_add_device(static_cast<i2c_master_bus_handle_t>(bus.nativeHandle()),
                                      &config, &k.device) != ESP_OK)
            return false;
    }
    std::uint8_t id = 0;
    if (!read(k, kStatusBase, kStatusHwId, &id, 1) || id == 0 || id == 0xFF)
        return false;
    const std::uint8_t mask[4] = {std::uint8_t(kButtonMask >> 24), std::uint8_t(kButtonMask >> 16),
                                  std::uint8_t(kButtonMask >> 8), std::uint8_t(kButtonMask)};
    for (const std::uint8_t reg : {kGpioDirClear, kGpioPullEnable, kGpioBulkSet}) {
        const std::uint8_t command[6] = {kGpioBase, reg, mask[0], mask[1], mask[2], mask[3]};
        if (!write(k, command, sizeof command))
            return false;
    }
    // Discard whatever was turned before we looked.
    std::uint8_t delta[4];
    (void)read(k, kEncoderBase, kEncoderDelta, delta, sizeof delta);
    ESP_LOGI(kTag, "encoder at 0x%02x ready (seesaw id 0x%02x)", k.address, id);
    return true;
}
bool pressed(Knob& k) {
    std::uint8_t bits[4];
    return k.present && read(k, kGpioBase, kGpioBulk, bits, sizeof bits) &&
           (std::uint32_t(be32(bits)) & kButtonMask) == 0;
}
int turned(Knob& k) {
    std::uint8_t bytes[4];
    if (!k.present || !read(k, kEncoderBase, kEncoderDelta, bytes, sizeof bytes))
        return 0;
    const int delta = be32(bytes);
    return COYOPEDAL_ENCODER_INVERT ? -delta : delta;
}

int current(const Target& t) {
    if (t.block == kAmp) {
        coyopedal_control_state_t state{};
        coyopedal_ui_control_state(&state);
        return state.amp[t.index];
    }
    return coyopedal_fx_param(static_cast<coyopedal_fx_block_t>(t.block), t.index);
}

void nudge(const Target& t, int detents) {
    // A fast spin covers a range like delay time (20-2000 ms) in a few turns.
    const int steps = detents * (std::abs(detents) >= 3 ? 4 : 1);
    if (t.block == kAmp) {
        (void)coyopedal_ui_control_set_param(t.block, t.index, current(t) + steps * kAmpStep);
    } else {
        const auto block = static_cast<coyopedal_fx_block_t>(t.block);
        const auto* info = coyopedal_fx_param_info(block, t.index);
        if (!info)
            return;
        const int next =
            std::clamp(current(t) + steps * info->step, static_cast<int>(info->minimum),
                       static_cast<int>(info->maximum));
        (void)coyopedal_ui_control_set_param(t.block, t.index, next);
    }
    pedalboard_panel_knobs_activity();
    changed();
}

void show_status(const char* text) {
    status = text;
    status_until = xTaskGetTickCount() + pdMS_TO_TICKS(1500);
    changed();
}

// panel_presets::save() writes NVS, and a flash write needs a task stack in
// internal RAM; the polling task's stack is in PSRAM.
SemaphoreHandle_t save_done{};
bool save_ok{};
void save_task(void*) {
    save_ok = panel_presets::save();
    xSemaphoreGive(save_done);
    vTaskDelete(nullptr);
}
void save_preset() {
    if (!save_done)
        save_done = xSemaphoreCreateBinary();
    if (!save_done ||
        xTaskCreatePinnedToCore(save_task, "knob_save", 4096, nullptr, 4, nullptr, 0) != pdPASS) {
        show_status("Save failed");
        return;
    }
    xSemaphoreTake(save_done, portMAX_DELAY);
    show_status(save_ok ? "Preset saved" : "Save failed");
    ESP_LOGI(kTag, "right click: preset %s", save_ok ? "saved" : "not saved");
}

void poll_task(void*) {
    bool was_down[2]{};
    bool combo = false; // this press involved both buttons; no clicks on release
    TickType_t both_since = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(kPollMs));
        const bool down[2] = {pressed(knobs[0]), pressed(knobs[1])};
        if (down[0] && down[1]) {
            if (!combo) {
                combo = true;
                both_since = xTaskGetTickCount();
                show_status("Hold to restart");
            } else if (xTaskGetTickCount() - both_since >= pdMS_TO_TICKS(kComboRebootMs)) {
                // Keep holding through the restart and the boot check lands
                // in maintenance; let go and it comes back as the pedal.
                ESP_LOGW(kTag, "both knobs held %u ms: restarting", kComboRebootMs);
                show_status("Restarting");
                vTaskDelay(pdMS_TO_TICKS(100));
                coyopedal_mode_button_wait_for_release();
                esp_restart();
            }
        }
        for (unsigned side = 0; side < 2; ++side) {
            const bool released = was_down[side] && !down[side];
            was_down[side] = down[side];
            if (!released || combo || !audio || coyopedal_remote_mode_busy())
                continue;
            if (side == 0) {
                page.store((page.load() + 1) % kPageCount);
                pedalboard_panel_knobs_activity();
                changed();
            } else {
                save_preset();
            }
        }
        if (combo && !down[0] && !down[1]) {
            combo = false;
            show_status("");
        }
        if (status[0] && xTaskGetTickCount() > status_until && !combo) {
            status = "";
            changed();
        }
        if (!audio || coyopedal_remote_mode_busy())
            continue;
        const Page& p = kPages[page.load() % kPageCount];
        if (const int d = turned(knobs[0]))
            nudge(p.left, d);
        if (const int d = turned(knobs[1]))
            nudge(p.right, d);
    }
}
} // namespace

bool coyopedal_encoders_probe_boot_combo(void) {
    // The seesaw boots alongside the ESP32; give it a moment to answer.
    for (unsigned attempt = 0; attempt < 10; ++attempt) {
        for (auto& k : knobs)
            if (!k.present)
                k.present = attach(k);
        if (knobs[0].present && knobs[1].present)
            break;
        vTaskDelay(pdMS_TO_TICKS(30));
    }
    any_present.store(knobs[0].present || knobs[1].present);
    if (!any_present.load()) {
        ESP_LOGW(kTag, "no encoder boards found at 0x%02x / 0x%02x", COYOPEDAL_ENCODER_LEFT_ADDRESS,
                 COYOPEDAL_ENCODER_RIGHT_ADDRESS);
        return false;
    }
    const bool both = pressed(knobs[0]) && pressed(knobs[1]);
    if (both)
        ESP_LOGI(kTag, "both knobs held at boot: maintenance requested");
    return both;
}

void coyopedal_encoders_start(bool audio_mode) {
    audio = audio_mode;
    if (!any_present.load())
        return;
    if (xTaskCreatePinnedToCoreWithCaps(poll_task, "encoders", 4096, nullptr, 3, nullptr, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS)
        ESP_LOGE(kTag, "encoder task could not start");
}

bool coyopedal_encoders_present(void) {
    return any_present.load();
}
unsigned coyopedal_encoders_revision(void) {
    return revision.load(std::memory_order_relaxed);
}
const char* coyopedal_encoders_block(unsigned side) {
    const Page& p = kPages[page.load() % kPageCount];
    return side ? p.right.block_name : p.left.block_name;
}
const char* coyopedal_encoders_name(unsigned side) {
    const Page& p = kPages[page.load() % kPageCount];
    return side ? p.right.name : p.left.name;
}
void coyopedal_encoders_value(unsigned side, char* out, unsigned capacity) {
    const Page& p = kPages[page.load() % kPageCount];
    const Target& t = side ? p.right : p.left;
    const int value = current(t);
    if (t.block == kAmp) {
        std::snprintf(out, capacity, "%+.1f dB", value / 10.0);
        return;
    }
    const auto* info = coyopedal_fx_param_info(static_cast<coyopedal_fx_block_t>(t.block), t.index);
    switch (info ? info->unit : COYOPEDAL_FX_UNIT_PERCENT) {
    case COYOPEDAL_FX_UNIT_DECIBEL_TENTHS:
        std::snprintf(out, capacity, "%.1f dB", value / 10.0);
        break;
    case COYOPEDAL_FX_UNIT_MILLISECONDS:
        std::snprintf(out, capacity, "%d ms", value);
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
    if (t.block != kAmp && !coyopedal_fx_enabled(static_cast<coyopedal_fx_block_t>(t.block)))
        std::strncat(out, " (off)", capacity - std::strlen(out) - 1);
}
void coyopedal_encoders_page_title(char* out, unsigned capacity) {
    std::snprintf(out, capacity, "%u / %u", page.load() % kPageCount + 1, kPageCount);
}
const char* coyopedal_encoders_status(void) {
    return status;
}

#else

bool coyopedal_encoders_probe_boot_combo(void) {
    return false;
}
void coyopedal_encoders_start(bool) {}
bool coyopedal_encoders_present(void) {
    return false;
}
unsigned coyopedal_encoders_revision(void) {
    return 0;
}
const char* coyopedal_encoders_block(unsigned) {
    return "";
}
const char* coyopedal_encoders_name(unsigned) {
    return "";
}
void coyopedal_encoders_value(unsigned, char* out, unsigned capacity) {
    if (capacity)
        out[0] = 0;
}
void coyopedal_encoders_page_title(char* out, unsigned capacity) {
    if (capacity)
        out[0] = 0;
}
const char* coyopedal_encoders_status(void) {
    return "";
}

#endif
