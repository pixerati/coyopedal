// Maintenance-mode captive portal for managing imported NAM models.
//
// When no remote_config.h is provisioned (the authenticated station-mode
// service in remote_service.cpp is compiled out), a maintenance boot brings up
// an open access point instead. Every DNS name resolves to the pedal and every
// unknown URL redirects to its page, so phones and laptops show the model
// manager as a sign-in sheet as soon as they join. The page uploads .nam
// files, which are parsed and tuned here and written to user_models through
// the same slot code /v1/models/import uses.

#include "model_portal.h"

#if COYOPEDAL_MODEL_PORTAL

#include "model_import.h"
#include "model_portal_page.h"
#include "remote_service.h"
#include "nam_json.h"
#include "factory_presets.h"
#include "flash_storage.h"
#include "internal_call.h"
#include "model_catalog.h"
#include "panel_presets.hpp"
#include "setlist.h"

#include "connectivity/wifi_task_stack.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"

#include <cctype>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <memory>

extern "C" void s3_v1_network_status(bool enabled, bool connected, const char* ssid,
                                     const char* detail) __attribute__((weak));

namespace {
constexpr const char* kTag = "model_portal";
constexpr std::size_t kMaxUpload = 2U * 1024U * 1024U; // matches the SD .nam limit
constexpr unsigned kMaxModels = 32;

httpd_handle_t g_portal{};
bool g_started{};
char g_ssid[33]{};
std::uint32_t g_ap_ip{}; // network byte order

struct Free {
    void operator()(void* p) const {
        heap_caps_free(p);
    }
};
using Buffer = std::unique_ptr<std::uint8_t, Free>;

void publish(const char* detail) {
    if (s3_v1_network_status != nullptr)
        s3_v1_network_status(true, true, g_ssid, detail);
}

esp_err_t send_error(httpd_req_t* r, int status, const char* message) {
    httpd_resp_set_status(r, status == 400   ? "400 Bad Request"
                             : status == 404 ? "404 Not Found"
                             : status == 409 ? "409 Conflict"
                             : status == 413 ? "413 Payload Too Large"
                             : status == 422 ? "422 Unprocessable Entity"
                             : status == 503 ? "503 Service Unavailable"
                                             : "500 Internal Server Error");
    httpd_resp_set_type(r, "text/plain");
    return httpd_resp_sendstr(r, message);
}

bool query_id(httpd_req_t* r, char (&id)[24]) {
    char query[96]{};
    return httpd_req_get_url_query_str(r, query, sizeof query) == ESP_OK &&
           httpd_query_key_value(query, "id", id, sizeof id) == ESP_OK && id[0];
}

void json_string(char*& at, const char* end, const char* text) {
    // ids are [A-Za-z0-9_-]; names are whatever a header carried, so escape.
    auto put = [&](char c) {
        if (at < end - 1)
            *at++ = c;
    };
    put('"');
    for (const unsigned char* c = reinterpret_cast<const unsigned char*>(text); *c; ++c) {
        if (*c == '"' || *c == '\\') {
            put('\\');
            put(char(*c));
        } else if (*c >= 0x20 && *c < 0x7f) {
            put(char(*c));
        }
    }
    put('"');
    *at = 0;
}

esp_err_t page_handler(httpd_req_t* r) {
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    return httpd_resp_send(r, kModelPortalPage, sizeof kModelPortalPage - 1);
}

// Captive-portal probes (/generate_204, /hotspot-detect.html, /connecttest.txt
// and the like) and any other path land here and are sent to the page.
esp_err_t redirect_handler(httpd_req_t* r, httpd_err_code_t) {
    char location[40];
    std::snprintf(location, sizeof location, "http://" IPSTR "/",
                  IP2STR(reinterpret_cast<esp_ip4_addr_t*>(&g_ap_ip)));
    httpd_resp_set_status(r, "302 Found");
    httpd_resp_set_hdr(r, "Location", location);
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    return httpd_resp_send(r, nullptr, 0);
}

esp_err_t list_handler(httpd_req_t* r) {
    auto models = std::make_unique<coyopedal_stored_model_t[]>(kMaxModels);
    unsigned slots = 0;
    const unsigned count = coyopedal_user_models_list(models.get(), kMaxModels, &slots);
    auto body = std::make_unique<char[]>(4096);
    char* at = body.get();
    const char* end = body.get() + 4096;
    at += std::snprintf(at, end - at, "{\"device\":");
    json_string(at, end, g_ssid);
    at += std::snprintf(at, end - at, ",\"slots\":%u,\"models\":[", slots);
    for (unsigned i = 0; i < count && at < end - 128; ++i) {
        at += std::snprintf(at, end - at, "%s{\"id\":", i ? "," : "");
        json_string(at, end, models[i].id);
        at += std::snprintf(at, end - at, ",\"name\":");
        json_string(at, end, models[i].name);
        at += std::snprintf(at, end - at, ",\"slot\":%u}", models[i].slot);
    }
    at += std::snprintf(at, end - at, "]}");
    httpd_resp_set_type(r, "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    return httpd_resp_send(r, body.get(), at - body.get());
}

bool looks_like_json(const std::uint8_t* data, std::size_t length) {
    for (std::size_t i = 0; i < length; ++i) {
        if (std::isspace(data[i]))
            continue;
        return data[i] == '{';
    }
    return false;
}

esp_err_t upload_handler(httpd_req_t* r) {
    char id[24]{};
    if (!query_id(r, id))
        return send_error(r, 400, "Missing model id.");
    const std::size_t length = r->content_len;
    if (length == 0)
        return send_error(r, 400, "The file is empty.");
    if (length > kMaxUpload)
        return send_error(r, 413, "The file is larger than 2 MB.");
    const std::size_t staging = coyopedal_model_staging_bytes();
    // The upload buffer doubles as staging when the body is already NAMB.
    Buffer body(static_cast<std::uint8_t*>(heap_caps_malloc(
        (length > staging ? length : staging) + 1U, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
    if (!body)
        return send_error(r, 503, "Not enough memory for this file.");
    for (std::size_t at = 0; at < length;) {
        const int got = httpd_req_recv(r, reinterpret_cast<char*>(body.get() + at), length - at);
        if (got == HTTPD_SOCK_ERR_TIMEOUT)
            continue;
        if (got <= 0)
            return send_error(r, 400, "The upload was interrupted.");
        at += static_cast<std::size_t>(got);
    }
    body.get()[length] = 0;

    char name[32]{};
    (void)httpd_req_get_hdr_value_str(r, "X-Model-Name", name, sizeof name);
    char error[160]{};
    std::uint8_t* model = body.get();
    std::size_t model_length = length;
    Buffer parsed;
    if (looks_like_json(body.get(), length)) {
        parsed.reset(static_cast<std::uint8_t*>(
            heap_caps_malloc(staging, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
        if (!parsed)
            return send_error(r, 503, "Not enough memory to convert this model.");
        if (!pedalboard_parse_nam(reinterpret_cast<const char*>(body.get()), length, parsed.get(),
                                  staging, error, sizeof error)) {
            char message[200];
            std::snprintf(message, sizeof message, "This .nam file can't be used: %s", error);
            return send_error(r, 422, message);
        }
        body.reset(); // the JSON can be large; give it back before tuning
        model = parsed.get();
        model_length = coyopedal_model_raw_bytes();
    }
    ESP_LOGI(kTag, "importing '%s' (%u bytes, %s)", id, unsigned(length),
             parsed ? "nam json" : "namb");
    publish("TUNING MODEL...");
    char message[256]{};
    const int status =
        coyopedal_model_store(model, model_length, id, name, message, sizeof message);
    publish("OPEN 192.168.4.1");
    if (status != 200)
        return send_error(r, status, message);
    httpd_resp_set_type(r, "application/json");
    return httpd_resp_sendstr(r, message);
}

esp_err_t delete_handler(httpd_req_t* r) {
    char id[24]{};
    if (!query_id(r, id))
        return send_error(r, 400, "Missing model id.");
    const int status = coyopedal_model_delete(id);
    if (status != 200)
        return send_error(r, status, status == 404 ? "No such model." : "Delete failed.");
    return httpd_resp_sendstr(r, "{\"deleted\":true}");
}

// ---- Presets and setlist ----
//
// A maintenance boot brings up neither the audio engine nor the panel, so the
// preset list and the amp catalogue are read here the first time the page asks.
// Every call into panel_presets and the setlist runs on an internal-stack task
// (internal_call.h): they write NVS and flash, and this task's stack is PSRAM.
bool g_presets_ready{};
void presets_init_task(void*) {
    if (coyopedal_flash_store_init()) {
        (void)coyopedal_models_init();
        (void)coyopedal_presets_init();
    }
    panel_presets::init();
    g_presets_ready = panel_presets::count() > 0;
}
bool presets_ready() {
    if (!g_presets_ready)
        (void)coyopedal_run_internal(presets_init_task, nullptr, 6144);
    return g_presets_ready;
}
const char* amp_name(const char* profile) {
    for (unsigned i = 0; i < coyopedal_model_count; ++i)
        if (!std::strcmp(coyopedal_models[i].id, profile))
            return coyopedal_models[i].name;
    return profile;
}

// Small bodies only (a name, a setlist): read whole, NUL-terminated.
Buffer read_body(httpd_req_t* r, std::size_t limit, std::size_t& length) {
    length = r->content_len;
    if (length > limit)
        return nullptr;
    Buffer body(static_cast<std::uint8_t*>(
        heap_caps_malloc(length + 1U, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
    if (!body)
        return nullptr;
    for (std::size_t at = 0; at < length;) {
        const int got = httpd_req_recv(r, reinterpret_cast<char*>(body.get() + at), length - at);
        if (got == HTTPD_SOCK_ERR_TIMEOUT)
            continue;
        if (got <= 0)
            return nullptr;
        at += static_cast<std::size_t>(got);
    }
    body.get()[length] = 0;
    return body;
}

esp_err_t send_json(httpd_req_t* r, const char* body, std::size_t length) {
    httpd_resp_set_type(r, "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    return httpd_resp_send(r, body, length);
}

esp_err_t presets_list_handler(httpd_req_t* r) {
    if (!presets_ready())
        return send_error(
            r, 503, panel_presets::error()[0] ? panel_presets::error() : "Presets unavailable.");
    constexpr std::size_t kSize = 6144;
    auto body = std::make_unique<char[]>(kSize);
    char* at = body.get();
    const char* end = body.get() + kSize;
    at += std::snprintf(at, end - at, "{\"active\":%u,\"presets\":[", panel_presets::active());
    for (unsigned i = 0; i < panel_presets::count() && at < end - 160; ++i) {
        at += std::snprintf(at, end - at, "%s{\"name\":", i ? "," : "");
        json_string(at, end, panel_presets::name(i));
        at += std::snprintf(at, end - at, ",\"amp\":");
        json_string(at, end, amp_name(panel_presets::profile(i)));
        at += std::snprintf(at, end - at, "}");
    }
    at += std::snprintf(at, end - at, "]}");
    return send_json(r, body.get(), at - body.get());
}

struct PresetEdit {
    char op[8];
    unsigned index, to;
    char name[24];
    bool ok;
    char error[64];
};
void preset_edit_task(void* p) {
    auto* edit = static_cast<PresetEdit*>(p);
    if (!std::strcmp(edit->op, "rename"))
        edit->ok = panel_presets::rename(edit->index, edit->name);
    else if (!std::strcmp(edit->op, "delete"))
        edit->ok = panel_presets::erase_stored(edit->index);
    else if (!std::strcmp(edit->op, "move"))
        edit->ok = panel_presets::move(edit->index, edit->to);
    std::snprintf(edit->error, sizeof edit->error, "%s", panel_presets::error());
}

// POST /api/presets?op=rename|delete|move&i=N[&to=M]; a rename's new name is
// the body (query strings are not decoded here).
esp_err_t presets_edit_handler(httpd_req_t* r) {
    if (!presets_ready())
        return send_error(r, 503, "Presets unavailable.");
    char query[64]{}, value[8]{};
    PresetEdit edit{};
    if (httpd_req_get_url_query_str(r, query, sizeof query) != ESP_OK ||
        httpd_query_key_value(query, "op", edit.op, sizeof edit.op) != ESP_OK ||
        httpd_query_key_value(query, "i", value, sizeof value) != ESP_OK)
        return send_error(r, 400, "Missing op or index.");
    edit.index = static_cast<unsigned>(std::atoi(value));
    if (httpd_query_key_value(query, "to", value, sizeof value) == ESP_OK)
        edit.to = static_cast<unsigned>(std::atoi(value));
    if (!std::strcmp(edit.op, "rename")) {
        std::size_t length = 0;
        Buffer body = read_body(r, 64, length);
        if (!body)
            return send_error(r, 400, "Name too long.");
        std::snprintf(edit.name, sizeof edit.name, "%s", reinterpret_cast<char*>(body.get()));
    }
    if (!coyopedal_run_internal(preset_edit_task, &edit, 6144))
        return send_error(r, 503, "The pedal is busy; try again.");
    if (!edit.ok)
        return send_error(r, 422, edit.error[0] ? edit.error : "That change was refused.");
    return presets_list_handler(r);
}

esp_err_t setlist_get_handler(httpd_req_t* r) {
    constexpr std::size_t kSize = 6144;
    auto body = std::make_unique<char[]>(kSize);
    char* at = body.get();
    const char* end = body.get() + kSize;
    at += std::snprintf(at, end - at, "{\"on\":%s,\"max\":%u,\"songs\":[",
                        coyopedal_setlist_flag() ? "true" : "false", COYOPEDAL_SETLIST_MAX);
    for (unsigned i = 0; i < coyopedal_setlist_count() && at < end - 120; ++i) {
        const auto* e = coyopedal_setlist_entry(i);
        at += std::snprintf(at, end - at, "%s{\"song\":", i ? "," : "");
        json_string(at, end, e->song);
        at += std::snprintf(at, end - at, ",\"preset\":");
        json_string(at, end, e->preset);
        at += std::snprintf(at, end - at, "}");
    }
    at += std::snprintf(at, end - at, "]}");
    return send_json(r, body.get(), at - body.get());
}

struct SetlistWrite {
    coyopedal_setlist_entry_t* entries;
    unsigned count;
    bool on, ok;
};
void setlist_write_task(void* p) {
    auto* w = static_cast<SetlistWrite*>(p);
    w->ok = coyopedal_setlist_store(w->entries, w->count, w->on);
}

// POST /api/setlist: "1" or "0" on the first line, then one "song<TAB>preset"
// per line.
esp_err_t setlist_put_handler(httpd_req_t* r) {
    std::size_t length = 0;
    Buffer body = read_body(r, 8192, length);
    if (!body)
        return send_error(r, 413, "That setlist is too long.");
    auto entries = std::make_unique<coyopedal_setlist_entry_t[]>(COYOPEDAL_SETLIST_MAX);
    SetlistWrite w{entries.get(), 0, true, false};
    char* text = reinterpret_cast<char*>(body.get());
    bool first = true;
    for (char* line = text; line && *line;) {
        char* next = std::strchr(line, '\n');
        if (next)
            *next++ = 0;
        const std::size_t n = std::strlen(line);
        if (n && line[n - 1] == '\r')
            line[n - 1] = 0;
        if (first) {
            w.on = line[0] == '1';
            first = false;
        } else if (line[0]) {
            if (w.count >= COYOPEDAL_SETLIST_MAX)
                return send_error(r, 413, "A setlist holds 60 songs.");
            char* tab = std::strchr(line, '\t');
            if (tab)
                *tab++ = 0;
            auto& e = entries[w.count++];
            e = {};
            std::snprintf(e.song, sizeof e.song, "%s", line);
            std::snprintf(e.preset, sizeof e.preset, "%s", tab ? tab : "");
        }
        line = next;
    }
    if (!coyopedal_run_internal(setlist_write_task, &w, 4096) || !w.ok)
        return send_error(r, 500, "The setlist could not be saved.");
    return setlist_get_handler(r);
}

esp_err_t pedal_handler(httpd_req_t* r) {
    httpd_resp_set_status(r, "202 Accepted");
    const esp_err_t sent = httpd_resp_sendstr(r, "{\"restarting\":true}");
    // The mode worker writes the boot flags from its internal stack and
    // reboots into audio, exactly as the BOOT button does.
    coyopedal_remote_toggle_mode();
    return sent;
}

// A minimal DNS responder: every A query is answered with the AP address,
// everything else with an empty NOERROR answer.
void dns_task(void*) {
    const int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(53);
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    if (s < 0 || bind(s, reinterpret_cast<sockaddr*>(&address), sizeof address) != 0) {
        ESP_LOGE(kTag, "DNS socket unavailable; captive sign-in will not pop up");
        if (s >= 0)
            close(s);
        vTaskDelete(nullptr);
        return;
    }
    std::uint8_t packet[512];
    for (;;) {
        sockaddr_in from{};
        socklen_t from_length = sizeof from;
        const int n = recvfrom(s, packet, sizeof packet - 16, 0, reinterpret_cast<sockaddr*>(&from),
                               &from_length);
        if (n < 12 || (packet[2] & 0x80) || packet[4] != 0 || packet[5] != 1)
            continue; // not a single-question query
        // Walk the question name to find QTYPE.
        int at = 12;
        while (at < n && packet[at] != 0)
            at += packet[at] + 1;
        if (at + 5 > n)
            continue;
        const int question_end = at + 5;
        const bool type_a = packet[at + 1] == 0 && packet[at + 2] == 1;
        packet[2] = 0x84 | (packet[2] & 0x01); // response, authoritative, keep RD
        packet[3] = 0x80;                      // recursion available, NOERROR
        packet[6] = 0;
        packet[7] = type_a ? 1 : 0;
        packet[8] = packet[9] = packet[10] = packet[11] = 0;
        int length = question_end;
        if (type_a) {
            const std::uint8_t answer[] = {0xc0, 0x0c, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4};
            std::memcpy(packet + length, answer, sizeof answer);
            length += sizeof answer;
            std::memcpy(packet + length, &g_ap_ip, 4);
            length += 4;
        }
        sendto(s, packet, length, 0, reinterpret_cast<sockaddr*>(&from), from_length);
    }
}

bool start_access_point() {
    if (esp_netif_init() != ESP_OK)
        return false;
    const esp_err_t loop = esp_event_loop_create_default();
    if (loop != ESP_OK && loop != ESP_ERR_INVALID_STATE)
        return false;
    esp_netif_t* netif = esp_netif_create_default_wifi_ap();
    if (!netif)
        return false;
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    init.wifi_task_core_id = 1;
    init.ampdu_tx_enable = 0;
    init.ampdu_rx_enable = 0;
    gea::targets::esp32::wifi::applyTaskStackOverride(&init);
    if (esp_wifi_init(&init) != ESP_OK || esp_wifi_set_storage(WIFI_STORAGE_RAM) != ESP_OK ||
        esp_wifi_set_mode(WIFI_MODE_AP) != ESP_OK)
        return false;
    std::uint8_t mac[6]{};
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    std::snprintf(g_ssid, sizeof g_ssid, "CoyoPedal-%02X%02X", mac[4], mac[5]);
    wifi_config_t ap{};
    std::memcpy(ap.ap.ssid, g_ssid, std::strlen(g_ssid));
    ap.ap.ssid_len = std::strlen(g_ssid);
    ap.ap.channel = 6;
    ap.ap.max_connection = 3;
    ap.ap.authmode = WIFI_AUTH_OPEN; // maintenance only; audio boots keep the radio off
    if (esp_wifi_set_config(WIFI_IF_AP, &ap) != ESP_OK || esp_wifi_start() != ESP_OK)
        return false;
    esp_netif_ip_info_t ip{};
    if (esp_netif_get_ip_info(netif, &ip) != ESP_OK)
        return false;
    g_ap_ip = ip.ip.addr;
    ESP_LOGI(kTag, "access point %s up at " IPSTR, g_ssid, IP2STR(&ip.ip));
    return true;
}

bool start_server() {
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = 80;
    config.ctrl_port = 32769;
    config.core_id = 0;
    config.stack_size = 32768;
    // Like the remote service: a PSRAM stack, and every flash write goes
    // through an internal-stack worker in model_import.cpp.
    config.task_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    config.max_uri_handlers = 12;
    config.lru_purge_enable = true;
    config.recv_wait_timeout = 15;
    config.send_wait_timeout = 15;
    if (httpd_start(&g_portal, &config) != ESP_OK)
        return false;
    const httpd_uri_t routes[] = {
        {"/", HTTP_GET, page_handler, nullptr},
        {"/api/models", HTTP_GET, list_handler, nullptr},
        {"/api/models", HTTP_POST, upload_handler, nullptr},
        {"/api/models", HTTP_DELETE, delete_handler, nullptr},
        {"/api/pedal", HTTP_POST, pedal_handler, nullptr},
        {"/api/presets", HTTP_GET, presets_list_handler, nullptr},
        {"/api/presets", HTTP_POST, presets_edit_handler, nullptr},
        {"/api/setlist", HTTP_GET, setlist_get_handler, nullptr},
        {"/api/setlist", HTTP_POST, setlist_put_handler, nullptr},
    };
    for (const auto& route : routes)
        if (httpd_register_uri_handler(g_portal, &route) != ESP_OK)
            return false;
    return httpd_register_err_handler(g_portal, HTTPD_404_NOT_FOUND, redirect_handler) == ESP_OK;
}
} // namespace

bool coyopedal_model_portal_start() {
    if (g_started)
        return g_portal != nullptr;
    g_started = true;
    if (!start_access_point()) {
        ESP_LOGE(kTag, "access point startup failed");
        if (s3_v1_network_status != nullptr)
            s3_v1_network_status(false, false, "-", "WI-FI START FAILED");
        return false;
    }
    if (!start_server()) {
        ESP_LOGE(kTag, "HTTP server startup failed");
        publish("WEB SERVER FAILED");
        return false;
    }
    if (xTaskCreatePinnedToCoreWithCaps(dns_task, "portal_dns", 4096, nullptr, 3, nullptr, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS)
        ESP_LOGW(kTag, "DNS responder unavailable; open http://192.168.4.1 by hand");
    publish("OPEN 192.168.4.1");
    return true;
}

#endif
