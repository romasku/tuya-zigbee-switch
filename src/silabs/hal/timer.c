#include "hal/timer.h"
#include "sl_sleeptimer.h"

// The 32-bit sleeptimer tick counter wraps after ~36h (32768 Hz), and
// converting it to ms then jumps back to 0 long before 2^32 ms. Use the
// 64-bit tick count so hal_millis() wraps cleanly at 2^32 ms (~49 days),
// which all "now - then" comparisons rely on.
uint32_t hal_millis() {
    uint64_t ms = 0;

    sl_sleeptimer_tick64_to_ms(sl_sleeptimer_get_tick_count64(), &ms);
    return (uint32_t)ms;
}
