// Reuse the shared ST7789 implementation with this board profile.
#include "../../esp32-s3-m5stack-sticks3/main/display.cpp"

// The shared ST7789 backend keeps no flush odometer. CoyoPedal reads it only in
// its remote UI-soak diagnostics, where zeros mean "not measured".
void gea::platform::display::Display::flushOdometerRead(uint32_t& calls, uint64_t& pixels) {
    calls = 0;
    pixels = 0;
}
