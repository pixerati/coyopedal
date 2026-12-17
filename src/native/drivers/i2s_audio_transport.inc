// I2S audio transport: an alternative to the USB audio host for boards with an
// external I2S ADC (and DAC) wired to GPIOs instead of a USB interface.
//
// Included inside usb_audio.cpp's anonymous namespace when COYOPEDAL_AUDIO_I2S
// is set, so it feeds the same input ring and drains the same output ring as
// the USB callbacks do. Everything downstream (stage A/B, the effects, the
// tuner, the diagnostics) is unchanged.
//
// Clocking. The ADC is the I2S clock master: it drives BCLK and LRCK and the
// ESP32-S3 receives and transmits as a slave on the same bus, so capture and
// playback cannot drift apart. A DAC on the bus also runs as a slave from the
// same BCLK/LRCK. Many I2S ADC modules (the WM8782 boards with a 24.576 MHz
// oscillator among them) can only be masters at 96 or 192 kHz, while the NAM
// engine runs at 48 kHz. COYOPEDAL_I2S_RATE_RATIO=2 resamples: capture is
// decimated 96 -> 48 kHz and playback interpolated 48 -> 96 kHz with a
// half-band FIR. A master clocked at 48 kHz uses COYOPEDAL_I2S_RATE_RATIO=1.
//
// Format: Philips I2S, two 32-bit slots per frame (BCLK = 64 fs), which is what
// a 24-bit ADC in I2S mode and a PCM5102A-class DAC both use.

#ifndef COYOPEDAL_I2S_RATE_RATIO
#define COYOPEDAL_I2S_RATE_RATIO 2
#endif
// 0 = left (tip of a TRS jack, where a mono guitar cable lands), 1 = right,
// 2 = average of both.
#ifndef COYOPEDAL_I2S_INPUT_CHANNEL
#define COYOPEDAL_I2S_INPUT_CHANNEL 0
#endif
#ifndef COYOPEDAL_I2S_PORT
#define COYOPEDAL_I2S_PORT 0
#endif
#if !defined(COYOPEDAL_I2S_BCLK_GPIO) || !defined(COYOPEDAL_I2S_WS_GPIO) ||                        \
    !defined(COYOPEDAL_I2S_DIN_GPIO) || !defined(COYOPEDAL_I2S_DOUT_GPIO)
#error "COYOPEDAL_AUDIO_I2S needs COYOPEDAL_I2S_BCLK_GPIO, _WS_GPIO, _DIN_GPIO and _DOUT_GPIO"
#endif
static_assert(COYOPEDAL_I2S_RATE_RATIO == 1 || COYOPEDAL_I2S_RATE_RATIO == 2,
              "COYOPEDAL_I2S_RATE_RATIO must be 1 (48 kHz bus) or 2 (96 kHz bus)");

constexpr std::size_t kI2sRatio = COYOPEDAL_I2S_RATE_RATIO;
constexpr std::uint32_t kI2sBusRate = kSampleRate * kI2sRatio;
// One millisecond of engine-rate audio per transfer, like a USB packet.
constexpr std::size_t kI2sEngineFrames = kFramesPerPacket;
constexpr std::size_t kI2sBusFrames = kI2sEngineFrames * kI2sRatio;
constexpr UBaseType_t kI2sPriority = kUsbPriority;
// The output ring is held near one DSP block plus one transfer; anything more
// is latency left over from a stall and is shed in one step.
constexpr std::size_t kI2sOutputTargetFrames = COYOPEDAL_PEDAL_BLOCK_FRAMES + kI2sEngineFrames;
constexpr std::size_t kI2sOutputHighWaterFrames =
    kI2sOutputTargetFrames + 2U * COYOPEDAL_PEDAL_BLOCK_FRAMES;

i2s_chan_handle_t i2s_tx_handle{};
i2s_chan_handle_t i2s_rx_handle{};

// Half-band low-pass for the 2x resamplers, cut at a quarter of the bus rate
// (24 kHz at 96 kHz). A Blackman-windowed sinc: every second tap except the
// centre is zero, so only the centre and one side of the odd offsets are kept.
constexpr std::size_t kHalfbandTaps = 47; // centre index 23 is odd
constexpr std::size_t kHalfbandCentre = (kHalfbandTaps - 1U) / 2U;
constexpr std::size_t kHalfbandSideTaps = (kHalfbandCentre + 1U) / 2U; // 12
static_assert(kHalfbandCentre % 2U == 1U);
float halfband_centre{0.5F};
float halfband_side[kHalfbandSideTaps]{}; // h[c - (2k+1)] == h[c + (2k+1)]

void init_halfband() noexcept {
    constexpr double kPi = 3.14159265358979323846;
    double side[kHalfbandSideTaps]{};
    double sum = 0.5;
    for (std::size_t k = 0; k < kHalfbandSideTaps; ++k) {
        const double offset = static_cast<double>(2U * k + 1U);
        const double sinc = std::sin(kPi * offset / 2.0) / (kPi * offset);
        const double n = static_cast<double>(kHalfbandCentre) + offset;
        const double window = 0.42 - 0.5 * std::cos(2.0 * kPi * n / (kHalfbandTaps - 1U)) +
                              0.08 * std::cos(4.0 * kPi * n / (kHalfbandTaps - 1U));
        side[k] = sinc * window;
        sum += 2.0 * side[k];
    }
    // Unity gain at DC.
    halfband_centre = static_cast<float>(0.5 / sum);
    for (std::size_t k = 0; k < kHalfbandSideTaps; ++k) {
        halfband_side[k] = static_cast<float>(side[k] / sum);
    }
}

// 2:1 decimator. The last kHalfbandTaps input samples sit in a doubled buffer
// so the filter is one contiguous, symmetric dot product per output sample.
struct HalfbandDecimator {
    float history[2U * kHalfbandTaps]{};
    std::size_t position{};

    IRAM_ATTR float push_pair(const float first, const float second) noexcept {
        push(first);
        push(second);
        const float* const window = history + position; // oldest .. newest
        float accumulator = halfband_centre * window[kHalfbandCentre];
        for (std::size_t k = 0; k < kHalfbandSideTaps; ++k) {
            const std::size_t offset = 2U * k + 1U;
            accumulator += halfband_side[k] *
                           (window[kHalfbandCentre - offset] + window[kHalfbandCentre + offset]);
        }
        return accumulator;
    }

  private:
    IRAM_ATTR void push(const float sample) noexcept {
        history[position] = sample;
        history[position + kHalfbandTaps] = sample;
        position = position + 1U == kHalfbandTaps ? 0U : position + 1U;
    }
};

// 1:2 interpolator: zero-stuffing followed by the same half-band filter (gain
// 2), evaluated as its two polyphase branches. With an odd centre index one
// branch is the side taps (the new in-between sample) and the other is the
// centre tap alone (a delayed copy of an input sample).
struct HalfbandInterpolator {
    static constexpr std::size_t kHistory = 2U * kHalfbandSideTaps; // 24 input samples
    float history[2U * kHistory]{};
    std::size_t position{};

    // Produces two output samples, in time order, for one input sample.
    IRAM_ATTR void push(const float sample, float& first, float& second) noexcept {
        history[position] = sample;
        history[position + kHistory] = sample;
        position = position + 1U == kHistory ? 0U : position + 1U;
        const float* const window = history + position; // oldest .. newest
        // window[S] is the input sample S-1 places before the newest; the side
        // branch interpolates between window[S - 1] and window[S].
        constexpr std::size_t kS = kHalfbandSideTaps;
        float accumulator = 0.0F;
        for (std::size_t k = 0; k < kS; ++k) {
            accumulator += halfband_side[k] * (window[kS + k] + window[kS - 1U - k]);
        }
        first = 2.0F * accumulator;
        second = 2.0F * halfband_centre * window[kS];
    }
};

HalfbandDecimator i2s_decimator{};
HalfbandInterpolator i2s_interpolator_left{};
HalfbandInterpolator i2s_interpolator_right{};

// DMA-side buffers: interleaved 32-bit stereo at the bus rate.
alignas(16) std::int32_t i2s_rx_buffer[kI2sBusFrames * 2U]{};
alignas(16) std::int32_t i2s_tx_buffer[kI2sBusFrames * 2U]{};
alignas(16) std::uint64_t i2s_out_frames[kI2sEngineFrames]{};

IRAM_ATTR void i2s_capture(const std::size_t bus_frames) noexcept {
    constexpr float kScale = 1.0F / 2147483648.0F;
    const bool paused = model_load_pause.load(std::memory_order_acquire);
    const bool account_audio = !paused && diagnostic_accounting_active();
    const bool levels = capture_output_levels.load(std::memory_order_relaxed);
    std::array<float, kI2sEngineFrames> samples{};
    float peak_left = 0.0F;
    float peak_right = 0.0F;
    std::size_t frames = 0U;
    const auto mono = [&](const std::size_t bus_frame) noexcept {
        const float left = static_cast<float>(i2s_rx_buffer[2U * bus_frame]) * kScale;
        const float right = static_cast<float>(i2s_rx_buffer[2U * bus_frame + 1U]) * kScale;
        if (levels) {
            peak_left = std::max(peak_left, std::fabs(left));
            peak_right = std::max(peak_right, std::fabs(right));
        }
#if COYOPEDAL_I2S_INPUT_CHANNEL == 0
        return left;
#elif COYOPEDAL_I2S_INPUT_CHANNEL == 1
        return right;
#else
        return 0.5F * (left + right);
#endif
    };
    if constexpr (kI2sRatio == 2U) {
        for (std::size_t bus_frame = 0; bus_frame + 1U < bus_frames; bus_frame += 2U) {
            const float first = mono(bus_frame);
            const float second = mono(bus_frame + 1U);
            samples[frames++] = i2s_decimator.push_pair(first, second);
        }
    } else {
        for (std::size_t bus_frame = 0; bus_frame < bus_frames; ++bus_frame) {
            samples[frames++] = mono(bus_frame);
        }
    }
    if (levels) {
        record_peak(input_channel_peak_bits[0], peak_left);
        record_peak(input_channel_peak_bits[1], peak_right);
    }
    if (paused) {
        return;
    }
    if (account_audio) {
        captured_frames += frames;
    }
    std::size_t input_frames_after = 0U;
    const std::size_t pushed = input_ring.push_some(samples.data(), frames, &input_frames_after);
    if (account_audio && pushed != frames) {
        input_dropped_frames.fetch_add(static_cast<std::uint32_t>(frames - pushed),
                                       std::memory_order_relaxed);
    }
    if (pushed != 0U && input_frames_after >= COYOPEDAL_PEDAL_BLOCK_FRAMES) {
        xTaskNotifyGive(stage_a_handle);
    }
}

IRAM_ATTR void i2s_fill_playback() noexcept {
    const bool paused = model_load_pause.load(std::memory_order_acquire);
    const bool account_audio = !paused && diagnostic_accounting_active();
    const std::size_t available = output_ring.available();
    if (available > kI2sOutputHighWaterFrames) {
        const std::size_t shed = output_ring.discard(available - kI2sOutputTargetFrames);
        if (account_audio) {
            trimmed_frames += shed;
        }
    }
    const std::size_t popped = output_ring.pop_some(i2s_out_frames, kI2sEngineFrames);
    if (popped < kI2sEngineFrames) {
        std::fill(i2s_out_frames + popped, i2s_out_frames + kI2sEngineFrames, 0U);
    }
    if (account_audio) {
        played_frames += popped;
        silent_frames += kI2sEngineFrames - popped;
    }
    if constexpr (kI2sRatio == 2U) {
        constexpr float kToFloat = 1.0F / 2147483648.0F;
        const auto to_int = [](const float value) noexcept {
            const float clamped = std::clamp(value, -1.0F, 0.99999994F);
            return static_cast<std::int32_t>(clamped * 2147483648.0F);
        };
        for (std::size_t frame = 0; frame < kI2sEngineFrames; ++frame) {
            const float left =
                static_cast<float>(static_cast<std::int32_t>(i2s_out_frames[frame])) * kToFloat;
            const float right =
                static_cast<float>(static_cast<std::int32_t>(i2s_out_frames[frame] >> 32U)) *
                kToFloat;
            float left_a{}, left_b{}, right_a{}, right_b{};
            i2s_interpolator_left.push(left, left_a, left_b);
            i2s_interpolator_right.push(right, right_a, right_b);
            i2s_tx_buffer[4U * frame + 0U] = to_int(left_a);
            i2s_tx_buffer[4U * frame + 1U] = to_int(right_a);
            i2s_tx_buffer[4U * frame + 2U] = to_int(left_b);
            i2s_tx_buffer[4U * frame + 3U] = to_int(right_b);
        }
    } else {
        // The ring already holds left/right 32-bit slots, in I2S order.
        std::memcpy(i2s_tx_buffer, i2s_out_frames, sizeof i2s_out_frames);
    }
}

IRAM_ATTR void i2s_transport_task(void*) noexcept {
    constexpr std::size_t kBytes = sizeof i2s_rx_buffer;
    connected.store(true, std::memory_order_relaxed);
    bool reported = false;
    while (true) {
        std::size_t received = 0U;
        const esp_err_t read_result =
            i2s_channel_read(i2s_rx_handle, i2s_rx_buffer, kBytes, &received, pdMS_TO_TICKS(100));
        if (read_result == ESP_ERR_TIMEOUT) {
            // No BCLK/LRCK from the ADC: wrong wiring, no power on the module,
            // or the module jumpered for slave mode.
            if (!reported) {
                ESP_LOGW(kTag,
                         "I2S: no clock from the ADC on BCLK=%d WS=%d; check wiring and power",
                         COYOPEDAL_I2S_BCLK_GPIO, COYOPEDAL_I2S_WS_GPIO);
                reported = true;
            }
            ++transfer_errors;
            continue;
        }
        if (read_result != ESP_OK) {
            ++transfer_errors;
            continue;
        }
        if (reported) {
            ESP_LOGI(kTag, "I2S: ADC clock present");
            reported = false;
        }
        const bool collect_cycles = cycle_telemetry_enabled.load(std::memory_order_relaxed);
        const std::uint32_t start = collect_cycles ? esp_cpu_get_cycle_count() : 0U;
        i2s_capture(received / (2U * sizeof(std::int32_t)));
        i2s_fill_playback();
        if (collect_cycles) {
            usb_capture_callback_cycles.fetch_add(esp_cpu_get_cycle_count() - start,
                                                  std::memory_order_relaxed);
            usb_capture_callback_count.fetch_add(1U, std::memory_order_relaxed);
        }
        std::size_t written = 0U;
        if (i2s_channel_write(i2s_tx_handle, i2s_tx_buffer, sizeof i2s_tx_buffer, &written,
                              pdMS_TO_TICKS(20)) != ESP_OK) {
            ++transfer_errors;
        }
    }
}

bool i2s_transport_start() noexcept {
    init_halfband();

    i2s_chan_config_t channel =
        I2S_CHANNEL_DEFAULT_CONFIG(COYOPEDAL_I2S_PORT == 0 ? I2S_NUM_0 : I2S_NUM_1, I2S_ROLE_SLAVE);
    // Four 1 ms descriptors each way: enough slack for a stage-A preemption
    // without adding more than a few milliseconds of latency.
    channel.dma_desc_num = 4;
    channel.dma_frame_num = static_cast<std::uint32_t>(kI2sBusFrames);
    // A TX underrun replays a cleared buffer (silence), not stale audio.
    channel.auto_clear_after_cb = true;
    esp_err_t result = i2s_new_channel(&channel, &i2s_tx_handle, &i2s_rx_handle);
    if (result != ESP_OK) {
        ESP_LOGE(kTag, "I2S: could not allocate channels: %s", esp_err_to_name(result));
        return false;
    }
    i2s_std_config_t config{};
    config.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(kI2sBusRate);
    config.slot_cfg =
        I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO);
    config.gpio_cfg.mclk = I2S_GPIO_UNUSED;
    config.gpio_cfg.bclk = static_cast<gpio_num_t>(COYOPEDAL_I2S_BCLK_GPIO);
    config.gpio_cfg.ws = static_cast<gpio_num_t>(COYOPEDAL_I2S_WS_GPIO);
    config.gpio_cfg.dout = static_cast<gpio_num_t>(COYOPEDAL_I2S_DOUT_GPIO);
    config.gpio_cfg.din = static_cast<gpio_num_t>(COYOPEDAL_I2S_DIN_GPIO);
    if ((result = i2s_channel_init_std_mode(i2s_rx_handle, &config)) != ESP_OK ||
        (result = i2s_channel_init_std_mode(i2s_tx_handle, &config)) != ESP_OK) {
        ESP_LOGE(kTag, "I2S: could not configure standard mode: %s", esp_err_to_name(result));
        return false;
    }
    // Start playback from silence so the DAC sees a clean stream before the
    // first processed block arrives.
    std::size_t loaded = 0U;
    (void)i2s_channel_preload_data(i2s_tx_handle, i2s_tx_buffer, sizeof i2s_tx_buffer, &loaded);
    if ((result = i2s_channel_enable(i2s_tx_handle)) != ESP_OK ||
        (result = i2s_channel_enable(i2s_rx_handle)) != ESP_OK) {
        ESP_LOGE(kTag, "I2S: could not enable channels: %s", esp_err_to_name(result));
        return false;
    }
    transport_supported = true;
    device_present = true;
    audio_protocol = AudioProtocol::None;
    ESP_LOGI(
        kTag,
        "I2S slave transport: bus %u Hz (engine %u Hz), BCLK=%d WS=%d DIN=%d DOUT=%d, input %s",
        static_cast<unsigned>(kI2sBusRate), static_cast<unsigned>(kSampleRate),
        COYOPEDAL_I2S_BCLK_GPIO, COYOPEDAL_I2S_WS_GPIO, COYOPEDAL_I2S_DIN_GPIO,
        COYOPEDAL_I2S_DOUT_GPIO,
        COYOPEDAL_I2S_INPUT_CHANNEL == 0   ? "left"
        : COYOPEDAL_I2S_INPUT_CHANNEL == 1 ? "right"
                                           : "left+right");
    // Internal stack: the task runs from IRAM and touches DMA buffers only.
    if (xTaskCreatePinnedToCore(i2s_transport_task, "i2s_audio", 4096, nullptr, kI2sPriority,
                                nullptr, kUsbCore) != pdPASS) {
        ESP_LOGE(kTag, "I2S: could not create transport task");
        return false;
    }
    return true;
}
