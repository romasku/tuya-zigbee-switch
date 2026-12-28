#include "led.h"

#include "hal/gpio.h"
#include "hal/tasks.h"
#include "hal/timer.h"

#include <stdio.h>

static void led_blink_handler(void *arg);

void led_init(led_t *led) {
    if (led->blink_task.handler == NULL) {
        led->blink_task.handler = led_blink_handler;
        led->blink_task.arg     = led;
        hal_tasks_init(&led->blink_task);
    }
    led_off(led);
}

void led_on(led_t *led) {
    hal_gpio_write(led->pin, led->on_high);
    led->on = 1;
    led->blink_times_left = 0;
    hal_tasks_unschedule(&led->blink_task);
}

void led_off(led_t *led) {
    hal_gpio_write(led->pin, !led->on_high);
    led->on = 0;
    led->blink_times_left = 0;
    hal_tasks_unschedule(&led->blink_task);
}

static void led_blink_handler(void *arg) {
    led_t *led = (led_t *)arg;

    if (led->blink_times_left == 0)
        return;

    if (led->on) {
        led->on = 0;
        hal_gpio_write(led->pin, !led->on_high);
        if (led->blink_times_left != LED_BLINK_FOREVER) {
            led->blink_times_left--;
        }
        if (led->blink_times_left > 0) {
            hal_tasks_schedule(&led->blink_task, led->blink_time_off);
        }
    } else {
        led->on = 1;
        hal_gpio_write(led->pin, led->on_high);
        hal_tasks_schedule(&led->blink_task, led->blink_time_on);
    }
}

void led_blink(led_t *led, uint16_t on_time_ms, uint16_t off_time_ms,
               uint16_t times) {
    if (times == 0) {
        led_off(led);
        return;
    }

    // Always set new durations
    led->blink_time_on  = on_time_ms;
    led->blink_time_off = off_time_ms;

    if (led->blink_times_left != 0) {
        // If we already blinking, do not reschedule
        // to unnecessary avoid jumps in blinking pace
        led->blink_times_left = times;
        return;
    }

    if (led->blink_task.handler == NULL) {
        led->blink_task.handler = led_blink_handler;
        led->blink_task.arg     = led;
        hal_tasks_init(&led->blink_task);
    } else {
        hal_tasks_unschedule(&led->blink_task);
    }

    hal_gpio_write(led->pin, led->on_high);
    led->on = 1;
    led->blink_times_left = times;
    hal_tasks_schedule(&led->blink_task, on_time_ms);
}
