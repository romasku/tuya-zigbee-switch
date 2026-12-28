#pragma pack(push, 1)
#include "tl_common.h"
#pragma pack(pop)

#include "telink_size_t_hack.h"

#include "hal/gpio.h"
#include "hal/tasks.h"
#include "hal/telink_zigbee_hal.h"
#include <stdint.h>
#include <string.h>

// Maximum number of GPIO interrupts we can handle
#define MAX_GPIO_CALLBACKS    16
#define MAX_REARM_TRIES       50

static inline uint32_t pin_to_mask(hal_gpio_pin_t pin) {
    uint32_t pin_one_hot = (pin & 0xFF);
    uint32_t port        = (pin >> 8) & 0x07;

    return(pin_one_hot << (port * 8));
}

typedef struct {
    hal_gpio_pin_t  gpio_pin;
    gpio_callback_t callback;
    void *          arg;
} gpio_callback_info_t;

static gpio_callback_info_t gpio_callbacks[MAX_GPIO_CALLBACKS];
static hal_task_t           gpio_dispatch_task;
static volatile bool        gpio_irq_pending = false;

static void disable_all_gpio_irqs() {
    for (gpio_callback_info_t *info = gpio_callbacks;
         info < gpio_callbacks + MAX_GPIO_CALLBACKS; info++) {
        if (info->gpio_pin != HAL_INVALID_PIN) {
            drv_gpio_irq_dis((u32)info->gpio_pin);
        }
    }
}

static void enable_all_gpio_irqs() {
    for (gpio_callback_info_t *info = gpio_callbacks;
         info < gpio_callbacks + MAX_GPIO_CALLBACKS; info++) {
        if (info->gpio_pin != HAL_INVALID_PIN) {
            drv_gpio_irq_en((u32)info->gpio_pin);
        }
    }
}

static void ensure_valid_edges() {
    uint32_t current_state = 0;
    uint32_t prev_state    = 0;
    uint32_t used_pin_mask = 0;

    for (gpio_callback_info_t *info = gpio_callbacks;
         info < gpio_callbacks + MAX_GPIO_CALLBACKS; info++) {
        if (info->gpio_pin != HAL_INVALID_PIN) {
            used_pin_mask |= pin_to_mask(info->gpio_pin);
        }
    }
    drv_gpio_read_all((uint8_t *)&current_state);
    current_state &= used_pin_mask;
    uint8_t tries = 0;
    do {
        prev_state = current_state;
        for (gpio_callback_info_t *info = gpio_callbacks;
             info < gpio_callbacks + MAX_GPIO_CALLBACKS; info++) {
            if (info->gpio_pin == HAL_INVALID_PIN) {
                continue;
            }
            drv_gpio_irq_set((u32)info->gpio_pin,
                             (current_state & pin_to_mask(info->gpio_pin))
                           ? GPIO_FALLING_EDGE
                           : GPIO_RISING_EDGE);
        }
        drv_gpio_read_all((uint8_t *)&current_state);
        current_state &= used_pin_mask;
        tries++;
    } while (current_state != prev_state && tries < MAX_REARM_TRIES);
}

static void gpio_dispatch_handler(void *arg) {
    ensure_valid_edges();

    u32 r = drv_disable_irq();
    enable_all_gpio_irqs();
    drv_restore_irq(r);

    for (gpio_callback_info_t *info = gpio_callbacks;
         info < gpio_callbacks + MAX_GPIO_CALLBACKS; info++) {
        if (info->gpio_pin == HAL_INVALID_PIN) {
            continue;
        }
        info->callback(info->gpio_pin, info->arg);
    }
}

static u8 pause = 3;

static void gpio_isr_callback(void) {
    // Disable further IRQs until dispatched so constantly bouncing pins don't
    // flood the system, and defer task scheduling to main-loop context because
    // ev_timer is not ISR-safe.
    disable_all_gpio_irqs();
    gpio_irq_pending = true;
}

void telink_gpio_poll_irq(void) {
    u32  r       = drv_disable_irq();
    bool pending = gpio_irq_pending;

    gpio_irq_pending = false;
    drv_restore_irq(r);

    if (pending) {
        // Schedule with small delay; vary delay (1..6 ms) to reduce chance of
        // repeated collisions with periodic noise such as AC mains hum.
        hal_tasks_schedule(&gpio_dispatch_task, pause);
        pause = (pause * 3) % 7;
    }
}

bool telink_gpio_irq_pending(void) {
    return gpio_irq_pending ||
           ((irq_get_src() & irq_get_mask() & FLD_IRQ_GPIO_EN) != 0);
}

static void gpio_dispatch_init(void) {
    if (gpio_dispatch_task.handler == NULL) {
        gpio_dispatch_task.handler = gpio_dispatch_handler;
        gpio_dispatch_task.arg     = NULL;
        hal_tasks_init(&gpio_dispatch_task);
        for (int i = 0; i < MAX_GPIO_CALLBACKS; ++i) {
            gpio_callbacks[i].gpio_pin = HAL_INVALID_PIN;
            gpio_callbacks[i].callback = NULL;
            gpio_callbacks[i].arg      = NULL;
        }
    }
}

static bool is_isr_initialized = false;

static void init_isr() {
    if (is_isr_initialized) {
        return;
    }
    // PIN and EDGE doesn't matter here, SDK selects callbacks only
    // by mode
    int result = drv_gpio_irq_config(GPIO_IRQ_MODE, 0, 0, gpio_isr_callback);
    if (result != 0) {
        printf("Failed to configure GPIO interrupt: %d\r\n", result);
    } else {
        is_isr_initialized = true;
    }
}

void hal_gpio_callback(hal_gpio_pin_t gpio_pin, gpio_callback_t callback,
                       void *arg) {
    gpio_dispatch_init();
    init_isr();

    gpio_callback_info_t *slot = NULL;

    for (gpio_callback_info_t *info = gpio_callbacks;
         info < gpio_callbacks + MAX_GPIO_CALLBACKS; info++) {
        if (info->gpio_pin == HAL_INVALID_PIN || info->gpio_pin == gpio_pin) {
            slot = info;
            break;
        }
    }

    if (slot == NULL) {
        return;
    }

    slot->gpio_pin = gpio_pin;
    slot->callback = callback;
    slot->arg      = arg;

    ensure_valid_edges();

    drv_gpio_irq_en((u32)gpio_pin);
}

void hal_gpio_unreg_callback(hal_gpio_pin_t gpio_pin) {
    for (uint8_t i = 0; i < MAX_GPIO_CALLBACKS; i++) {
        if (gpio_callbacks[i].gpio_pin == gpio_pin) {
            drv_gpio_irq_dis((u32)gpio_pin);

            gpio_callbacks[i].gpio_pin = HAL_INVALID_PIN;

            break;
        }
    }
}

void telink_gpio_reinit_interrupts(void) {
    // Reset ISR flag so it gets reconfigured (SFRs lost during deep retention)
    gpio_irq_pending   = false;
    is_isr_initialized = false;
    init_isr();
    gpio_dispatch_handler(NULL); // Trigger all, as we may slept through gpio change
}

void telink_gpio_hal_setup_wake_ups() {
    for (gpio_callback_info_t *info = gpio_callbacks;
         info < gpio_callbacks + MAX_GPIO_CALLBACKS; info++) {
        if (info->gpio_pin == HAL_INVALID_PIN) {
            continue;
        }
        cpu_set_gpio_wakeup(info->gpio_pin, (hal_gpio_read(info->gpio_pin)) ? 0 : 1,
                            1);
    }
}
