#include "setlist.h"

#include "esp_crc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>

namespace {
constexpr const char* kTag = "setlist";
constexpr std::uint32_t kMagic = 0x54534C53; // "SLST"
constexpr std::uint16_t kVersion = 1;
constexpr std::size_t kSector = 4096;
constexpr const char* kNvsNamespace = "coyopedal";
constexpr const char* kNvsKey = "setlist";

struct Stored {
    std::uint32_t magic;
    std::uint16_t version;
    std::uint16_t count;
    std::uint32_t crc; // over entries[0..count)
    coyopedal_setlist_entry_t entries[COYOPEDAL_SETLIST_MAX];
};
static_assert(sizeof(Stored) <= kSector, "the setlist must fit one flash sector");

const esp_partition_t* partition{};
coyopedal_setlist_entry_t entries[COYOPEDAL_SETLIST_MAX]{};
const coyopedal_setlist_entry_t kEmpty{};
std::atomic<unsigned> count{0}, revision{1};
std::atomic<bool> flag{true};
SemaphoreHandle_t lock{};

void terminate(coyopedal_setlist_entry_t& e) {
    e.song[sizeof e.song - 1] = 0;
    e.preset[sizeof e.preset - 1] = 0;
}
std::uint32_t crc_of(const coyopedal_setlist_entry_t* list, unsigned n) {
    return esp_crc32_le(0, reinterpret_cast<const std::uint8_t*>(list),
                        n * sizeof(coyopedal_setlist_entry_t));
}
bool write_flag(bool on) {
    nvs_handle_t handle{};
    esp_err_t result = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
    if (result == ESP_OK) {
        result = nvs_set_u8(handle, kNvsKey, on ? 1 : 0);
        if (result == ESP_OK)
            result = nvs_commit(handle);
        nvs_close(handle);
    }
    return result == ESP_OK;
}
} // namespace

extern "C" bool coyopedal_setlist_init(void) {
    if (!lock)
        lock = xSemaphoreCreateMutex();
    nvs_handle_t handle{};
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) == ESP_OK) {
        std::uint8_t value = 1;
        if (nvs_get_u8(handle, kNvsKey, &value) == ESP_OK)
            flag.store(value != 0);
        nvs_close(handle);
    }
    partition =
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "storage");
    if (!partition) {
        ESP_LOGW(kTag, "no \"storage\" partition; the setlist cannot be kept");
        return false;
    }
    auto* stored = static_cast<Stored*>(
        heap_caps_malloc(sizeof(Stored), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (!stored)
        return false;
    bool ok = esp_partition_read(partition, 0, stored, sizeof(Stored)) == ESP_OK &&
              stored->magic == kMagic && stored->version == kVersion &&
              stored->count <= COYOPEDAL_SETLIST_MAX &&
              stored->crc == crc_of(stored->entries, stored->count);
    if (ok) {
        std::memcpy(entries, stored->entries, sizeof entries);
        for (auto& e : entries)
            terminate(e);
        count.store(stored->count);
        ESP_LOGI(kTag, "%u songs, setlist %s", unsigned(stored->count), flag.load() ? "on" : "off");
    } else {
        count.store(0);
    }
    heap_caps_free(stored);
    revision.fetch_add(1);
    return ok;
}

extern "C" unsigned coyopedal_setlist_count(void) {
    return count.load();
}
extern "C" const coyopedal_setlist_entry_t* coyopedal_setlist_entry(unsigned index) {
    return index < count.load() ? &entries[index] : &kEmpty;
}
extern "C" bool coyopedal_setlist_flag(void) {
    return flag.load();
}
extern "C" bool coyopedal_setlist_active(void) {
    return flag.load() && count.load() > 0;
}
extern "C" bool coyopedal_setlist_set_flag(bool on) {
    if (flag.load() == on)
        return true;
    if (!write_flag(on))
        return false;
    flag.store(on);
    revision.fetch_add(1);
    return true;
}
extern "C" bool coyopedal_setlist_store(const coyopedal_setlist_entry_t* list, unsigned n,
                                        bool on) {
    if (!partition)
        partition =
            esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "storage");
    if (!partition || n > COYOPEDAL_SETLIST_MAX || (n && !list))
        return false;
    auto* stored =
        static_cast<Stored*>(heap_caps_calloc(1, kSector, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (!stored)
        return false;
    stored->magic = kMagic;
    stored->version = kVersion;
    stored->count = static_cast<std::uint16_t>(n);
    for (unsigned i = 0; i < n; ++i) {
        stored->entries[i] = list[i];
        terminate(stored->entries[i]);
    }
    stored->crc = crc_of(stored->entries, n);
    if (lock)
        xSemaphoreTake(lock, portMAX_DELAY);
    bool ok = esp_partition_erase_range(partition, 0, kSector) == ESP_OK &&
              esp_partition_write(partition, 0, stored, kSector) == ESP_OK;
    if (ok) {
        // Shrink first so a reader never sees a count past the entries it
        // is about to read.
        count.store(std::min<unsigned>(count.load(), n));
        std::memcpy(entries, stored->entries, sizeof entries);
        count.store(n);
    }
    if (lock)
        xSemaphoreGive(lock);
    heap_caps_free(stored);
    ok = ok && write_flag(on);
    if (ok)
        flag.store(on);
    revision.fetch_add(1);
    ESP_LOGI(kTag, "stored %u songs (%s)", n, ok ? "ok" : "failed");
    return ok;
}
extern "C" unsigned coyopedal_setlist_revision(void) {
    return revision.load();
}
