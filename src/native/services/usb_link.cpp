// The desktop editor's USB link. Protocol: docs/USB_LINK.md.
//
// One request per line, one reply per request:
//
//   host:   ~<id> <VERB> [args...]\n
//   pedal:  ~<id> ok [json]\n      or      ~<id> err <message>\n
//
// Every line the pedal writes for the host starts with '~', so a host can skip
// boot ROM output and anything else on the console. Once a host has said
// HELLO the console's log output is held back until it has been quiet for a
// few seconds, so log lines cannot split a reply.
//
// Writes that change the sound run on the UI task (coyopedal_stage_call), the
// task the panel's touch handlers and the knobs' queued jobs already use, so a
// host edit and a knob turn are never applied concurrently. A maintenance boot
// has no UI task; there they run on an internal-stack worker, as the portal's
// do.

#include "usb_link.h"

#if COYOPEDAL_USB_LINK

#include "audio/cabinet.h"
#include "audio/effects.h"
#include "control.h"
#include "factory_presets.h"
#include "flash_storage.h"
#include "internal_call.h"
#include "model_catalog.h"
#include "model_import.h"
#include "nam_json.h"
#include "panel_presets.hpp"
#include "remote_service.h"
#include "setlist.h"
#include "stage_ui.h"
#include "usb_audio.h"

#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

// The desktop app looks for this in a firmware image before it flashes one:
// an image without it would not bring the link (or, for boards whose USB-C
// port is a USB host, the serial port itself) back up, and a sealed pedal
// would then need its BOOT button.
extern "C" __attribute__((used)) const char coyopedal_image_marker[] =
    "COYOPEDAL-IMAGE board=esp32-s3-touch-lcd-1.69 usb-link=1";

namespace {
constexpr const char* kTag = "usb_link";
constexpr unsigned kProtocol = 1;
constexpr std::size_t kLineMax = 8192;                // a CHUNK line: 6 KB of base64 and change
constexpr std::size_t kReplyMax = 6144;               // JSON replies other than documents
constexpr std::size_t kModelMax = 2U * 1024U * 1024U; // matches the portal
constexpr std::int64_t kQuietHoldUs = 5'000'000;      // logs resume after 5 s of host silence

bool g_audio{};
SemaphoreHandle_t g_write_lock{};
std::atomic<std::int64_t> g_host_seen_us{0};
vprintf_like_t g_previous_vprintf{};

struct Free {
    void operator()(void* p) const {
        heap_caps_free(p);
    }
};
template <typename T> using Psram = std::unique_ptr<T, Free>;
template <typename T> Psram<T> psram_alloc(std::size_t bytes) {
    return Psram<T>(static_cast<T*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
}

bool host_attached() {
    const std::int64_t seen = g_host_seen_us.load(std::memory_order_relaxed);
    return seen != 0 && esp_timer_get_time() - seen < kQuietHoldUs;
}

// Logs go to the console only while no host is talking. They still reach the
// remote service's ring (the previous handler) when that is installed, because
// that handler is what writes the console; dropping it drops both, which is
// the price of a clean channel while an editor is attached.
int link_vprintf(const char* format, va_list args) {
    if (host_attached())
        return 0;
    return g_previous_vprintf ? g_previous_vprintf(format, args) : vprintf(format, args);
}

void write_raw(const char* data, std::size_t length) {
    while (length > 0) {
        const int sent = usb_serial_jtag_write_bytes(data, length, pdMS_TO_TICKS(100));
        if (sent <= 0)
            return; // no host reading: drop the rest rather than stall the link
        data += sent;
        length -= static_cast<std::size_t>(sent);
    }
}

// ---- Replies ----

class Reply {
  public:
    explicit Reply(std::size_t capacity)
        : buffer_(psram_alloc<char>(capacity)), capacity_(capacity) {}
    bool ok() const {
        return buffer_ != nullptr;
    }
    void add(const char* format, ...) __attribute__((format(printf, 2, 3))) {
        if (!buffer_ || length_ >= capacity_)
            return;
        va_list args;
        va_start(args, format);
        const int n = std::vsnprintf(buffer_.get() + length_, capacity_ - length_, format, args);
        va_end(args);
        if (n > 0)
            length_ = std::min(capacity_ - 1, length_ + static_cast<std::size_t>(n));
    }
    // A JSON string, escaped. Names come from players and from file headers.
    void str(const char* text) {
        add("\"");
        for (const unsigned char* c = reinterpret_cast<const unsigned char*>(text ? text : ""); *c;
             ++c) {
            if (*c == '"' || *c == '\\')
                add("\\%c", *c);
            else if (*c < 0x20)
                add("\\u%04x", *c);
            else if (*c < 0x7f)
                add("%c", *c);
        }
        add("\"");
    }
    const char* data() const {
        return buffer_.get();
    }
    std::size_t length() const {
        return length_;
    }

  private:
    Psram<char> buffer_;
    std::size_t capacity_;
    std::size_t length_{};
};

void send_line(const char* id, const char* status, const char* body, std::size_t length) {
    if (g_write_lock)
        xSemaphoreTake(g_write_lock, portMAX_DELAY);
    write_raw("~", 1);
    write_raw(id, std::strlen(id));
    write_raw(" ", 1);
    write_raw(status, std::strlen(status));
    if (body && length) {
        write_raw(" ", 1);
        write_raw(body, length);
    }
    write_raw("\n", 1);
    if (g_write_lock)
        xSemaphoreGive(g_write_lock);
}

void reply_ok(const char* id, const Reply* body = nullptr) {
    send_line(id, "ok", body ? body->data() : nullptr, body ? body->length() : 0);
}

void reply_err(const char* id, const char* message) {
    send_line(id, "err", message, std::strlen(message));
}

// A document (preset JSON, setlist) goes back as base64 so it stays one line.
void reply_document(const char* id, const char* text, std::size_t length) {
    std::size_t needed = 0;
    (void)mbedtls_base64_encode(nullptr, 0, &needed, reinterpret_cast<const unsigned char*>(text),
                                length);
    auto encoded = psram_alloc<unsigned char>(needed + 1);
    std::size_t written = 0;
    if (!encoded ||
        mbedtls_base64_encode(encoded.get(), needed + 1, &written,
                              reinterpret_cast<const unsigned char*>(text), length) != 0) {
        reply_err(id, "out of memory");
        return;
    }
    send_line(id, "ok", reinterpret_cast<const char*>(encoded.get()), written);
}

// ---- Running work where it belongs ----

struct Call {
    void (*fn)(void*);
    void* arg;
};

// Sound-changing work: the UI task while playing, an internal-stack worker in
// maintenance. Both block the link until it is done.
bool run_safely(void (*fn)(void*), void* arg, unsigned stack = 6144) {
    if (g_audio && coyopedal_stage_call(fn, arg))
        return true;
    if (g_audio)
        return false; // never apply a live edit beside the UI task
    return coyopedal_run_internal(fn, arg, stack);
}

// ---- Library readiness on a maintenance boot ----

bool g_library_ready{};
void library_init_task(void*) {
    if (coyopedal_flash_store_init()) {
        (void)coyopedal_models_init();
        (void)coyopedal_presets_init();
    }
    panel_presets::init();
    (void)coyopedal_setlist_init();
    g_library_ready = panel_presets::count() > 0;
}
bool library_ready() {
    if (g_audio)
        return true; // the panel brought everything up at boot
    if (!g_library_ready)
        (void)coyopedal_run_internal(library_init_task, nullptr, 6144);
    return g_library_ready;
}

// ---- Argument parsing ----

char* next_word(char*& cursor) {
    while (*cursor == ' ')
        ++cursor;
    if (!*cursor)
        return nullptr;
    char* start = cursor;
    while (*cursor && *cursor != ' ')
        ++cursor;
    if (*cursor)
        *cursor++ = 0;
    return start;
}

bool parse_int(const char* text, long& out) {
    if (!text || !*text)
        return false;
    char* end = nullptr;
    out = std::strtol(text, &end, 0);
    return end && *end == 0;
}

// Names travel percent-encoded (%20 for a space), so a line never needs quoting.
void decode_name(const char* in, char* out, std::size_t capacity) {
    std::size_t n = 0;
    for (; *in && n + 1 < capacity; ++in) {
        if (in[0] == '%' && std::isxdigit(static_cast<unsigned char>(in[1])) &&
            std::isxdigit(static_cast<unsigned char>(in[2]))) {
            const char hex[3] = {in[1], in[2], 0};
            out[n++] = static_cast<char>(std::strtol(hex, nullptr, 16));
            in += 2;
        } else {
            out[n++] = *in;
        }
    }
    out[n] = 0;
}

// ---- Reads ----

const char* unit_name(coyopedal_fx_unit_t unit) {
    switch (unit) {
    case COYOPEDAL_FX_UNIT_DECIBEL_TENTHS:
        return "dB/10";
    case COYOPEDAL_FX_UNIT_MILLISECONDS:
        return "ms";
    case COYOPEDAL_FX_UNIT_PERCENT:
        return "%";
    case COYOPEDAL_FX_UNIT_RATIO_TENTHS:
        return "ratio/10";
    case COYOPEDAL_FX_UNIT_HERTZ:
        return "Hz";
    case COYOPEDAL_FX_UNIT_HERTZ_TENTHS:
        return "Hz/10";
    case COYOPEDAL_FX_UNIT_OUTPUT_MODE:
        return "mode";
    }
    return "";
}

void hello(const char* id) {
    Reply r(kReplyMax);
    const esp_app_desc_t* app = esp_app_get_description();
    r.add("{\"protocol\":%u,\"device\":", kProtocol);
    r.str("coyopedal-lcd169");
    r.add(",\"project\":");
    r.str(app->project_name);
    r.add(",\"version\":");
    r.str(app->version);
    r.add(",\"built\":");
    char built[40];
    std::snprintf(built, sizeof built, "%s %s", app->date, app->time);
    r.str(built);
    // Referencing the marker here also keeps --gc-sections from dropping it.
    r.add(",\"image\":");
    r.str(coyopedal_image_marker);
    r.add(",\"mode\":\"%s\",\"blocks\":[", g_audio ? "audio" : "maintenance");
    for (unsigned b = 0; b < COYOPEDAL_FX_BLOCK_COUNT; ++b) {
        const auto block = static_cast<coyopedal_fx_block_t>(b);
        r.add("%s{\"id\":%u,\"name\":", b ? "," : "", b);
        r.str(coyopedal_fx_name(block));
        r.add(",\"params\":[");
        for (unsigned i = 0; i < coyopedal_fx_param_count(block); ++i) {
            const auto* info = coyopedal_fx_param_info(block, static_cast<uint8_t>(i));
            r.add("%s{\"label\":", i ? "," : "");
            r.str(info->label);
            r.add(",\"unit\":\"%s\",\"min\":%d,\"max\":%d,\"step\":%d,\"neutral\":%d}",
                  unit_name(info->unit), info->minimum, info->maximum, info->step, info->neutral);
        }
        r.add("]}");
    }
    r.add("],\"setlistMax\":%u,\"presetMax\":32}", COYOPEDAL_SETLIST_MAX);
    reply_ok(id, &r);
}

void state(const char* id) {
    coyopedal_control_state_t s{};
    coyopedal_ui_control_state(&s);
    Reply r(kReplyMax);
    r.add("{\"rev\":%lu,\"engaged\":%s,\"tuner\":%s,\"preset\":%d,\"edited\":%s,\"model\":%d,",
          static_cast<unsigned long>(coyopedal_ui_revision() + coyopedal_stage_revision()),
          s.engaged ? "true" : "false", s.tuner ? "true" : "false",
          s.preset == 0xFFFF ? -1 : static_cast<int>(s.preset),
          panel_presets::edited() ? "true" : "false",
          s.model == 0xFFFF ? -1 : static_cast<int>(s.model));
    r.add("\"amp\":{\"on\":%s,\"present\":%s,\"gains\":[%d,%d,%d,%d,%d,%d],\"presence\":%d},",
          s.block[COYOPEDAL_CONTROL_AMP_BLOCK].enabled ? "true" : "false",
          s.amp_present ? "true" : "false", s.amp[0], s.amp[1], s.amp[2], s.amp[3], s.amp[4],
          s.amp[5], coyopedal_ui_control_presence());
    r.add("\"blocks\":[");
    for (unsigned b = 0; b < COYOPEDAL_FX_BLOCK_COUNT; ++b) {
        const auto& block = s.block[b];
        r.add("%s{\"present\":%s,\"on\":%s,\"params\":[", b ? "," : "",
              block.present ? "true" : "false", block.enabled ? "true" : "false");
        for (unsigned i = 0; i < block.param_count; ++i)
            r.add("%s%d", i ? "," : "", block.param[i]);
        r.add("]}");
    }
    const uint32_t route = coyopedal_fx_route();
    r.add("],\"route\":%lu,\"chain\":[", static_cast<unsigned long>(route));
    const unsigned split = coyopedal_fx_route_split(route);
    for (unsigned p = 0; p <= COYOPEDAL_FX_ROUTE_SLOTS; ++p) {
        if (p == split)
            r.add("%s\"amp\"", p ? "," : "");
        if (p < COYOPEDAL_FX_ROUTE_SLOTS)
            r.add("%s%u", p || split == 0 ? "," : "", coyopedal_fx_route_block(route, p));
    }
    coyopedal_cabinet_setting_t cab{};
    pedalboard_cabinet_setting(&cab);
    r.add("],\"cabinet\":{\"on\":%s,\"level\":%d,\"path\":", cab.enabled ? "true" : "false",
          cab.level);
    r.str(cab.path);
    r.add("},\"song\":%d,\"meters\":{\"gate\":%s,\"reduction\":%d,\"voiced\":%s,\"cents\":%d,"
          "\"note\":%d,\"octave\":%d,\"mhz\":%lu}",
          coyopedal_stage_song(), s.gate_closed ? "true" : "false", s.compressor_reduction,
          s.tuner_voiced ? "true" : "false", s.tuner_cents, s.tuner_note, s.tuner_octave,
          static_cast<unsigned long>(s.tuner_millihertz));
    if (g_audio) {
        usb_audio_diagnostics_t d{};
        usb_audio_get_diagnostics(&d);
        r.add(",\"dsp\":{\"a\":%lu,\"b\":%lu,\"misses\":%lu,\"dropped\":%lu,\"blockFrames\":%u}",
              static_cast<unsigned long>(d.stage_a_recent_cycles),
              static_cast<unsigned long>(d.stage_b_recent_cycles),
              static_cast<unsigned long>(d.deadline_misses + d.stage_a_deadline_misses +
                                         d.stage_b_deadline_misses),
              static_cast<unsigned long>(d.input_dropped_frames + d.output_dropped_frames),
              static_cast<unsigned>(COYOPEDAL_PEDAL_BLOCK_FRAMES));
    }
    r.add("}");
    reply_ok(id, &r);
}

void models(const char* id) {
    Reply r(kReplyMax);
    r.add("{\"active\":%u,\"models\":[", coyopedal_active_model());
    for (unsigned i = 0; i < coyopedal_model_count; ++i) {
        r.add("%s{\"id\":", i ? "," : "");
        r.str(coyopedal_models[i].id);
        r.add(",\"name\":");
        r.str(coyopedal_models[i].name);
        r.add(",\"user\":%s,\"cab\":%s}", coyopedal_models[i].user_model ? "true" : "false",
              coyopedal_models[i].includes_cabinet ? "true" : "false");
    }
    constexpr unsigned kMaxUser = 32;
    auto stored = std::make_unique<coyopedal_stored_model_t[]>(kMaxUser);
    unsigned slots = 0;
    const unsigned count = coyopedal_user_models_list(stored.get(), kMaxUser, &slots);
    r.add("],\"userSlots\":%u,\"userModels\":[", slots);
    for (unsigned i = 0; i < count; ++i) {
        r.add("%s{\"id\":", i ? "," : "");
        r.str(stored[i].id);
        r.add(",\"name\":");
        r.str(stored[i].name);
        r.add(",\"slot\":%u}", stored[i].slot);
    }
    r.add("]}");
    reply_ok(id, &r);
}

void presets(const char* id) {
    if (!library_ready())
        return reply_err(id, "presets unavailable");
    Reply r(kReplyMax);
    r.add("{\"active\":%u,\"edited\":%s,\"presets\":[", panel_presets::active(),
          panel_presets::edited() ? "true" : "false");
    for (unsigned i = 0; i < panel_presets::count(); ++i) {
        r.add("%s{\"name\":", i ? "," : "");
        r.str(panel_presets::name(i));
        r.add(",\"profile\":");
        r.str(panel_presets::profile(i));
        r.add("}");
    }
    r.add("]}");
    reply_ok(id, &r);
}

void presets_document(const char* id) {
    if (!library_ready())
        return reply_err(id, "presets unavailable");
    auto text = psram_alloc<char>(panel_presets::json_capacity());
    if (!text)
        return reply_err(id, "out of memory");
    const std::size_t length = panel_presets::to_json(text.get(), panel_presets::json_capacity());
    if (!length)
        return reply_err(id, panel_presets::error()[0] ? panel_presets::error() : "no presets");
    reply_document(id, text.get(), length);
}

void setlist(const char* id) {
    if (!library_ready())
        return reply_err(id, "setlist unavailable");
    Reply r(kReplyMax);
    r.add("{\"on\":%s,\"max\":%u,\"songs\":[", coyopedal_setlist_flag() ? "true" : "false",
          COYOPEDAL_SETLIST_MAX);
    for (unsigned i = 0; i < coyopedal_setlist_count(); ++i) {
        const auto* e = coyopedal_setlist_entry(i);
        r.add("%s{\"song\":", i ? "," : "");
        r.str(e->song);
        r.add(",\"preset\":");
        r.str(e->preset);
        r.add("}");
    }
    r.add("]}");
    reply_ok(id, &r);
}

// ---- Writes ----

struct Edit {
    enum Kind : std::uint8_t {
        Param,
        Enable,
        Route,
        Engage,
        Tuner,
        Cabinet,
        Model,
        Load,
        Save,
        SaveAs,
        Rename,
        Delete,
        Move,
        Song,
        ImportPresets,
        StoreSetlist,
    } kind;
    long a, b, c;
    char name[32];
    const char* text;
    std::size_t length;
    coyopedal_setlist_entry_t* entries;
    unsigned count;
    bool on;
    bool ok;
    char error[96];
};

void apply_edit(void* p) {
    auto* e = static_cast<Edit*>(p);
    e->ok = false;
    switch (e->kind) {
    case Edit::Param:
        e->ok = coyopedal_ui_control_set_param(
            static_cast<uint8_t>(e->a), static_cast<uint8_t>(e->b), static_cast<int16_t>(e->c));
        break;
    case Edit::Enable:
        e->ok = coyopedal_ui_control_set_enabled(static_cast<uint8_t>(e->a), e->b != 0);
        break;
    case Edit::Route:
        e->ok = coyopedal_fx_route_valid(static_cast<uint32_t>(e->a));
        if (e->ok) {
            coyopedal_fx_set_route(static_cast<uint32_t>(e->a));
            coyopedal_stage_preset_changed();
        }
        break;
    case Edit::Engage:
        e->ok = coyopedal_ui_control_set_engaged(e->a != 0);
        break;
    case Edit::Tuner:
        e->ok = coyopedal_ui_control_set_tuner(e->a != 0);
        break;
    case Edit::Cabinet: {
        coyopedal_cabinet_setting_t cab{};
        pedalboard_cabinet_setting(&cab);
        cab.enabled = e->a != 0;
        cab.level = static_cast<int16_t>(e->b);
        e->ok = pedalboard_cabinet_apply(&cab, e->error, sizeof e->error);
        break;
    }
    case Edit::Model:
        e->ok = static_cast<unsigned>(e->a) == coyopedal_active_model() ||
                coyopedal_ui_control_set_model(static_cast<unsigned>(e->a));
        if (!e->ok)
            std::snprintf(e->error, sizeof e->error, "%s", coyopedal_last_model_error());
        break;
    case Edit::Load:
        e->ok = panel_presets::load(static_cast<unsigned>(e->a));
        if (e->ok)
            coyopedal_stage_preset_changed();
        break;
    case Edit::Save:
        e->ok = panel_presets::save();
        break;
    case Edit::SaveAs:
        e->ok = panel_presets::add(e->name);
        if (e->ok)
            coyopedal_stage_preset_changed();
        break;
    case Edit::Rename:
        e->ok = panel_presets::rename(static_cast<unsigned>(e->a), e->name);
        break;
    case Edit::Delete:
        // Playing: the panel's erase also moves off a deleted active preset.
        e->ok = g_audio ? panel_presets::erase(static_cast<unsigned>(e->a))
                        : panel_presets::erase_stored(static_cast<unsigned>(e->a));
        break;
    case Edit::Move:
        e->ok = panel_presets::move(static_cast<unsigned>(e->a), static_cast<unsigned>(e->b));
        break;
    case Edit::Song:
        e->ok = coyopedal_stage_select_song(static_cast<int>(e->a));
        if (!e->ok)
            std::snprintf(e->error, sizeof e->error, "no such song");
        break;
    case Edit::ImportPresets:
        e->ok = panel_presets::from_json(e->text, e->length);
        break;
    case Edit::StoreSetlist:
        e->ok = coyopedal_setlist_store(e->entries, e->count, e->on);
        if (!e->ok)
            std::snprintf(e->error, sizeof e->error, "the setlist could not be saved");
        break;
    }
    if (!e->ok && !e->error[0])
        std::snprintf(e->error, sizeof e->error, "%s",
                      panel_presets::error()[0] ? panel_presets::error() : "refused");
}

bool edit(const char* id, Edit& e, bool live_only) {
    if (live_only && !g_audio) {
        reply_err(id, "the pedal is in maintenance mode");
        return false;
    }
    if (!library_ready()) {
        reply_err(id, "library unavailable");
        return false;
    }
    if (!run_safely(apply_edit, &e)) {
        reply_err(id, "the pedal is busy; try again");
        return false;
    }
    if (!e.ok) {
        reply_err(id, e.error);
        return false;
    }
    return true;
}

// ---- Uploads: UPLOAD <kind> <bytes> [name], CHUNK <base64>..., COMMIT ----

struct Upload {
    enum Kind : std::uint8_t { None, Presets, Setlist, Model } kind{None};
    Psram<std::uint8_t> data;
    std::size_t size{}, received{};
    char id[24]{};
    char name[32]{};
} g_upload;

void upload_reset() {
    g_upload.data.reset();
    g_upload = {};
}

void upload_begin(const char* id, char* args) {
    upload_reset();
    const char* kind = next_word(args);
    long size = 0;
    if (!kind || !parse_int(next_word(args), size) || size <= 0)
        return reply_err(id, "UPLOAD <presets|setlist|model> <bytes> [id] [name]");
    std::size_t limit = 0;
    if (!std::strcmp(kind, "presets")) {
        g_upload.kind = Upload::Presets;
        limit = panel_presets::json_capacity();
    } else if (!std::strcmp(kind, "setlist")) {
        g_upload.kind = Upload::Setlist;
        limit = 8192;
    } else if (!std::strcmp(kind, "model")) {
        if (g_audio)
            return reply_err(id, "models are added in maintenance mode (MODE maintenance)");
        g_upload.kind = Upload::Model;
        limit = kModelMax;
        const char* model_id = next_word(args);
        const char* name = next_word(args);
        if (!model_id || !*model_id)
            return reply_err(id, "a model upload needs an id");
        decode_name(model_id, g_upload.id, sizeof g_upload.id);
        decode_name(name ? name : model_id, g_upload.name, sizeof g_upload.name);
    } else {
        return reply_err(id, "unknown upload kind");
    }
    if (static_cast<std::size_t>(size) > limit) {
        upload_reset();
        return reply_err(id, "too large");
    }
    g_upload.size = static_cast<std::size_t>(size);
    std::size_t allocation = g_upload.size + 1U;
    if (g_upload.kind == Upload::Model)
        allocation = std::max(allocation, coyopedal_model_staging_bytes() + 1U);
    g_upload.data = psram_alloc<std::uint8_t>(allocation);
    if (!g_upload.data) {
        upload_reset();
        return reply_err(id, "out of memory");
    }
    reply_ok(id);
}

void upload_chunk(const char* id, const char* base64) {
    if (g_upload.kind == Upload::None)
        return reply_err(id, "no upload in progress");
    std::size_t written = 0;
    const std::size_t room = g_upload.size - g_upload.received;
    if (mbedtls_base64_decode(g_upload.data.get() + g_upload.received, room, &written,
                              reinterpret_cast<const unsigned char*>(base64),
                              std::strlen(base64)) != 0) {
        upload_reset();
        return reply_err(id, "bad chunk; upload cancelled");
    }
    g_upload.received += written;
    Reply r(32);
    r.add("{\"received\":%u}", static_cast<unsigned>(g_upload.received));
    reply_ok(id, &r);
}

bool looks_like_json(const std::uint8_t* data, std::size_t length) {
    for (std::size_t i = 0; i < length; ++i) {
        if (std::isspace(data[i]))
            continue;
        return data[i] == '{';
    }
    return false;
}

void commit_model(const char* id) {
    char error[160]{};
    std::uint8_t* model = g_upload.data.get();
    std::size_t length = g_upload.size;
    Psram<std::uint8_t> parsed;
    if (looks_like_json(model, length)) {
        // The pedal parses the .nam itself; the host never converts it.
        parsed = psram_alloc<std::uint8_t>(coyopedal_model_staging_bytes());
        if (!parsed)
            return reply_err(id, "not enough memory to convert this model");
        if (!pedalboard_parse_nam(reinterpret_cast<const char*>(model), length, parsed.get(),
                                  coyopedal_model_staging_bytes(), error, sizeof error)) {
            char message[200];
            std::snprintf(message, sizeof message, "this .nam can't be used: %s", error);
            return reply_err(id, message);
        }
        g_upload.data.reset();
        model = parsed.get();
        length = coyopedal_model_raw_bytes();
    }
    char message[256]{};
    const int status =
        coyopedal_model_store(model, length, g_upload.id, g_upload.name, message, sizeof message);
    if (status != 200)
        return reply_err(id, message[0] ? message : "model store failed");
    send_line(id, "ok", message, std::strlen(message));
}

void commit_setlist(const char* id) {
    // "1" or "0" on the first line, then "song<TAB>preset" per line: the
    // portal's format, so one parser shape serves both.
    auto entries = std::make_unique<coyopedal_setlist_entry_t[]>(COYOPEDAL_SETLIST_MAX);
    Edit e{};
    e.kind = Edit::StoreSetlist;
    e.entries = entries.get();
    e.on = true;
    char* text = reinterpret_cast<char*>(g_upload.data.get());
    bool first = true;
    for (char* line = text; line && *line;) {
        char* next = std::strchr(line, '\n');
        if (next)
            *next++ = 0;
        const std::size_t n = std::strlen(line);
        if (n && line[n - 1] == '\r')
            line[n - 1] = 0;
        if (first) {
            e.on = line[0] == '1';
            first = false;
        } else if (line[0]) {
            if (e.count >= COYOPEDAL_SETLIST_MAX)
                return reply_err(id, "a setlist holds 60 songs");
            char* tab = std::strchr(line, '\t');
            if (tab)
                *tab++ = 0;
            auto& entry = entries[e.count++];
            entry = {};
            std::snprintf(entry.song, sizeof entry.song, "%s", line);
            std::snprintf(entry.preset, sizeof entry.preset, "%s", tab ? tab : "");
        }
        line = next;
    }
    if (edit(id, e, false))
        setlist(id);
}

void upload_commit(const char* id) {
    if (g_upload.kind == Upload::None)
        return reply_err(id, "no upload in progress");
    if (g_upload.received != g_upload.size) {
        upload_reset();
        return reply_err(id, "upload incomplete; cancelled");
    }
    g_upload.data.get()[g_upload.size] = 0;
    switch (g_upload.kind) {
    case Upload::Presets: {
        Edit e{};
        e.kind = Edit::ImportPresets;
        e.text = reinterpret_cast<const char*>(g_upload.data.get());
        e.length = g_upload.size;
        if (edit(id, e, false))
            presets(id);
        break;
    }
    case Upload::Setlist:
        commit_setlist(id);
        break;
    case Upload::Model:
        commit_model(id);
        break;
    case Upload::None:
        break;
    }
    upload_reset();
}

// ---- Dispatch ----

void handle(char* line) {
    if (*line != '~')
        return; // not for us (a terminal user typing, or noise)
    char* cursor = line + 1;
    char* id = next_word(cursor);
    char* verb = next_word(cursor);
    if (!id || !verb)
        return;
    g_host_seen_us.store(esp_timer_get_time(), std::memory_order_relaxed);
    long a = 0, b = 0, c = 0;
    Edit e{};
    if (!std::strcmp(verb, "HELLO")) {
        hello(id);
    } else if (!std::strcmp(verb, "BYE")) {
        g_host_seen_us.store(0, std::memory_order_relaxed);
        reply_ok(id);
    } else if (!std::strcmp(verb, "PING")) {
        reply_ok(id);
    } else if (!std::strcmp(verb, "STATE")) {
        state(id);
    } else if (!std::strcmp(verb, "MODELS")) {
        if (library_ready())
            models(id);
        else
            reply_err(id, "library unavailable");
    } else if (!std::strcmp(verb, "PRESETS")) {
        presets(id);
    } else if (!std::strcmp(verb, "PRESETS_DOC")) {
        presets_document(id);
    } else if (!std::strcmp(verb, "SETLIST")) {
        setlist(id);
    } else if (!std::strcmp(verb, "SET")) {
        if (!parse_int(next_word(cursor), a) || !parse_int(next_word(cursor), b) ||
            !parse_int(next_word(cursor), c))
            return reply_err(id, "SET <block> <param> <value>");
        e.kind = Edit::Param, e.a = a, e.b = b, e.c = c;
        if (edit(id, e, true))
            reply_ok(id);
    } else if (!std::strcmp(verb, "ENABLE")) {
        if (!parse_int(next_word(cursor), a) || !parse_int(next_word(cursor), b))
            return reply_err(id, "ENABLE <block> <0|1>");
        e.kind = Edit::Enable, e.a = a, e.b = b;
        if (edit(id, e, true))
            reply_ok(id);
    } else if (!std::strcmp(verb, "ROUTE")) {
        if (!parse_int(next_word(cursor), a))
            return reply_err(id, "ROUTE <word>");
        e.kind = Edit::Route, e.a = a;
        if (edit(id, e, true))
            reply_ok(id);
    } else if (!std::strcmp(verb, "ENGAGE") || !std::strcmp(verb, "TUNER")) {
        if (!parse_int(next_word(cursor), a))
            return reply_err(id, "expects 0 or 1");
        e.kind = verb[0] == 'E' ? Edit::Engage : Edit::Tuner, e.a = a;
        if (edit(id, e, true))
            reply_ok(id);
    } else if (!std::strcmp(verb, "CAB")) {
        if (!parse_int(next_word(cursor), a) || !parse_int(next_word(cursor), b))
            return reply_err(id, "CAB <0|1> <level>");
        e.kind = Edit::Cabinet, e.a = a, e.b = b;
        if (edit(id, e, true))
            reply_ok(id);
    } else if (!std::strcmp(verb, "MODEL")) {
        if (!parse_int(next_word(cursor), a) || a < 0)
            return reply_err(id, "MODEL <index>");
        e.kind = Edit::Model, e.a = a;
        if (edit(id, e, true))
            reply_ok(id);
    } else if (!std::strcmp(verb, "LOAD")) {
        if (!parse_int(next_word(cursor), a) || a < 0)
            return reply_err(id, "LOAD <preset>");
        e.kind = Edit::Load, e.a = a;
        if (edit(id, e, true))
            reply_ok(id);
    } else if (!std::strcmp(verb, "SAVE")) {
        e.kind = Edit::Save;
        if (edit(id, e, true))
            presets(id);
    } else if (!std::strcmp(verb, "SAVEAS")) {
        const char* name = next_word(cursor);
        if (!name)
            return reply_err(id, "SAVEAS <name>");
        e.kind = Edit::SaveAs;
        decode_name(name, e.name, 24);
        if (edit(id, e, true))
            presets(id);
    } else if (!std::strcmp(verb, "RENAME")) {
        const bool ok = parse_int(next_word(cursor), a);
        const char* name = next_word(cursor);
        if (!ok || !name)
            return reply_err(id, "RENAME <preset> <name>");
        e.kind = Edit::Rename, e.a = a;
        decode_name(name, e.name, 24);
        if (edit(id, e, false))
            presets(id);
    } else if (!std::strcmp(verb, "DELETE")) {
        if (!parse_int(next_word(cursor), a))
            return reply_err(id, "DELETE <preset>");
        e.kind = Edit::Delete, e.a = a;
        if (edit(id, e, false))
            presets(id);
    } else if (!std::strcmp(verb, "MOVE")) {
        if (!parse_int(next_word(cursor), a) || !parse_int(next_word(cursor), b))
            return reply_err(id, "MOVE <from> <to>");
        e.kind = Edit::Move, e.a = a, e.b = b;
        if (edit(id, e, false))
            presets(id);
    } else if (!std::strcmp(verb, "SONG")) {
        if (!parse_int(next_word(cursor), a))
            return reply_err(id, "SONG <index>");
        e.kind = Edit::Song, e.a = a;
        if (edit(id, e, true))
            reply_ok(id);
    } else if (!std::strcmp(verb, "UPLOAD")) {
        upload_begin(id, cursor);
    } else if (!std::strcmp(verb, "CHUNK")) {
        const char* data = next_word(cursor);
        upload_chunk(id, data ? data : "");
    } else if (!std::strcmp(verb, "COMMIT")) {
        upload_commit(id);
    } else if (!std::strcmp(verb, "DELMODEL")) {
        const char* model_id = next_word(cursor);
        if (g_audio)
            return reply_err(id, "models are removed in maintenance mode");
        if (!model_id)
            return reply_err(id, "DELMODEL <id>");
        const int status = coyopedal_model_delete(model_id);
        if (status != 200)
            return reply_err(id, status == 404 ? "no such model" : "delete failed");
        reply_ok(id);
    } else if (!std::strcmp(verb, "TELEMETRY")) {
        if (!g_audio || !parse_int(next_word(cursor), a))
            return reply_err(id, "TELEMETRY <0|1> while playing");
        usb_audio_set_cycle_telemetry(a != 0);
        reply_ok(id);
    } else if (!std::strcmp(verb, "MODE")) {
        const char* mode = next_word(cursor);
        const bool want_audio = mode && !std::strcmp(mode, "audio");
        if (!mode || (!want_audio && std::strcmp(mode, "maintenance")))
            return reply_err(id, "MODE <audio|maintenance>");
        if (want_audio == g_audio)
            return reply_ok(id);
        reply_ok(id);
        // The mode worker writes the boot flags and restarts, as the BOOT
        // button and the portal's "back to playing" do.
        coyopedal_remote_toggle_mode();
    } else if (!std::strcmp(verb, "REBOOT")) {
        reply_ok(id);
        vTaskDelay(pdMS_TO_TICKS(100));
        esp_restart();
    } else {
        reply_err(id, "unknown command");
    }
}

void link_task(void*) {
    auto line = psram_alloc<char>(kLineMax);
    std::size_t length = 0;
    bool overflow = false;
    std::uint8_t chunk[256];
    for (;;) {
        const int got = usb_serial_jtag_read_bytes(chunk, sizeof chunk, pdMS_TO_TICKS(1000));
        for (int i = 0; i < got; ++i) {
            const char c = static_cast<char>(chunk[i]);
            if (c == '\n' || c == '\r') {
                if (length && !overflow) {
                    line.get()[length] = 0;
                    handle(line.get());
                }
                length = 0;
                overflow = false;
            } else if (length + 1 < kLineMax) {
                line.get()[length++] = c;
            } else {
                overflow = true;
            }
        }
    }
}
} // namespace

extern "C" void coyopedal_usb_link_start(bool audio) {
    g_audio = audio;
    if (!usb_serial_jtag_is_driver_installed()) {
        // Small rings: replies are written in pieces as the host drains them.
        usb_serial_jtag_driver_config_t config{};
        config.rx_buffer_size = 1024;
        config.tx_buffer_size = 1024;
        if (usb_serial_jtag_driver_install(&config) != ESP_OK) {
            ESP_LOGE(kTag, "USB Serial/JTAG driver unavailable; desktop link off");
            return;
        }
    }
    // The console goes through the same driver, so log output and replies
    // share one ring instead of racing two writers on the hardware FIFO.
    usb_serial_jtag_vfs_use_driver();
    g_write_lock = xSemaphoreCreateMutex();
    g_previous_vprintf = esp_log_set_vprintf(link_vprintf);
    // A PSRAM stack: anything that writes flash is handed to the UI task or to
    // an internal-stack worker (run_safely).
    if (xTaskCreatePinnedToCoreWithCaps(link_task, "usb_link", 8192, nullptr, 2, nullptr, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGE(kTag, "desktop link task did not start");
        return;
    }
    ESP_LOGI(kTag, "desktop link ready (%s)", audio ? "playing" : "maintenance");
}
#else
extern "C" void coyopedal_usb_link_start(bool) {}
#endif
