#include "hal/timer.h"
#include "sl_sleeptimer.h"


// The 32-bit tick counter wraps long before 2^32 ms (after about 36 hours at 32768 Hz), and
// converting it alone made the time jump back to 0 there; the 64-bit count does not wrap.
uint32_t hal_millis() {
    static uint32_t last_ms = 0;
    uint64_t        ms;

    if (sl_sleeptimer_tick64_to_ms(sl_sleeptimer_get_tick_count64(), &ms) ==
        SL_STATUS_OK) {
        last_ms = (uint32_t)ms; // wraps after 2^32 ms like on the other platforms
    }
    return last_ms;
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
