#pragma once
// Flash writes and NVS commits abort on a task whose stack is in PSRAM (the
// cache is off while they run). The portal's HTTP task and the encoder task
// have PSRAM stacks, so they hand such work to this: fn(arg) runs on a
// short-lived task with an internal-RAM stack, and the caller waits for it.
#ifdef __cplusplus
extern "C" {
#endif
#include <stdbool.h>
bool coyopedal_run_internal(void (*fn)(void*), void* arg, unsigned stack_bytes);
#ifdef __cplusplus
}
#endif
