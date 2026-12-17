// PWR key (SYS_OUT, GPIO40, active low). Holding it for two seconds releases
// the battery soft latch (SYS_EN, GPIO41), which switches the board off when it
// runs from the LiPo. On USB power the board stays on. BOOT (GPIO0) is not
// handled here: CoyoPedal uses it as the footswitch.
#include "buttons.h"

#include "board.h"

#include <cstdint>

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"

namespace gea::platform::waveshare_lcd169::buttons {

namespace {

constexpr const char* kTag = "lcd169_buttons";
constexpr gpio_num_t kPowerPin = gea::platform::board::buttons.power;
constexpr int kPollMs = 50;
constexpr std::int64_t kPowerOffHoldUs = 2000000;
constexpr std::uint32_t kTaskStackBytes = 2048;
constexpr UBaseType_t kTaskPriority = 2;

void buttonsTask(void*) {
    // The key is usually still held from the press that powered the board on;
    // wait for its release before watching for a power-off hold.
    while (gpio_get_level(kPowerPin) == 0)
        vTaskDelay(pdMS_TO_TICKS(kPollMs));
    std::int64_t pressedAt = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(kPollMs));
        const bool pressed = gpio_get_level(kPowerPin) == 0;
        if (!pressed) {
            pressedAt = 0;
            continue;
        }
        const std::int64_t now = esp_timer_get_time();
        if (pressedAt == 0)
            pressedAt = now;
        if (now - pressedAt >= kPowerOffHoldUs) {
            ESP_LOGI(kTag, "PWR held; releasing battery latch");
            gpio_set_level(gea::platform::board::power.enable, 0);
        }
    }
}

} // namespace

void startButtonsTask() {
    gpio_config_t conf = {};
    conf.intr_type = GPIO_INTR_DISABLE;
    conf.mode = GPIO_MODE_INPUT;
    conf.pin_bit_mask = 1ULL << kPowerPin;
    conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
    conf.pull_up_en = GPIO_PULLUP_ENABLE;
    ESP_ERROR_CHECK_WITHOUT_ABORT(gpio_config(&conf));

    // PSRAM stack: the task only polls a pin.
    if (xTaskCreatePinnedToCoreWithCaps(buttonsTask, "lcd169_pwr", kTaskStackBytes, nullptr,
                                        kTaskPriority, nullptr, 1,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGE(kTag, "failed to start PWR key task");
    }
}

} // namespace gea::platform::waveshare_lcd169::buttons
