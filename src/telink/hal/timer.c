#include "hal/timer.h"
#pragma pack(push, 1)
#include "tl_common.h"
#pragma pack(pop)

#include "telink_size_t_hack.h"

#include "millis_clock.h"
#include "telink_zigbee_hal.h"
#include <stdint.h>

#if defined(CLOCK_32K_EXT_CRYSTAL) && CLOCK_32K_EXT_CRYSTAL
#define TIMER_32K_IS_CRYSTAL    1
#else
#define TIMER_32K_IS_CRYSTAL    0
#endif

// clock_time() is a 32-bit counter of 16 MHz ticks that wraps every 268 seconds, and it does not
// count through sleep. Dividing it gave a millisecond value that jumped back at each wrap, which
// broke every "now - then" in the callers (false long presses and multi presses, a fast poll
// period that never ends).
// The clock now accumulates elapsed ticks while awake (app_task() calls hal_millis() in every
// main loop round, far more often than once per wrap) and adds the time spent asleep from the
// 32 kHz timer: the main loop calls telink_timer_before_sleep() / telink_timer_after_sleep()
// around every sleep, and real_main() calls telink_timer_after_sleep() after a wake-up from deep
// sleep with retention. The state lives in retained RAM. The millisecond value wraps at 2^32,
// where the callers' unsigned differences stay correct.
// Not interrupt safe: it is only called from the main loop and from tasks.
static millis_clock_t millis_clock;

void hal_delay_ms(uint32_t ms) {
    sleep_us(ms * 1000);
}

uint32_t hal_millis() {
    return millis_clock_update(&millis_clock, clock_time());
}

void telink_timer_before_sleep(void) {
    millis_clock_before_sleep(&millis_clock, clock_time(), pm_get_32k_tick());
}

void telink_timer_after_sleep(void) {
    if (millis_clock.sleep_pending) {
        millis_clock_after_sleep(&millis_clock, clock_time(), pm_get_32k_tick(),
                                 TIMER_32K_IS_CRYSTAL);
    }
}
