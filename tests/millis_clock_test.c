// Host test of the Telink millisecond clock arithmetic (src/telink/hal/millis_clock.h).
// Usage: millis_clock_test <scenario>; prints FAIL lines and exits with 1 on a failure.

#include "telink/hal/millis_clock.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define TICKS_PER_MS    16000ull

static int failures = 0;

#define CHECK_EQ(actual, expected)                                                  \
        do {                                                                        \
            unsigned long long a_ = (unsigned long long)(actual);                   \
            unsigned long long e_ = (unsigned long long)(expected);                 \
            if (a_ != e_) {                                                         \
                printf("FAIL line %d: %s = %llu, expected %llu\n", __LINE__,        \
                       #actual, a_, e_);                                            \
                failures++;                                                         \
            }                                                                       \
        } while (0)

static uint32_t lcg_state = 12345;

static uint32_t lcg_next(void) {
    lcg_state = lcg_state * 1103515245u + 12345u;
    return lcg_state;
}

// Many wraps of the 16 MHz timer, with an update after each step of up to one full wrap.
static void scenario_timer_wraps(void) {
    millis_clock_t clock;

    memset(&clock, 0, sizeof(clock));
    uint32_t sys   = 0;
    uint64_t total = 0;

    for (int i = 0; i < 100000; i++) {
        uint32_t step = lcg_next() % 0x40000000u;
        if (i % 10 == 0) {
            step = 0xFFFFFFFFu; // longest gap between two updates that can be measured
        }
        sys   += step;
        total += step;
        CHECK_EQ(millis_clock_update(&clock, sys), (uint32_t)(total / TICKS_PER_MS));
    }
}

// Sleep of ticks_32k ticks that lasts expected_sys_ticks of the 16 MHz timer.
static void check_sleep(int crystal, uint32_t ticks_32k, uint64_t expected_sys_ticks) {
    millis_clock_t clock;

    memset(&clock, 0, sizeof(clock));
    uint32_t sys = 0x89ABCDEFu;

    uint32_t before = millis_clock_update(&clock, sys);
    uint32_t rest   = clock.rest_ticks;

    millis_clock_before_sleep(&clock, sys, 0xFFFF0000u); // the 32 kHz timer wraps as well
    // what the 16 MHz timer shows after the wake-up must not matter
    uint32_t sys_after = 0x01234567u;
    millis_clock_after_sleep(&clock, sys_after, 0xFFFF0000u + ticks_32k, crystal);

    uint64_t total = rest + expected_sys_ticks;
    CHECK_EQ(clock.millis - before, (uint32_t)(total / TICKS_PER_MS));
    CHECK_EQ(clock.rest_ticks, (uint32_t)(total % TICKS_PER_MS));
    // awake time after the sleep counts from the new reference
    CHECK_EQ(millis_clock_update(&clock, sys_after + 5 * 16000) - before,
             (uint32_t)((total + 5 * TICKS_PER_MS) / TICKS_PER_MS));
}

// Sleeps longer than a wrap of the 16 MHz timer, internal 32 kHz RC (32000 Hz).
static void scenario_sleep_rc(void) {
    check_sleep(0, 32000u * 600, 600000ull * TICKS_PER_MS);         // 10 minutes
    check_sleep(0, 32000u * 7200, 7200000ull * TICKS_PER_MS);       // 2 hours
    check_sleep(0, 32000u * 600 + 7, 600000ull * TICKS_PER_MS + 3500); // + 218.75 us

    // the sub-millisecond part is kept
    millis_clock_t clock;
    memset(&clock, 0, sizeof(clock));
    millis_clock_before_sleep(&clock, 0, 0);
    millis_clock_after_sleep(&clock, 0, 7, 0);
    CHECK_EQ(clock.millis, 0);
    CHECK_EQ(clock.rest_ticks, 3500);
    CHECK_EQ(millis_clock_update(&clock, 12500), 1);
    CHECK_EQ(clock.rest_ticks, 0);
}

// Same with the external 32768 Hz crystal.
static void scenario_sleep_crystal(void) {
    check_sleep(1, 32768u * 600, 600000ull * TICKS_PER_MS);   // 10 minutes
    check_sleep(1, 32768u * 7200, 7200000ull * TICKS_PER_MS); // 2 hours

    millis_clock_t clock;
    memset(&clock, 0, sizeof(clock));
    millis_clock_before_sleep(&clock, 0, 0);
    millis_clock_after_sleep(&clock, 0, 4096, 1); // exactly 125 ms
    CHECK_EQ(clock.millis, 125);
    CHECK_EQ(clock.rest_ticks, 0);

    memset(&clock, 0, sizeof(clock));
    millis_clock_before_sleep(&clock, 0, 0);
    millis_clock_after_sleep(&clock, 0, 4095, 1); // 124.9695 ms
    CHECK_EQ(clock.millis, 124);
    CHECK_EQ(clock.rest_ticks, 15511);
}

// A suspend during which the 16 MHz timer advanced by the slept time or stood still gives the
// same clock; a read while the sleep is pending does not count the interval twice.
static void scenario_suspend(void) {
    millis_clock_t advanced, stood;

    memset(&advanced, 0, sizeof(advanced));
    memset(&stood, 0, sizeof(stood));
    uint32_t sys = 0xFFF00000u; // the 16 MHz timer wraps during the sleep

    millis_clock_update(&advanced, sys);
    millis_clock_update(&stood, sys);
    millis_clock_before_sleep(&advanced, sys, 1000);
    millis_clock_before_sleep(&stood, sys, 1000);
    millis_clock_after_sleep(&advanced, sys + 1000 * 16000, 1000 + 32000, 0);
    millis_clock_after_sleep(&stood, sys, 1000 + 32000, 0);
    CHECK_EQ(advanced.millis, stood.millis);
    CHECK_EQ(millis_clock_update(&advanced, sys + 1005 * 16000),
             millis_clock_update(&stood, sys + 5 * 16000));

    millis_clock_t clock;
    memset(&clock, 0, sizeof(clock));
    millis_clock_before_sleep(&clock, 0, 0);
    CHECK_EQ(millis_clock_update(&clock, 500 * 16000), 0);
    millis_clock_after_sleep(&clock, 1000 * 16000, 1000 * 32, 0);
    CHECK_EQ(clock.millis, 1000);
    CHECK_EQ(millis_clock_update(&clock, 1000 * 16000), 1000);

    // after_sleep without before_sleep (a deep sleep wake-up after a full reset) does nothing
    millis_clock_after_sleep(&clock, 0, 123456, 0);
    CHECK_EQ(millis_clock_update(&clock, 1000 * 16000), 1000);
}

// The millisecond value wraps at 2^32; unsigned differences across the wrap stay right.
static void scenario_millis_wrap(void) {
    millis_clock_t clock;

    memset(&clock, 0, sizeof(clock));
    clock.millis = 0xFFFFFFFFu - 999;
    uint32_t sys  = 0;
    uint32_t then = millis_clock_update(&clock, sys);

    uint32_t prev = then;
    for (int i = 1; i <= 2000; i++) {
        sys += 16000;
        uint32_t now = millis_clock_update(&clock, sys);
        CHECK_EQ((uint32_t)(now - prev), 1);
        CHECK_EQ((uint32_t)(now - then), (uint32_t)i);
        prev = now;
    }
    CHECK_EQ(prev, 1000);

    // across the wrap during a sleep
    clock.millis = 0xFFFFFFFFu - 99;
    then         = millis_clock_update(&clock, sys);
    millis_clock_before_sleep(&clock, sys, 0);
    millis_clock_after_sleep(&clock, sys, 600u * 32000, 0);
    CHECK_EQ((uint32_t)(millis_clock_update(&clock, sys) - then), 600000);
}

int main(int argc, char **argv) {
    static const struct {
        const char *name;
        void (*fn)(void);
    } scenarios[] = {
        { "timer_wraps",    scenario_timer_wraps    },
        { "sleep_rc",       scenario_sleep_rc       },
        { "sleep_crystal",  scenario_sleep_crystal  },
        { "suspend",        scenario_suspend        },
        { "millis_wrap",    scenario_millis_wrap    },
    };

    if (argc != 2) {
        printf("usage: %s <scenario>\n", argv[0]);
        return 2;
    }
    for (size_t i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
        if (strcmp(argv[1], scenarios[i].name) == 0) {
            scenarios[i].fn();
            printf("%s %s\n", failures ? "FAILED" : "PASSED", argv[1]);
            return failures ? 1 : 0;
        }
    }
    printf("unknown scenario %s\n", argv[1]);
    return 2;
}
