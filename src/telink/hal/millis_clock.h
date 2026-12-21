#ifndef _TELINK_MILLIS_CLOCK_H_
#define _TELINK_MILLIS_CLOCK_H_

#include <stdint.h>

// Arithmetic of the Telink millisecond clock (hal_millis()). It does not depend on the SDK, so that
// host tests can check it.
//
// Awake time is counted from the 32-bit system timer (16 MHz, wraps every 268 seconds): every
// update adds the ticks elapsed since the previous one, so updates must come at least once per
// wrap. Sleep time is counted from the 32 kHz timer, which keeps running in suspend and in deep
// sleep with retention, with the same conversion the SDK uses for its own timers: what the system
// timer shows after a wake-up is not relied upon.

#define MILLIS_CLOCK_SYS_TICKS_PER_MS    16000u

typedef struct {
    uint32_t sys_tick;       // system timer value accounted up to
    uint32_t rest_ticks;     // system timer ticks short of a whole millisecond
    uint32_t millis;         // the clock; wraps at 2^32, callers compare by unsigned difference
    uint32_t sleep_tick_32k; // 32 kHz timer value when the sleep was prepared
    uint8_t  sleep_pending;
} millis_clock_t;

static inline void millis_clock_add_sys_ticks(millis_clock_t *clock, uint32_t ticks) {
    clock->millis     += ticks / MILLIS_CLOCK_SYS_TICKS_PER_MS;
    clock->rest_ticks += ticks % MILLIS_CLOCK_SYS_TICKS_PER_MS;
    if (clock->rest_ticks >= MILLIS_CLOCK_SYS_TICKS_PER_MS) {
        clock->rest_ticks -= MILLIS_CLOCK_SYS_TICKS_PER_MS;
        clock->millis++;
    }
}

// Accounts the system timer up to sys_tick and returns the clock. While a sleep is pending the
// interval is left to millis_clock_after_sleep(), so that it is not counted twice.
static inline uint32_t millis_clock_update(millis_clock_t *clock, uint32_t sys_tick) {
    if (!clock->sleep_pending) {
        millis_clock_add_sys_ticks(clock, sys_tick - clock->sys_tick);
        clock->sys_tick = sys_tick;
    }
    return clock->millis;
}

static inline void millis_clock_before_sleep(millis_clock_t *clock, uint32_t sys_tick,
                                             uint32_t tick_32k) {
    millis_clock_update(clock, sys_tick);
    clock->sleep_tick_32k = tick_32k;
    clock->sleep_pending  = 1;
}

// Adds the time since millis_clock_before_sleep() as measured by the 32 kHz timer and restarts
// the system timer reference at sys_tick, whatever the system timer did meanwhile.
// crystal_32k: 1 for the external 32768 Hz crystal, 0 for the internal 32000 Hz RC oscillator.
static inline void millis_clock_after_sleep(millis_clock_t *clock, uint32_t sys_tick,
                                            uint32_t tick_32k, int crystal_32k) {
    if (!clock->sleep_pending) {
        return;
    }
    uint32_t ticks_32k = tick_32k - clock->sleep_tick_32k;
    uint32_t ms;
    uint32_t rest_sys_ticks;

    if (crystal_32k) {
        // 4096 ticks are exactly 125 ms
        uint32_t rest = ticks_32k % 4096;
        ms             = (ticks_32k / 4096) * 125 + (rest * 125) / 4096;
        rest_sys_ticks = ((rest * 125) % 4096) * 125 / 32; // (x / 4096 ms) * 16000 ticks/ms
    } else {
        // 32 ticks are 1 ms
        ms             = ticks_32k / 32;
        rest_sys_ticks = (ticks_32k % 32) * (MILLIS_CLOCK_SYS_TICKS_PER_MS / 32);
    }
    clock->millis += ms;
    millis_clock_add_sys_ticks(clock, rest_sys_ticks);
    clock->sys_tick      = sys_tick;
    clock->sleep_pending = 0;
}

#endif
