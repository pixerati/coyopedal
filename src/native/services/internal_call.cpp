#include "internal_call.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

namespace {
struct Call {
    void (*fn)(void*);
    void* arg;
    SemaphoreHandle_t done;
};
void trampoline(void* p) {
    auto* call = static_cast<Call*>(p);
    call->fn(call->arg);
    xSemaphoreGive(call->done);
    vTaskDelete(nullptr);
}
} // namespace

extern "C" bool coyopedal_run_internal(void (*fn)(void*), void* arg, unsigned stack_bytes) {
    Call call{fn, arg, xSemaphoreCreateBinary()};
    if (!call.done)
        return false;
    // xTaskCreatePinnedToCore allocates the stack from internal RAM.
    const bool started = xTaskCreatePinnedToCore(trampoline, "internal_call", stack_bytes, &call, 4,
                                                 nullptr, 0) == pdPASS;
    if (started)
        xSemaphoreTake(call.done, portMAX_DELAY);
    vSemaphoreDelete(call.done);
    return started;
}
