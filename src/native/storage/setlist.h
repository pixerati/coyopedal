#pragma once
// The show's running order: up to 60 songs, each naming the preset it uses.
// Typed in the maintenance portal and stepped through on stage with the right
// knob or the stomp switch. Kept in the first 4 KB sector of the "storage"
// partition (NVS is too small to hold it twice during a write); whether the
// stage uses it is a flag in NVS.
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define COYOPEDAL_SETLIST_MAX 60
#define COYOPEDAL_SETLIST_SONG_MAX 32
#define COYOPEDAL_SETLIST_PRESET_MAX 24

typedef struct {
    char song[COYOPEDAL_SETLIST_SONG_MAX];
    char preset[COYOPEDAL_SETLIST_PRESET_MAX];
} coyopedal_setlist_entry_t;

// Reads the list and the on/off flag. Flash and NVS: call from an
// internal-RAM stack (the boot task, or a worker).
bool coyopedal_setlist_init(void);
unsigned coyopedal_setlist_count(void);
// Never null: an index past the end gives an empty entry.
const coyopedal_setlist_entry_t* coyopedal_setlist_entry(unsigned index);
// The player's switch, whatever the list holds.
bool coyopedal_setlist_flag(void);
// The switch is on and there is something to step through.
bool coyopedal_setlist_active(void);
// Internal-RAM stack only (NVS write).
bool coyopedal_setlist_set_flag(bool on);
// Replaces the list and the flag. Internal-RAM stack only (flash erase/write).
bool coyopedal_setlist_store(const coyopedal_setlist_entry_t* entries, unsigned count, bool on);
// Moves whenever the list or the flag changes.
unsigned coyopedal_setlist_revision(void);

#ifdef __cplusplus
}
#endif
