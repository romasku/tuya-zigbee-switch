#include "hal/timer.h"
#include "sl_sleeptimer.h"


uint32_t hal_millis() {
    return sl_sleeptimer_tick_to_ms(sl_sleeptimer_get_tick_count());
}

void hal_delay_ms(uint32_t ms) {
    uint32_t ticks;

    if (sl_sleeptimer_ms32_to_tick(ms, &ticks) != SL_STATUS_OK) {
        ticks = UINT32_MAX;
    }
    // Polls the counter, so it also works before interrupts are serviced
    uint32_t start = sl_sleeptimer_get_tick_count();
    while ((uint32_t)(sl_sleeptimer_get_tick_count() - start) < ticks) {
    }
}
