#pragma once
#include "driver/gpio.h"
#include "driver/spi_master.h"

// Waveshare ESP32-S3-Touch-LCD-1.69 (schematic V2.1, and the vendor examples in
// github.com/waveshareteam/ESP32-S3-Touch-LCD-1.69).
//
//   LCD    ST7789V2 240x280 on SPI2: SCLK 6, MOSI 7, CS 5, DC 4, RST 8, BL 15
//   Touch  CST816T on the shared I2C bus: RST 13, INT 14
//   I2C    SDA 11, SCL 10 (CST816T 0x15, QMI8658 0x6B, PCF85063 0x51)
//   Power  SYS_EN 41 (battery soft latch, drive high to stay on),
//          SYS_OUT 40 (PWR key, active low), BAT_ADC 1 (200k/100k divider)
//   Buzzer 42; BOOT 0
//
// Free on the 11-pin edge header: GPIO2, GPIO3, GPIO17, GPIO18, U0TXD (43),
// U0RXD (44). CoyoPedal uses 2/3/17/18 for the I2S audio bus.
//
// The board has no SD card slot and no audio codec.
namespace gea::platform::board {
struct I2cBusConfig {
    gpio_num_t sda, scl;
};
struct St7789DisplayConfig {
    spi_host_device_t spiHost;
    gpio_num_t mosi, sclk, cs, dc, reset, backlight;
};
struct TouchConfig {
    gpio_num_t reset, interrupt;
    bool swapXy = false, mirrorX = false, mirrorY = false;
};
struct ButtonConfig {
    gpio_num_t boot, power;
};
struct PowerConfig {
    gpio_num_t enable, charging, adc;
};
class WaveshareTouchLcd169 {
  public:
    static constexpr I2cBusConfig i2c{GPIO_NUM_11, GPIO_NUM_10};
    static constexpr St7789DisplayConfig display{SPI2_HOST,  GPIO_NUM_7, GPIO_NUM_6, GPIO_NUM_5,
                                                 GPIO_NUM_4, GPIO_NUM_8, GPIO_NUM_15};
    static constexpr TouchConfig touch{GPIO_NUM_13, GPIO_NUM_14};
    static constexpr ButtonConfig buttons{GPIO_NUM_0, GPIO_NUM_40};
    // The ETA6098 charger's STAT pin is not routed to a GPIO on this board.
    static constexpr PowerConfig power{GPIO_NUM_41, GPIO_NUM_NC, GPIO_NUM_1};
};
using Board = WaveshareTouchLcd169;
inline constexpr auto i2c = Board::i2c;
inline constexpr auto display = Board::display;
inline constexpr auto touch = Board::touch;
inline constexpr auto buttons = Board::buttons;
inline constexpr auto power = Board::power;
} // namespace gea::platform::board
