#include "model_import.h"
#include "audio/processor.hpp"
#include "model_catalog.h"
#include "flash_storage.h"
#include "usb_audio.h"
#include "esp_heap_caps.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "esp_crc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <memory>

namespace {
using Model = coyopedal::pedal::Processor::Model;
bool prepare_import(std::uint8_t* data, Model::TuningReport& report, char* error,
                    std::size_t capacity) {
    Model::TuningOptions options;
    options.max_trials = 96U;
    options.probe_gain = 1.0F;
    options.target_peak = 0.001; // -60 dBFS on the shared validation corpus.
    return Model::prepare_tuned(data, Model::kFileSize, data + Model::kFileSize, options, report,
                                error, capacity);
}
// Immutable, independently committed slots. A power cut while writing a new
// slot cannot erase the index or payload of an existing imported model.
constexpr unsigned kSector = 4096, kSlot = 13 * kSector, kHeader = 128;
struct Free {
    void operator()(void* p) const {
        heap_caps_free(p);
    }
};
using Buffer = std::unique_ptr<std::uint8_t, Free>;
const esp_partition_t* partition() {
    return esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                    static_cast<esp_partition_subtype_t>(0x42), "user_models");
}
std::uint32_t u32(const std::uint8_t* p) {
    return p[0] | (std::uint32_t(p[1]) << 8) | (std::uint32_t(p[2]) << 16) |
           (std::uint32_t(p[3]) << 24);
}
void put(std::uint8_t* p, std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i)
        p[i] = v >> (i * 8);
}
bool valid_header(const std::uint8_t* h) {
    return !std::memcmp(h, "TSM1", 4) && u32(h + 4) == Model::kPreparedFileSize &&
           u32(h + 124) == esp_crc32_le(0, h, 124) && h[12] && h[35] == 0 && h[67] == 0;
}
esp_err_t fail(httpd_req_t* r, const char* status, const char* message) {
    httpd_resp_set_status(r, status);
    return httpd_resp_sendstr(r, message);
}
struct FlashJob {
    const esp_partition_t* partition;
    unsigned slot;
    const std::uint8_t* data;
    const std::uint8_t* header;
    SemaphoreHandle_t done;
    bool ok = false;
};
void write_slot(void* argument) {
    auto* j = static_cast<FlashJob*>(argument);
    // Flash writes disable caches: both this task's stack and each source
    // chunk must be internal RAM, even though the HTTP model lives in PSRAM.
    std::array<std::uint8_t, 256> chunk{}, verify{};
    bool ok = esp_partition_erase_range(j->partition, j->slot, kSlot) == ESP_OK;
    for (unsigned at = 0; ok && at < Model::kPreparedFileSize; at += chunk.size()) {
        const unsigned n = std::min<unsigned>(chunk.size(), Model::kPreparedFileSize - at);
        std::memcpy(chunk.data(), j->data + at, n);
        ok = esp_partition_write(j->partition, j->slot + kHeader + at, chunk.data(), n) == ESP_OK &&
             esp_partition_read(j->partition, j->slot + kHeader + at, verify.data(), n) == ESP_OK &&
             !std::memcmp(chunk.data(), verify.data(), n);
    }
    if (ok) {
        std::memcpy(chunk.data(), j->header, kHeader);
        ok = esp_partition_write(j->partition, j->slot, chunk.data(), kHeader) == ESP_OK &&
             esp_partition_read(j->partition, j->slot, verify.data(), kHeader) == ESP_OK &&
             !std::memcmp(chunk.data(), verify.data(), kHeader);
    }
    j->ok = ok;
    xSemaphoreGive(j->done);
    vTaskDelete(nullptr);
}
bool commit_slot(const esp_partition_t* p, unsigned slot, const std::uint8_t* data,
                 const std::uint8_t* header) {
    auto done = xSemaphoreCreateBinary();
    if (!done)
        return false;
    FlashJob job{p, slot, data, header, done};
    if (xTaskCreatePinnedToCore(write_slot, "model_flash", 4096, &job, 5, nullptr, 0) != pdPASS) {
        vSemaphoreDelete(done);
        return false;
    }
    // Never time out and free the source underneath the writer.
    xSemaphoreTake(done, portMAX_DELAY);
    vSemaphoreDelete(done);
    return job.ok;
}
bool get_id(httpd_req_t* r, char (&id)[24]) {
    char query[96]{};
    if (httpd_req_get_url_query_str(r, query, sizeof query) != ESP_OK ||
        httpd_query_key_value(query, "id", id, sizeof id) != ESP_OK || !id[0])
        return false;
    for (const unsigned char c : id) {
        if (!c)
            break;
        if (!(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9') &&
            c != '-' && c != '_')
            return false;
    }
    return true;
}
} // namespace

// Called only during the existing library scan, on the UI owner task. A newly
// imported slot becomes visible after reboot; HTTP never mutates the UI tables.
extern "C" void coyopedal_s3_read_imported_models() {
    const auto* p = partition();
    if (!p)
        return;
    std::array<std::uint8_t, kHeader> h{};
    for (unsigned at = 0; at + kSlot <= p->size; at += kSlot) {
        if (esp_partition_read(p, at, h.data(), h.size()) != ESP_OK || !valid_header(h.data()))
            continue;
        if (coyopedal_model_count >= COYOPEDAL_MODEL_MAX)
            break;
        auto& m = coyopedal_models[coyopedal_model_count++];
        m = {};
        std::memcpy(m.id, h.data() + 12, sizeof m.id - 1);
        std::memcpy(m.name, h.data() + 36, sizeof m.name - 1);
        m.offset = COYOPEDAL_FLASH_USER_MODELS_BASE + at + kHeader;
        m.size = Model::kPreparedFileSize;
        m.user_model = true;
    }
}

namespace {
struct EraseJob {
    const esp_partition_t* partition;
    unsigned slot;
    SemaphoreHandle_t done;
    bool ok = false;
};
void erase_header(void* argument) {
    auto* j = static_cast<EraseJob*>(argument);
    // The header lives in the slot's first sector; erasing it is what makes
    // the slot free. Internal stack for the same reason as write_slot.
    j->ok = esp_partition_erase_range(j->partition, j->slot, kSector) == ESP_OK;
    xSemaphoreGive(j->done);
    vTaskDelete(nullptr);
}
bool valid_id(const char* id) {
    if (!id || !id[0] || std::strlen(id) >= COYOPEDAL_MODEL_ID_MAX)
        return false;
    for (const char* c = id; *c; ++c)
        if (!std::isalnum(static_cast<unsigned char>(*c)) && *c != '-' && *c != '_')
            return false;
    return true;
}
} // namespace

std::size_t coyopedal_model_raw_bytes() {
    return Model::kFileSize;
}
std::size_t coyopedal_model_staging_bytes() {
    return Model::kPreparedFileSize;
}

unsigned coyopedal_user_models_list(coyopedal_stored_model_t* out, unsigned capacity,
                                    unsigned* slots) {
    if (slots)
        *slots = 0;
    const auto* p = partition();
    if (!p)
        return 0;
    if (slots)
        *slots = p->size / kSlot;
    std::array<std::uint8_t, kHeader> h{};
    unsigned count = 0;
    for (unsigned at = 0; at + kSlot <= p->size && count < capacity; at += kSlot) {
        if (esp_partition_read(p, at, h.data(), h.size()) != ESP_OK || !valid_header(h.data()))
            continue;
        auto& m = out[count++];
        m = {};
        std::memcpy(m.id, h.data() + 12, sizeof m.id - 1);
        std::memcpy(m.name, h.data() + 36, sizeof m.name - 1);
        m.slot = at / kSlot;
    }
    return count;
}

int coyopedal_model_store(std::uint8_t* data, std::size_t length, const char* id, const char* name,
                          char* message, std::size_t capacity) {
    auto reply = [&](int status, const char* text) {
        std::snprintf(message, capacity, "%s", text);
        return status;
    };
    if (!valid_id(id))
        return reply(400, "id must be 1-23 ASCII letters, digits, - or _");
    for (unsigned i = 0; i < coyopedal_model_count; ++i)
        if (!std::strcmp(coyopedal_models[i].id, id))
            return reply(409, "model id already exists in library");
    const bool raw = length == Model::kFileSize;
    if (!raw && length != Model::kPreparedFileSize)
        return reply(400, "expected raw or prepared A2-Full NAMB");
    const auto* p = partition();
    if (!p)
        return reply(503, "no user_models partition");
    std::array<std::uint8_t, kHeader> h{};
    unsigned slot = p->size;
    for (unsigned at = 0; at + kSlot <= p->size; at += kSlot) {
        if (esp_partition_read(p, at, h.data(), h.size()) != ESP_OK)
            return reply(500, "cannot read model slot");
        if (valid_header(h.data())) {
            if (!std::strcmp(reinterpret_cast<char*>(h.data() + 12), id))
                return reply(409, "model id already imported");
        } else if (slot == p->size)
            slot = at;
    }
    if (slot == p->size)
        return reply(409, "user model storage is full; delete a model first");
    if (!raw && !Model::validate_prepared(data, length))
        return reply(422, "invalid prepared model checksum or version");
    if (!usb_audio_begin_model_update())
        return reply(409, "audio pipeline busy");
    struct Resume {
        ~Resume() {
            usb_audio_end_model_update();
        }
    } resume;
    char error[128]{};
    const auto start = esp_timer_get_time();
    Model::TuningReport tuning;
    if (raw && !prepare_import(data, tuning, error, sizeof error))
        return reply(422, error);
    if (!Model::validate_prepared(data, Model::kPreparedFileSize))
        return reply(422, "invalid prepared parameters");
    const double seconds = (esp_timer_get_time() - start) / 1000000.0;
    h.fill(0);
    std::memcpy(h.data(), "TSM1", 4);
    put(h.data() + 4, Model::kPreparedFileSize);
    put(h.data() + 8, esp_crc32_le(0, data, Model::kPreparedFileSize));
    std::strncpy(reinterpret_cast<char*>(h.data() + 12), id, 23);
    char label[32]{};
    std::snprintf(label, sizeof label, "%s", name && name[0] ? name : id);
    std::memcpy(h.data() + 36, label, sizeof label);
    put(h.data() + 124, esp_crc32_le(0, h.data(), 124));
    if (!commit_slot(p, slot, data, h.data()))
        return reply(500, "model flash write/verification failed");
    std::snprintf(message, capacity,
                  "{\"id\":\"%s\",\"stored\":true,\"method\":\"%s\",\"conversion_seconds\":%.6f,"
                  "\"bytes\":%u,\"reboot_to_refresh_library\":true}",
                  id, raw ? "device-sweep-tuned" : "prepared", seconds,
                  unsigned(Model::kPreparedFileSize));
    return 200;
}

int coyopedal_model_delete(const char* id) {
    if (!valid_id(id))
        return 400;
    const auto* p = partition();
    if (!p)
        return 404;
    std::array<std::uint8_t, kHeader> h{};
    for (unsigned at = 0; at + kSlot <= p->size; at += kSlot) {
        if (esp_partition_read(p, at, h.data(), h.size()) != ESP_OK || !valid_header(h.data()) ||
            std::strcmp(reinterpret_cast<char*>(h.data() + 12), id))
            continue;
        auto done = xSemaphoreCreateBinary();
        if (!done)
            return 503;
        EraseJob job{p, at, done};
        if (xTaskCreatePinnedToCore(erase_header, "model_erase", 4096, &job, 5, nullptr, 0) !=
            pdPASS) {
            vSemaphoreDelete(done);
            return 503;
        }
        xSemaphoreTake(done, portMAX_DELAY);
        vSemaphoreDelete(done);
        return job.ok ? 200 : 500;
    }
    return 404;
}

esp_err_t coyopedal_model_import(httpd_req_t* r) {
    char id[24]{};
    if (!get_id(r, id))
        return fail(r, "400 Bad Request", "id must be 1-23 ASCII letters, digits, - or _\n");
    if (r->content_len != Model::kFileSize && r->content_len != Model::kPreparedFileSize)
        return fail(r, "400 Bad Request", "expected raw or prepared A2-Full NAMB\n");
    Buffer data(static_cast<std::uint8_t*>(
        heap_caps_malloc(Model::kPreparedFileSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
    if (!data)
        return fail(r, "503 Service Unavailable", "model staging allocation failed\n");
    for (unsigned at = 0; at < r->content_len;) {
        const int got =
            httpd_req_recv(r, reinterpret_cast<char*>(data.get() + at), r->content_len - at);
        if (got <= 0)
            return fail(r, "400 Bad Request", "incomplete upload\n");
        at += got;
    }
    char name[32]{};
    (void)httpd_req_get_hdr_value_str(r, "X-Model-Name", name, sizeof name);
    char message[256]{};
    const int status =
        coyopedal_model_store(data.get(), r->content_len, id, name, message, sizeof message);
    if (status != 200) {
        char line[160];
        std::snprintf(line, sizeof line, "%s\n", message);
        return fail(r,
                    status == 400   ? "400 Bad Request"
                    : status == 409 ? "409 Conflict"
                    : status == 422 ? "422 Unprocessable Entity"
                    : status == 503 ? "503 Service Unavailable"
                                    : "500 Internal Server Error",
                    line);
    }
    httpd_resp_set_type(r, "application/json");
    std::strncat(message, "\n", sizeof message - std::strlen(message) - 1);
    return httpd_resp_sendstr(r, message);
}

esp_err_t coyopedal_model_download(httpd_req_t* r) {
    char id[24]{};
    if (!get_id(r, id))
        return fail(r, "400 Bad Request", "supply model id\n");
    const auto* p = partition();
    if (!p)
        return fail(r, "404 Not Found", "no model storage\n");
    std::array<std::uint8_t, kHeader> h{};
    Buffer data(static_cast<std::uint8_t*>(
        heap_caps_malloc(Model::kPreparedFileSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
    if (!data)
        return fail(r, "503 Service Unavailable", "allocation failed\n");
    for (unsigned at = 0; at + kSlot <= p->size; at += kSlot) {
        if (esp_partition_read(p, at, h.data(), h.size()) != ESP_OK || !valid_header(h.data()) ||
            std::strcmp(reinterpret_cast<char*>(h.data() + 12), id))
            continue;
        if (esp_partition_read(p, at + kHeader, data.get(), Model::kPreparedFileSize) != ESP_OK ||
            esp_crc32_le(0, data.get(), Model::kPreparedFileSize) != u32(h.data() + 8))
            return fail(r, "500 Internal Server Error", "stored model checksum mismatch\n");
        httpd_resp_set_type(r, "application/octet-stream");
        return httpd_resp_send(r, reinterpret_cast<char*>(data.get()), Model::kPreparedFileSize);
    }
    return fail(r, "404 Not Found", "model not found\n");
}
