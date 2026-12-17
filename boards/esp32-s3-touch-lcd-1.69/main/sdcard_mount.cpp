// The ESP32-S3-Touch-LCD-1.69 has no SD card slot. Storage requests for
// /sdcard report "not mounted" instead of probing pins that belong to other
// peripherals on this board.
#include "platform/file_cache.h"

namespace gea::platform::storage {

namespace {
bool ensureStorageMounted() {
    return false;
}
} // namespace

void installSdCardFileCache() {
    setMountProvider(&ensureStorageMounted);
}

} // namespace gea::platform::storage
