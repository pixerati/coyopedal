#pragma once
#include "esp_http_server.h"
#include <cstddef>
#include <cstdint>
esp_err_t coyopedal_model_import(httpd_req_t* request);
esp_err_t coyopedal_model_download(httpd_req_t* request);

// Imported models in the user_models partition, read straight from flash so
// the list is current even before the library index is refreshed by a reboot.
struct coyopedal_stored_model_t {
    char id[24];
    char name[32];
    unsigned slot;
};
unsigned coyopedal_user_models_list(coyopedal_stored_model_t* out, unsigned capacity,
                                    unsigned* slots);
// Size of a raw A2-Full NAMB, and of the staging buffer store() needs (the
// prepared size, which is larger: tuning appends to the raw parameters).
std::size_t coyopedal_model_raw_bytes();
std::size_t coyopedal_model_staging_bytes();
// Tunes (if raw) and commits a model held in a staging buffer of
// coyopedal_model_staging_bytes(). Returns an HTTP status; message gets the
// JSON result on 200 and a plain error otherwise.
int coyopedal_model_store(std::uint8_t* data, std::size_t length, const char* id, const char* name,
                          char* message, std::size_t capacity);
// Frees a slot by erasing its header sector. Returns an HTTP status.
int coyopedal_model_delete(const char* id);
