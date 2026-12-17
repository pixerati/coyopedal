// Battery soft latch and voltage estimate for the ESP32-S3-Touch-LCD-1.69.
//
// SYS_EN (GPIO41) holds the battery path on through Q5/T2 after the PWR key is
// released; it must be driven high early in boot or the board switches off
// when running from the LiPo. BAT_ADC (GPIO1, ADC1 channel 0) sees the battery
// through a 200k/100k divider, so Vbat = 3 * Vadc. The ETA6098 charger's STAT
// pin is not wired to the ESP32, so charging state is unknown.
#include "power.h"
#include "board.h"
#include <algorithm>
#include <mutex>
#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_log.h"

namespace gea::platform::power {
namespace {
constexpr const char* kTag = "lcd169_power";
std::mutex mutex;
adc_oneshot_unit_handle_t adc = nullptr;
adc_cali_handle_t calibration = nullptr;
bool ready = false;
} // namespace
bool Power::init() {
    std::lock_guard<std::mutex> lock(mutex);
    if (ready)
        return true;
    gpio_config_t output{};
    output.mode = GPIO_MODE_OUTPUT;
    output.pin_bit_mask = 1ULL << board::power.enable;
    if (gpio_config(&output) != ESP_OK || gpio_set_level(board::power.enable, 1) != ESP_OK)
        return false;
    adc_oneshot_unit_init_cfg_t unit{};
    unit.unit_id = ADC_UNIT_1;
    if (!adc && adc_oneshot_new_unit(&unit, &adc) != ESP_OK)
        return false;
    adc_oneshot_chan_cfg_t channel{};
    channel.atten = ADC_ATTEN_DB_12;
    channel.bitwidth = ADC_BITWIDTH_DEFAULT;
    if (adc_oneshot_config_channel(adc, ADC_CHANNEL_0, &channel) != ESP_OK)
        return false;
    adc_cali_curve_fitting_config_t cal{};
    cal.unit_id = ADC_UNIT_1;
    cal.chan = ADC_CHANNEL_0;
    cal.atten = ADC_ATTEN_DB_12;
    cal.bitwidth = ADC_BITWIDTH_DEFAULT;
    if (adc_cali_create_scheme_curve_fitting(&cal, &calibration) != ESP_OK) {
        calibration = nullptr;
        ESP_LOGW(kTag, "ADC calibration unavailable; battery percentage unknown");
    }
    ready = true;
    return true;
}
int Power::batteryPercent() {
    if (!init())
        return -1;
    std::lock_guard<std::mutex> lock(mutex);
    if (!calibration)
        return -1;
    int total = 0;
    for (int i = 0; i < 8; ++i) {
        int raw = 0;
        if (adc_oneshot_read(adc, ADC_CHANNEL_0, &raw) != ESP_OK)
            return -1;
        total += raw;
    }
    int mv = 0;
    if (adc_cali_raw_to_voltage(calibration, total / 8, &mv) != ESP_OK)
        return -1;
    mv *= 3;
    // A voltage estimate only: 3.3 V empty, 4.2 V full.
    return std::clamp((mv - 3300) * 100 / 900, 0, 100);
}
bool Power::charging() {
    return false;
}
} // namespace gea::platform::power
