#ifndef _RELAY_H_
#define _RELAY_H_

#include "hal/gpio.h"
#include "hal/tasks.h"
#include <stdint.h>

typedef void (*relay_callback_t)(void *param, uint8_t state);
typedef void (*relay_idle_callback_t)(void);

typedef struct {
    hal_gpio_pin_t   pin;            // ON pin
    hal_gpio_pin_t   off_pin;        // OFF pin (optional, for latching relays)
    uint8_t          on_high;        // 1 if "on" is HIGH, 0 if "on" is LOW
    uint8_t          on;             // Current state (0 = off, 1 = on)
    uint8_t          is_latching;    // 1 if latching relay, 0 if normal relay
    hal_task_t       latching_task;  // Task to clear pulse for latching relays
    relay_callback_t on_change;      // Optional callback for state change
    void *           callback_param; // Parameter passed to callback
} relay_t;

/**
 * @brief      Initialize relay (set initial state)
 * @param      *relay - Relay to use
 * @return     none
 */
void relay_init(relay_t *relay);

/**
 * @brief      Turn on relay
 * @param      *relay - Relay to use
 * @return     none
 */
void relay_on(relay_t *relay);

/**
 * @brief      Turn off relay
 * @param      *relay - Relay to use
 * @return     none
 */
void relay_off(relay_t *relay);

/**
 * @brief      Toggle relay state
 * @param      *relay - Relay to use
 * @return     none
 */
void relay_toggle(relay_t *relay);

/**
 * @brief      Check whether any latching relay pulse, cooldown, or queued pulse is active
 * @return     1 if busy, 0 if idle
 */
uint8_t relay_is_latching_busy(void);

/**
 * @brief      Register callback invoked when latching relay pulses/cooldown become idle
 * @param      callback - Callback function (or NULL to clear)
 * @return     none
 */
void relay_set_latching_idle_callback(relay_idle_callback_t callback);

#endif
