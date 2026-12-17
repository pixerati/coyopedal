// The browser has no knobs and no stomp switch, so the stage UI
// (src/native/ui/stage_ui.cpp) is not built for it. board_bridge.cpp still asks
// about them; these answers say "not fitted", which keeps the touch screens the
// browser shows and hides the stage ones, exactly as on a board without knobs.
#include <cstddef>

#include "encoders.h"
#include "stage_ui.h"

extern "C" bool coyopedal_stomp_present(void) {
    return false;
}

bool coyopedal_stage_present() {
    return false;
}
unsigned coyopedal_stage_revision() {
    return 0;
}
void coyopedal_stage_run_jobs() {}
double coyopedal_stage_get(int) {
    return 0;
}
void coyopedal_stage_label(int, unsigned, char* out, std::size_t capacity) {
    if (out != nullptr && capacity > 0) {
        out[0] = '\0';
    }
}
void coyopedal_stage_action(int, int, double) {}
const char* coyopedal_stage_stomp_name() {
    return "";
}
void coyopedal_stage_next_stomp() {}
void coyopedal_stage_preset_changed() {}
