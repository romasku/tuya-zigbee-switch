#ifndef _HAL_TIMER_H_
#define _HAL_TIMER_H_

#include <stdint.h>

/**
 * Get milliseconds elapsed since system initialization
 * @return Number of milliseconds since system started
 */
uint32_t hal_millis();

/**
 * Wait without returning to the main loop. Meant for short waits at start-up only: nothing else
 * runs meanwhile.
 * @param ms Milliseconds to wait
 */
void hal_delay_ms(uint32_t ms);

#endif
