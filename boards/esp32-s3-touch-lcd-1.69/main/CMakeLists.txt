set(GEA_EMBEDDED_TARGET_MAIN_DIR "${CMAKE_CURRENT_LIST_DIR}")
set(GEA_EMBEDDED_TARGET_CPP_BOARD "esp32-s3-touch-lcd-1.69")
# The glass is 240x280 portrait; CoyoPedal runs it in landscape (280x240) and rotates on flush.
# These values must equal the app's gea.defines for this board: this family passes them to the
# framework component as well, and two different values for one macro fail the build.
set(GEA_EMBEDDED_TARGET_DISPLAY_WIDTH 280)
set(GEA_EMBEDDED_TARGET_DISPLAY_HEIGHT 240)
set(GEA_EMBEDDED_TARGET_DISPLAY_NATIVE_WIDTH 240)
set(GEA_EMBEDDED_TARGET_DISPLAY_NATIVE_HEIGHT 280)
set(GEA_EMBEDDED_TARGET_CSS_DEVICE_PIXEL_RATIO "1.0")
set(GEA_EMBEDDED_TARGET_DISPLAY_MONOCHROME 0)
set(GEA_EMBEDDED_TARGET_PIXEL_PANEL_ENDIAN 1)
set(GEA_EMBEDDED_TARGET_IMU_SOURCE
    "${CMAKE_CURRENT_LIST_DIR}/../../esp32/chip_bindings/imu/qmi8658.cpp")
set(GEA_EMBEDDED_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../..")
cmake_path(ABSOLUTE_PATH GEA_EMBEDDED_ROOT NORMALIZE)
include("${CMAKE_CURRENT_LIST_DIR}/../../esp32/gea_framework.cmake")
# No codec on this board: Gea's audio API gets the no-op backend.
set(GEA_EMBEDDED_TARGET_AUDIO_SOURCE
    "${CMAKE_CURRENT_LIST_DIR}/../../esp32/services/audio_runtime_stub.cpp")
set(GEA_EMBEDDED_TARGET_AUDIO_RUNTIME_SOURCE "${CMAKE_CURRENT_LIST_DIR}/audio_none.cpp")
set(GEA_EMBEDDED_TARGET_EXTRA_SOURCES
    "${GEA_CHIPS}/imu/qmi8658/qmi8658.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../../esp32/chip_bindings/touch/cst9217.cpp")
set(GEA_EMBEDDED_TARGET_EXTRA_REQUIRES bootloader_support esp_driver_ledc esp_adc spi_flash
                                       esp_psram esp_lcd_touch_cst816s)
# ST7789V2 240x280 glass in a 240x320 GRAM: 20 spare rows above and below, so the window starts at
# row 20 in both mirror states (Waveshare's examples use set_gap(0, 20) with mirror(true, true)).
# SPI mode 0 at 40 MHz as in the vendor examples. The CST816T is driven by the shared cst9217
# binding in CST816 mode, as on the LCD 1.54.
set(GEA_EMBEDDED_TARGET_COMPILE_DEFINITIONS
    GEA_BOARD_TOUCH_CST816=1
    GEA_ST7789_LOG_TAG="lcd169_display"
    GEA_ST7789_PCLK_HZ=40000000
    GEA_ST7789_SPI_MODE=0
    GEA_ST7789_GAP_X=0
    GEA_ST7789_GAP_Y=20
    GEA_ST7789_MIRROR_GAP_X=0
    GEA_ST7789_MIRROR_GAP_Y=20
    GEA_ST7789_M5PM1_POWER=0)
include("${CMAKE_CURRENT_LIST_DIR}/../../esp32-s3-epaper-1.54/main/CMakeLists.txt")
if(NOT CMAKE_SCRIPT_MODE_FILE)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-u bootloader_random_enable"
                                                     "-u bootloader_random_disable")
endif()
