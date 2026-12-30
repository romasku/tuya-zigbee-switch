#include "hal/gpio.h"
#include "hal/printf_selector.h"
#include "hal/zigbee.h"
#include "zigbee/basic_cluster.h"
#include "zigbee/battery_cluster.h"
#include "zigbee/consts.h"
#include "zigbee/cover_cluster.h"
#include "zigbee/cover_switch_cluster.h"
#include "zigbee/dimmer_key_cluster.h"
#include "zigbee/group_cluster.h"
#include "zigbee/relay_cluster.h"
#include "zigbee/poll_control_cluster.h"
#include "zigbee/switch_cluster.h"

#include <stdint.h>
#include <string.h>

#include "base_components/led.h"
#include "base_components/network_indicator.h"
#include "base_components/battery.h"
#include "config_nv.h"
#include "device_config/device_params_nv.h"
#include "device_config/reset.h"
#include "hal/system.h"
#include "hal/zigbee.h"
#include "hal/zigbee_ota.h"

// Forward declarations
void peripherals_init(void);

// extern ota_preamble_t baseEndpoint_otaInfo;

network_indicator_t network_indicator = {
    .leds                        = { NULL, NULL, NULL, NULL },
    .has_dedicated_led           = 0,
    .manual_state_when_connected = 1,
};

led_t   leds[5];
uint8_t leds_cnt = 0;

button_t buttons[11];
uint8_t  buttons_cnt = 0;

relay_t relays[10]; // 4 relay endpoints + 3 cover endpoints
uint8_t relays_cnt = 0;

zigbee_basic_cluster basic_cluster = {
    .deviceEnable = 1,
};

zigbee_group_cluster group_cluster = {};

zigbee_switch_cluster switch_clusters[4];
uint8_t switch_clusters_cnt = 0;

zigbee_relay_cluster relay_clusters[4];
uint8_t relay_clusters_cnt = 0;

zigbee_cover_switch_cluster cover_switch_clusters[3];
uint8_t cover_switch_clusters_cnt = 0;

zigbee_cover_cluster cover_clusters[3];
uint8_t cover_clusters_cnt = 0;

zigbee_dimmer_key_cluster dimmer_key_clusters[2];
uint8_t dimmer_key_clusters_cnt = 0;

hal_zigbee_cluster  clusters[HAL_ZIGBEE_MAX_CLUSTERS];
hal_zigbee_endpoint endpoints[10];

uint16_t relay_pulse_ms = 100;
uint16_t pulse_delay_ms = (uint16_t)-1;

battery_t battery = {
    .pin         = HAL_INVALID_PIN,
    .voltage_min =            2000,
    .voltage_max =            3000,
};

uint32_t parse_int(const char *s);
char *seek_until(char *cursor, char needle);
char *extract_next_entry(char **cursor);

static void check_cluster_capacity(void) {
    // Endpoint 1 always carries Basic and OTA. Each switch and dimmer key
    // also registers a Scenes client so a scene can be assigned later.
    uint16_t cluster_count = 2;

    if (battery.pin != HAL_INVALID_PIN) {
        cluster_count++;
    }
#ifdef END_DEVICE
    cluster_count++;
#endif
    cluster_count += switch_clusters_cnt * 5;
    cluster_count += relay_clusters_cnt * 3;
    cluster_count += cover_switch_clusters_cnt * 3;
    cluster_count += cover_clusters_cnt;
    cluster_count += dimmer_key_clusters_cnt * 5;
    if (cluster_count > HAL_ZIGBEE_MAX_CLUSTERS) {
        printf("Too many Zigbee clusters\r\n");
        reset_all();
    }
}

void on_reset_clicked(void *_) {
    hal_factory_reset();
}

void on_multi_press_reset(void *_, uint8_t press_count) {
    if (g_multi_press_reset_count != 0 &&
        press_count >= g_multi_press_reset_count) {
        hal_factory_reset();
    }
}

void parse_config() {
    device_config_read_from_nv();
    char *cursor = (char *)device_config_str.data;

    const char *zb_manufacturer = extract_next_entry(&cursor);

    basic_cluster.manuName[0] = strlen(zb_manufacturer);
    if (basic_cluster.manuName[0] > 31) {
        printf("Manufacturer too big\r\n");
        reset_all();
    }
    memcpy(basic_cluster.manuName + 1, zb_manufacturer,
           basic_cluster.manuName[0]);

    const char *zb_model = extract_next_entry(&cursor);
    basic_cluster.modelId[0] = strlen(zb_model);
    if (basic_cluster.modelId[0] > 31) {
        printf("Model too big\r\n");
        reset_all();
    }
    memcpy(basic_cluster.modelId + 1, zb_model, basic_cluster.modelId[0]);

    bool     has_dedicated_status_led = false;
    uint16_t debounce_ms = DEBOUNCE_DELAY_MS;
    char *   entry;
    for (entry = extract_next_entry(&cursor); *entry != '\0';
         entry = extract_next_entry(&cursor)) {
        if (entry[0] == 'P' && entry[1] == 'D') {
            // PD<N> sets the relays pulse delay in milliseconds.
            pulse_delay_ms = (uint16_t)parse_int(entry + 2);
        } else if (entry[0] == 'L' && entry[1] == 'P') {
            // LP<N> sets the relays latching pulse duration in milliseconds.
            relay_pulse_ms = (uint16_t)parse_int(entry + 2);
        } else if (entry[0] == 'D' && entry[1]) {
            // D<N> sets the global debounce duration in milliseconds.
            debounce_ms = (uint16_t)parse_int(entry + 1);
            for (int i = 0; i < buttons_cnt; i++) {
                buttons[i].debounce_delay_ms = debounce_ms;
            }
        } else if (entry[0] == 'B' && entry[1] == 'T') {
            // Battery: BT<pin>, e.g. BTC5
            hal_gpio_pin_t pin = hal_gpio_parse_pin(entry + 2);
            battery.pin = pin;
            battery_init(&battery);
        } else if (entry[0] == 'B') {
            hal_gpio_pin_t  pin  = hal_gpio_parse_pin(entry + 1);
            hal_gpio_pull_t pull = hal_gpio_parse_pull(entry + 3);
            hal_gpio_init(pin, 1, pull);

            buttons[buttons_cnt].pin = pin;
            buttons[buttons_cnt].long_press_duration_ms  = 2000;
            buttons[buttons_cnt].multi_press_duration_ms = 800;
            buttons[buttons_cnt].debounce_delay_ms       = debounce_ms;
            buttons[buttons_cnt].on_long_press           = on_reset_clicked;
            buttons_cnt++;
        } else if (entry[0] == 'L') {
            hal_gpio_pin_t pin = hal_gpio_parse_pin(entry + 1);
            hal_gpio_init(pin, 0, HAL_GPIO_PULL_NONE);
            leds[leds_cnt].pin     = pin;
            leds[leds_cnt].on_high = entry[3] != 'i';

            led_init(&leds[leds_cnt]);

            network_indicator.leds[0]           = &leds[leds_cnt];
            network_indicator.leds[1]           = NULL;
            network_indicator.has_dedicated_led = true;

            has_dedicated_status_led = true;
            leds_cnt++;
        } else if (entry[0] == 'I') {
            hal_gpio_pin_t pin = hal_gpio_parse_pin(entry + 1);
            hal_gpio_init(pin, 0, HAL_GPIO_PULL_NONE);
            leds[leds_cnt].pin     = pin;
            leds[leds_cnt].on_high = entry[3] != 'i';
            led_init(&leds[leds_cnt]);

            for (int index = 0; index < 4; index++) {
                if (relay_clusters[index].indicator_led == NULL) {
                    relay_clusters[index].indicator_led = &leds[leds_cnt];
                    break;
                }
            }

            for (int index = 0; index < 4; index++) {
                if (switch_clusters[index].indicator_led == NULL) {
                    switch_clusters[index].indicator_led = &leds[leds_cnt];
                    break;
                }
            }

            if (!has_dedicated_status_led) {
                for (int index = 0; index < 4; index++) {
                    if (network_indicator.leds[index] == NULL) {
                        network_indicator.leds[index] = &leds[leds_cnt];
                        break;
                    }
                }
            }
            leds_cnt++;
        } else if (entry[0] == 'S') {
            hal_gpio_pin_t  pin  = hal_gpio_parse_pin(entry + 1);
            hal_gpio_pull_t pull = hal_gpio_parse_pull(entry + 3);
            hal_gpio_init(pin, 1, pull);

            buttons[buttons_cnt].pin = pin;
            buttons[buttons_cnt].long_press_duration_ms  = 800;
            buttons[buttons_cnt].multi_press_duration_ms = 800;
            buttons[buttons_cnt].debounce_delay_ms       = debounce_ms;
            buttons[buttons_cnt].on_multi_press          = on_multi_press_reset;

            if (entry[3] == 'd')
                buttons[buttons_cnt].pressed_when_high = 1;
            switch_clusters[switch_clusters_cnt].switch_idx = switch_clusters_cnt;
            switch_clusters[switch_clusters_cnt].mode       =
                ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_TOGGLE;
            switch_clusters[switch_clusters_cnt].action =
                ZCL_ONOFF_CONFIGURATION_SWITCH_ACTION_TOGGLE_SIMPLE;
            switch_clusters[switch_clusters_cnt].relay_mode =
                ZCL_ONOFF_CONFIGURATION_RELAY_MODE_SHORT;
            switch_clusters[switch_clusters_cnt].binded_mode =
                ZCL_ONOFF_CONFIGURATION_BINDED_MODE_SHORT;
            switch_clusters[switch_clusters_cnt].relay_index     = switch_clusters_cnt + 1;
            switch_clusters[switch_clusters_cnt].button          = &buttons[buttons_cnt];
            switch_clusters[switch_clusters_cnt].level_move_rate = 50;
            buttons_cnt++;
            switch_clusters_cnt++;
        } else if (entry[0] == 'R') {
            hal_gpio_pin_t pin = hal_gpio_parse_pin(entry + 1);
            hal_gpio_init(pin, 0, HAL_GPIO_PULL_NONE);

            relays[relays_cnt].pin     = pin;
            relays[relays_cnt].on_high = 1;

            if (entry[3] != '\0') {
                pin = hal_gpio_parse_pin(entry + 3);
                hal_gpio_init(pin, 0, HAL_GPIO_PULL_NONE);
                relays[relays_cnt].off_pin     = pin;
                relays[relays_cnt].is_latching = 1;
            }

            relay_clusters[relay_clusters_cnt].relay_idx = relay_clusters_cnt;
            relay_clusters[relay_clusters_cnt].relay     = &relays[relays_cnt];

            relays_cnt++;
            relay_clusters_cnt++;
        } else if (entry[0] == 'X') {
            hal_gpio_pin_t  open_pin  = hal_gpio_parse_pin(entry + 1);
            hal_gpio_pin_t  close_pin = hal_gpio_parse_pin(entry + 3);
            hal_gpio_pull_t pull      = hal_gpio_parse_pull(entry + 5);

            hal_gpio_init(open_pin, 1, pull);
            hal_gpio_init(close_pin, 1, pull);

            buttons[buttons_cnt].pin = open_pin;
            buttons[buttons_cnt].long_press_duration_ms  = 800;
            buttons[buttons_cnt].multi_press_duration_ms = 800;
            buttons[buttons_cnt].debounce_delay_ms       = debounce_ms;
            buttons[buttons_cnt].on_multi_press          = on_multi_press_reset;
            button_t *open_button = &buttons[buttons_cnt++];

            buttons[buttons_cnt].pin = close_pin;
            buttons[buttons_cnt].long_press_duration_ms  = 800;
            buttons[buttons_cnt].multi_press_duration_ms = 800;
            buttons[buttons_cnt].debounce_delay_ms       = debounce_ms;
            buttons[buttons_cnt].on_multi_press          = on_multi_press_reset;
            button_t *close_button = &buttons[buttons_cnt++];

            cover_switch_clusters[cover_switch_clusters_cnt].open_button =
                open_button;
            cover_switch_clusters[cover_switch_clusters_cnt].close_button =
                close_button;
            cover_switch_clusters[cover_switch_clusters_cnt].cover_switch_idx =
                cover_switch_clusters_cnt;
            cover_switch_clusters_cnt++;
        } else if (entry[0] == 'K') {
            hal_gpio_pin_t  up_pin   = hal_gpio_parse_pin(entry + 1);
            hal_gpio_pin_t  down_pin = hal_gpio_parse_pin(entry + 3);
            hal_gpio_pull_t pull     = hal_gpio_parse_pull(entry + 5);

            hal_gpio_init(up_pin, 1, pull);
            hal_gpio_init(down_pin, 1, pull);

            buttons[buttons_cnt].pin = up_pin;
            buttons[buttons_cnt].long_press_duration_ms  = 800;
            buttons[buttons_cnt].multi_press_duration_ms = 800;
            buttons[buttons_cnt].debounce_delay_ms       = debounce_ms;
            buttons[buttons_cnt].on_multi_press          = on_multi_press_reset;
            button_t *up_button = &buttons[buttons_cnt++];

            buttons[buttons_cnt].pin = down_pin;
            buttons[buttons_cnt].long_press_duration_ms  = 800;
            buttons[buttons_cnt].multi_press_duration_ms = 800;
            buttons[buttons_cnt].debounce_delay_ms       = debounce_ms;
            buttons[buttons_cnt].on_multi_press          = on_multi_press_reset;
            button_t *down_button = &buttons[buttons_cnt++];

            dimmer_key_clusters[dimmer_key_clusters_cnt].up_button      = up_button;
            dimmer_key_clusters[dimmer_key_clusters_cnt].down_button    = down_button;
            dimmer_key_clusters[dimmer_key_clusters_cnt].dimmer_key_idx = dimmer_key_clusters_cnt;
            dimmer_key_clusters_cnt++;
        } else if (entry[0] == 'C') {
            hal_gpio_pin_t open_pin  = hal_gpio_parse_pin(entry + 1);
            hal_gpio_pin_t close_pin = hal_gpio_parse_pin(entry + 3);

            hal_gpio_init(open_pin, 0, HAL_GPIO_PULL_NONE);
            hal_gpio_init(close_pin, 0, HAL_GPIO_PULL_NONE);

            relays[relays_cnt].pin         = open_pin;
            relays[relays_cnt].on_high     = 1;
            relays[relays_cnt].is_latching = 0;
            relay_t *open_relay = &relays[relays_cnt++];

            relays[relays_cnt].pin         = close_pin;
            relays[relays_cnt].on_high     = 1;
            relays[relays_cnt].is_latching = 0;
            relay_t *close_relay = &relays[relays_cnt++];

            cover_clusters[cover_clusters_cnt].open_relay  = open_relay;
            cover_clusters[cover_clusters_cnt].close_relay = close_relay;
            cover_clusters[cover_clusters_cnt].cover_idx   = cover_clusters_cnt;
            cover_clusters_cnt++;
        } else if (entry[0] == 'i') {
            uint32_t image_type = parse_int(entry + 1);
            hal_zigbee_set_image_type(image_type);
        } else if (entry[0] == 'M') {
            for (int index = 0; index < switch_clusters_cnt; index++) {
                switch_clusters[index].mode =
                    ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY;
            }
        }
    }

    peripherals_init();

    printf("Initializing Zigbee with %d switches, %d relays, %d cover switches, "
           "%d covers, %d dimmer keys\r\n",
           switch_clusters_cnt, relay_clusters_cnt, cover_switch_clusters_cnt,
           cover_clusters_cnt, dimmer_key_clusters_cnt);

    uint8_t total_endpoints = switch_clusters_cnt + relay_clusters_cnt +
                              cover_switch_clusters_cnt + cover_clusters_cnt +
                              dimmer_key_clusters_cnt;

    hal_zigbee_cluster *cluster_ptr = clusters;

    for (int index = 0; index < switch_clusters_cnt; index++) {
        if (switch_clusters[index].relay_index > relay_clusters_cnt) {
            // Detach switches that point past the available relay count.
            switch_clusters[index].relay_mode =
                ZCL_ONOFF_CONFIGURATION_RELAY_MODE_DETACHED;
            switch_clusters[index].relay_index = 0;
        }
    }

    // special case when no switches or relays are defined, so we can init a
    // "clean" device and configure it while running endpoint 1 still needs to be
    // initialised even though wenn no switches or relays are defined, so it can
    // join the network!
    if (total_endpoints == 0)
        total_endpoints = 1;

    check_cluster_capacity();

    for (int index = 0; index < total_endpoints; index++) {
        endpoints[index].endpoint   = index + 1;
        endpoints[index].profile_id = 0x0104;
        endpoints[index].device_id  = 0xffff;
    }

    endpoints[0].clusters = cluster_ptr;
    basic_cluster_add_to_endpoint(&basic_cluster, &endpoints[0]);

    hal_ota_cluster_setup(&endpoints[0].clusters[endpoints[0].cluster_count]);
    endpoints[0].cluster_count++;

    // Add battery cluster for battery-powered devices
    if (battery.pin != HAL_INVALID_PIN) {
        static zigbee_battery_cluster battery_cluster;
        battery_cluster_add_to_endpoint(&battery_cluster, &endpoints[0]);
    }

#ifdef END_DEVICE
    // Add poll control cluster for end devices
    static zigbee_poll_control_cluster poll_ctrl_cluster;
    poll_control_cluster_add_to_endpoint(&poll_ctrl_cluster, &endpoints[0],
                                         battery.pin != HAL_INVALID_PIN);
#endif

    for (int index = 0; index < switch_clusters_cnt; index++) {
        if (index != 0) {
            cluster_ptr += endpoints[index - 1].cluster_count;
            endpoints[index].clusters = cluster_ptr;
        }
        switch_cluster_add_to_endpoint(&switch_clusters[index], &endpoints[index]);
    }
    for (int index = 0; index < relay_clusters_cnt; index++) {
        if (switch_clusters_cnt + index != 0) {
            cluster_ptr += endpoints[switch_clusters_cnt + index - 1].cluster_count;
            endpoints[switch_clusters_cnt + index].clusters = cluster_ptr;
        }
        relay_cluster_add_to_endpoint(&relay_clusters[index],
                                      &endpoints[switch_clusters_cnt + index]);
        // Group cluster is stateless, safe to add to multiple endpoints
        group_cluster_add_to_endpoint(&group_cluster,
                                      &endpoints[switch_clusters_cnt + index]);
    }

    int cover_switch_base = switch_clusters_cnt + relay_clusters_cnt;
    for (int index = 0; index < cover_switch_clusters_cnt; index++) {
        if (cover_switch_base + index != 0) {
            cluster_ptr += endpoints[cover_switch_base + index - 1].cluster_count;
            endpoints[cover_switch_base + index].clusters = cluster_ptr;
        }
        cover_switch_cluster_add_to_endpoint(&cover_switch_clusters[index],
                                             &endpoints[cover_switch_base + index]);
    }

    int cover_base =
        switch_clusters_cnt + relay_clusters_cnt + cover_switch_clusters_cnt;
    for (int index = 0; index < cover_clusters_cnt; index++) {
        if (cover_base + index != 0) {
            cluster_ptr += endpoints[cover_base + index - 1].cluster_count;
            endpoints[cover_base + index].clusters = cluster_ptr;
        }
        cover_cluster_add_to_endpoint(&cover_clusters[index],
                                      &endpoints[cover_base + index]);
    }

    int dimmer_key_base =
        switch_clusters_cnt + relay_clusters_cnt + cover_switch_clusters_cnt + cover_clusters_cnt;
    for (int index = 0; index < dimmer_key_clusters_cnt; index++) {
        if (dimmer_key_base + index != 0) {
            cluster_ptr += endpoints[dimmer_key_base + index - 1].cluster_count;
            endpoints[dimmer_key_base + index].clusters = cluster_ptr;
        }
        dimmer_key_cluster_add_to_endpoint(&dimmer_key_clusters[index],
                                           &endpoints[dimmer_key_base + index]);
    }

    hal_zigbee_init(endpoints, total_endpoints);
    while (cursor != (char *)device_config_str.data) {
        cursor--;
        if (*cursor == '\0') {
            *cursor = ';';
        }
    }

    printf("Config parsed successfully\r\n");
}

void network_indicator_on_network_status_change(
    hal_zigbee_network_status_t new_status) {
    printf("Network status changed to %d\r\n", new_status);
    if (new_status == HAL_ZIGBEE_NETWORK_JOINED) {
        if (battery.pin != HAL_INVALID_PIN) {
            network_indicator.manual_state_when_connected = 0;
        }
        network_indicator_connected(&network_indicator);
        update_switch_clusters();
        update_relay_clusters();
    } else {
        network_indicator_not_connected(&network_indicator);
    }
}

void peripherals_init() {
    for (int index = 0; index < buttons_cnt; index++) {
        btn_init(&buttons[index]);
    }
    for (int index = 0; index < leds_cnt; index++) {
        led_init(&leds[index]);
    }
    for (int index = 0; index < relays_cnt; index++) {
        relay_init(&relays[index]);
    }
    if (hal_zigbee_get_network_status() == HAL_ZIGBEE_NETWORK_JOINED) {
        network_indicator_connected(&network_indicator);
        update_switch_clusters();
        update_relay_clusters();
    } else {
        network_indicator_not_connected(&network_indicator);
    }
    hal_register_on_network_status_change_callback(
        network_indicator_on_network_status_change);
}

// Helper functions

char *seek_until(char *cursor, char needle) {
    while (*cursor != needle && *cursor != '\0') {
        cursor++;
    }
    return(cursor);
}

char *extract_next_entry(char **cursor) {
    char *end = seek_until(*cursor, ';');

    *end = '\0';
    char *res = *cursor;
    *cursor = end + 1;
    return(res);
}

uint32_t parse_int(const char *s) {
    if (!s)
        return 0;

    uint32_t n = 0;
    while (*s >= '0' && *s <= '9') {
        n = n * 10 + (uint32_t)(*s - '0');
        s++;
    }
    return n;
}
