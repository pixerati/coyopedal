// The desktop app's audition engine: the pedal's own DSP, built for WebAssembly
// without threads so it can run inside an AudioWorklet (and in a Worker, for
// preparing a model, which takes seconds).
//
// Everything that shapes the sound is the firmware's code, unchanged:
// src/audio/processor.cpp and the A2-Full engine for the amp,
// src/audio/effects.cpp for the pedals, src/native/storage/nam_json.cpp for
// reading a .nam. The one thing written here is the block order, copied from
// web/pedal_audio.cpp (which copies usb_audio.cpp), and the amp gain mapping,
// copied from src/native/ui/controls.c. A capture auditioned here is the
// capture the pedal will play.
//
// No cabinet IR: Damian's board has no SD card for IR files, and A2 captures
// on TONE3000 are mostly full-rig (amp + cab).

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>

#include "audio/effects.h"
#include "audio/processor.hpp"
#include "nam_json.h"

#define EXPORT extern "C" __attribute__((used, visibility("default")))

namespace {
using Model = coyopedal::pedal::Processor::Model;
constexpr std::size_t kBlock = COYOPEDAL_PEDAL_BLOCK_FRAMES;
constexpr std::size_t kDelaySamples = 48000U * 2U + 4U;

coyopedal::pedal::Processor g_engine;
coyopedal::pedal::Processor::BlockScratch g_scratch;
bool g_ready{};
bool g_amp_on{true};
bool g_engaged{true};
char g_error[160]{};
int16_t g_amp[6] = {20, 85, -30, 0, 0, 0}; // controls.c initial values

constexpr float kGainStep = 1.05925372F; // half a decibel, as controls.c steps
float gain_from_tenths(int tenths) {
    int steps = tenths / 5;
    float gain = 1.0F;
    for (; steps > 0; --steps)
        gain *= kGainStep;
    for (; steps < 0; ++steps)
        gain /= kGainStep;
    return gain;
}

void apply_amp() {
    g_engine.set_controls(gain_from_tenths(g_amp[0] + g_amp[1]), gain_from_tenths(g_amp[2]),
                          g_amp[3] * 0.1F, g_amp[4] * 0.1F, g_amp[5] * 0.1F);
}

void block(float* mono, float* right, bool& stereo) {
    stereo = false;
    if (!g_engaged)
        return;
    const unsigned snapshot = coyopedal_fx_chain_snapshot();
    if (coyopedal_fx_pre_mask(snapshot))
        coyopedal_fx_process_pre_masked(mono, kBlock, snapshot);
    if (g_amp_on && g_engine.model_loaded()) {
        if (g_engine.begin_block(mono, kBlock, g_scratch)) {
            g_engine.process_layers(g_scratch, 0, coyopedal::pedal::Processor::kStagedLayerCount);
            g_engine.finish_block(g_scratch, mono);
        }
    }
    if (coyopedal_fx_post_mask(snapshot))
        coyopedal_fx_process_delay_masked(mono, kBlock, snapshot);
    if (snapshot & (1U << COYOPEDAL_FX_REVERB)) {
        coyopedal_fx_process_reverb_stereo_masked(mono, right, kBlock, snapshot);
        stereo = true;
    }
}
} // namespace

// The engine's arena allocator, as web/pedal_audio.cpp provides it.
extern "C" bool coyopedal_nam_internal_batch(const std::size_t count, const std::size_t* sizes,
                                             void** blocks) {
    for (std::size_t i = 0; i < count; ++i) {
        blocks[i] = std::calloc(1, sizes[i]);
        if (!blocks[i]) {
            for (std::size_t j = 0; j < i; ++j) {
                std::free(blocks[j]);
                blocks[j] = nullptr;
            }
            return false;
        }
    }
    return true;
}

EXPORT void* au_malloc(std::size_t bytes) {
    return std::malloc(bytes);
}
EXPORT void au_free(void* p) {
    std::free(p);
}
EXPORT const char* au_error() {
    return g_error;
}
EXPORT int au_block_frames() {
    return static_cast<int>(kBlock);
}
EXPORT int au_prepared_bytes() {
    return static_cast<int>(Model::kPreparedFileSize);
}

EXPORT int au_init() {
    if (g_ready)
        return 1;
    const std::size_t state = coyopedal_fx_reverb_state_size();
    if (state && !coyopedal_fx_reverb_attach(std::calloc(1, state), state))
        return 0;
    for (std::size_t line = 0; line < coyopedal_fx_reverb_line_count(); ++line) {
        const std::size_t bytes = coyopedal_fx_reverb_line_state_size(line);
        if (bytes && !coyopedal_fx_reverb_line_attach(line, std::calloc(1, bytes), bytes))
            return 0;
    }
    const std::size_t predelay = coyopedal_fx_reverb_predelay_state_size();
    if (predelay && !coyopedal_fx_reverb_predelay_attach(std::calloc(1, predelay), predelay))
        return 0;
    coyopedal_fx_init();
    auto* line = static_cast<float*>(std::calloc(kDelaySamples, sizeof(float)));
    (void)coyopedal_fx_delay_attach(line, kDelaySamples);
    for (int b = 0; b < COYOPEDAL_FX_BLOCK_COUNT; ++b)
        coyopedal_fx_set_enabled(static_cast<coyopedal_fx_block_t>(b), false);
    apply_amp();
    g_ready = true;
    return 1;
}

// .nam JSON -> the prepared image the pedal stores: parse, then the same
// fixed-point tuning the board runs on import. Slow (seconds): call it in a
// Worker, never in the audio thread. Returns the image size, or 0 with
// au_error() set.
EXPORT int au_prepare(const char* json, int length, std::uint8_t* out, int capacity) {
    g_error[0] = 0;
    if (capacity < static_cast<int>(Model::kPreparedFileSize)) {
        std::snprintf(g_error, sizeof g_error, "output buffer too small");
        return 0;
    }
    if (!pedalboard_parse_nam(json, static_cast<std::size_t>(length), out,
                              static_cast<std::size_t>(capacity), g_error, sizeof g_error))
        return 0;
    Model::TuningOptions options;
    options.max_trials = 96;
    options.probe_gain = 1.0F;
    options.target_peak = 0.001;
    Model::TuningReport report;
    if (!Model::prepare_tuned(out, Model::kFileSize, out + Model::kFileSize, options, report,
                              g_error, sizeof g_error) ||
        !Model::validate_prepared(out, Model::kPreparedFileSize)) {
        if (!g_error[0])
            std::snprintf(g_error, sizeof g_error, "tuning failed");
        return 0;
    }
    return static_cast<int>(Model::kPreparedFileSize);
}

// Only checks that the pedal could run it, without tuning: cheap enough for a
// search result list.
EXPORT int au_check(const char* json, int length, std::uint8_t* scratch, int capacity) {
    g_error[0] = 0;
    return pedalboard_parse_nam(json, static_cast<std::size_t>(length), scratch,
                                static_cast<std::size_t>(capacity), g_error, sizeof g_error)
               ? 1
               : 0;
}

EXPORT int au_load(const std::uint8_t* prepared, int length) {
    if (!au_init())
        return 0;
    g_error[0] = 0;
    return g_engine.load_namb(prepared, static_cast<std::size_t>(length), g_error, sizeof g_error)
               ? 1
               : 0;
}

EXPORT void au_set_param(int block_id, int index, int value) {
    coyopedal_fx_set_param(static_cast<coyopedal_fx_block_t>(block_id),
                           static_cast<std::uint8_t>(index), static_cast<std::int16_t>(value));
}
EXPORT void au_set_enabled(int block_id, int on) {
    coyopedal_fx_set_enabled(static_cast<coyopedal_fx_block_t>(block_id), on != 0);
}
EXPORT void au_set_route(std::uint32_t route) {
    coyopedal_fx_set_route(route);
}
// Amp: input, drive, level, bass, mid, treble in tenths of a dB (the pedal's
// own ranges), plus presence.
EXPORT void au_set_amp(int index, int value) {
    if (index == 6) {
        g_engine.set_presence(std::clamp(value, -120, 120) * 0.1F);
        return;
    }
    if (index < 0 || index > 5)
        return;
    static const int lo[6] = {-120, 0, -180, -120, -120, -120};
    static const int hi[6] = {120, 180, 60, 120, 120, 120};
    g_amp[index] = static_cast<int16_t>(std::clamp(value, lo[index], hi[index]));
    apply_amp();
}
EXPORT void au_set_amp_on(int on) {
    g_amp_on = on != 0;
}
EXPORT void au_set_engaged(int on) {
    g_engaged = on != 0;
}

// Mono in, stereo out, any multiple of the block size (a render quantum is 128).
EXPORT void au_process(const float* input, float* left, float* right, int frames) {
    static float mono[kBlock], side[kBlock];
    for (int at = 0; at + static_cast<int>(kBlock) <= frames; at += kBlock) {
        std::memcpy(mono, input + at, sizeof mono);
        bool stereo = false;
        if (g_ready)
            block(mono, side, stereo);
        std::memcpy(left + at, mono, sizeof mono);
        std::memcpy(right + at, stereo ? side : mono, sizeof mono);
    }
}
