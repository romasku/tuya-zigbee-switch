#include "app.h"
#include "base_components/button.h"
#include "base_components/network_indicator.h"
#include "device_config/config_parser.h"
#include "device_config/device_type.h"
#include "device_config/nvm_items.h"
#include "device_config/reset.h"
#include "hal/nvm.h"
#include "hal/printf_selector.h"
#include "hal/system.h"
#include "hal/tasks.h"
#include "hal/zigbee.h"
#include "hal/zigbee_ota.h"
#include "zigbee/battery_cluster.h"
#include "zigbee/general_commands.h"
#include "zigbee/relay_cluster.h"
#include "zigbee/switch_cluster.h"
#ifdef END_DEVICE
#include "zigbee/poll_control_cluster.h"
#endif

#define BATTERY_PAIRING_TIMEOUT_MS    (3 * 60 * 1000)

static bool       boot_announce_sent = false;
static bool       pairing_allowed    = true;
static bool       was_joined         = false;
static hal_task_t pairing_timeout_task;

static bool is_battery_device(void) {
    return battery.pin != HAL_INVALID_PIN;
}

static void battery_pairing_timeout_handler(void *arg) {
    (void)arg;
    if (hal_zigbee_get_network_status() == HAL_ZIGBEE_NETWORK_JOINED) {
        return;
    }
    printf("Battery pairing window expired, stopping pairing\r\n");
    pairing_allowed = false;
    network_indicator_off(&network_indicator);
}

static void open_battery_pairing_window(void) {
    if (!is_battery_device()) {
        return;
    }
    pairing_allowed = true;
    hal_tasks_unschedule(&pairing_timeout_task);
    hal_tasks_schedule(&pairing_timeout_task, BATTERY_PAIRING_TIMEOUT_MS);
    network_indicator_not_connected(&network_indicator);
}

static void close_battery_pairing_window(void) {
    hal_tasks_unschedule(&pairing_timeout_task);
    pairing_allowed = true;
}

void app_trigger_factory_reset(void) {
    open_battery_pairing_window();
    hal_factory_reset();
}

static void app_on_button_press(void) {
    if (!is_battery_device()) {
        return;
    }
    if (hal_zigbee_get_network_status() != HAL_ZIGBEE_NETWORK_JOINED &&
        !pairing_allowed) {
        printf("Button pressed while unjoined, reopening battery pairing window\r\n");
        open_battery_pairing_window();
    }
}

static void on_network_joined(void) {
    was_joined = true;
    close_battery_pairing_window();
    if (is_battery_device()) {
        network_indicator.manual_state_when_connected = 0;
    }
    network_indicator_connected(&network_indicator);
    update_switch_clusters();
    update_relay_clusters();
}

static void app_on_network_status_change(
    hal_zigbee_network_status_t new_status) {
    printf("Network status changed to %d\r\n", new_status);
    if (new_status == HAL_ZIGBEE_NETWORK_JOINED) {
        on_network_joined();
    } else if (is_battery_device()) {
        if (was_joined) {
            was_joined = false;
            open_battery_pairing_window();
        } else if (pairing_allowed) {
            network_indicator_not_connected(&network_indicator);
        } else {
            network_indicator_off(&network_indicator);
        }
    } else {
        was_joined = false;
        network_indicator_not_connected(&network_indicator);
    }
}

static void app_network_init(void) {
    pairing_timeout_task.handler = battery_pairing_timeout_handler;
    pairing_timeout_task.arg     = NULL;
    hal_tasks_init(&pairing_timeout_task);

    btn_register_on_any_press_callback(app_on_button_press);

    if (hal_zigbee_get_network_status() == HAL_ZIGBEE_NETWORK_JOINED) {
        on_network_joined();
    } else {
        was_joined = false;
        if (is_battery_device()) {
            open_battery_pairing_window();
        } else {
            network_indicator_not_connected(&network_indicator);
        }
    }

    hal_register_on_network_status_change_callback(app_on_network_status_change);
}

void process_device_type_change() {
    // If device was updated from router to end device or vice versa,
    // we need to do a reset, as the network settings stored by SDK in NVM
    // are not compatible between these device types.
    // Read device type from NVM and compare with current configuration.
    enum device_type_t stored_device_type;
    hal_nvm_status_t   st =
        hal_nvm_read(NV_ITEM_DEVICE_TYPE, sizeof(stored_device_type),
                     (uint8_t *)&stored_device_type);

    if (st != HAL_NVM_SUCCESS) {
        // Unable to read device type from NVM, possibly first boot.
        stored_device_type = CURRENT_DEVICE_TYPE;
        hal_nvm_write(NV_ITEM_DEVICE_TYPE, sizeof(stored_device_type),
                      (uint8_t *)&stored_device_type);
        return;
    }
    if (stored_device_type != CURRENT_DEVICE_TYPE) {
        printf("Device type change detected: %d -> %d\r\n", stored_device_type,
               CURRENT_DEVICE_TYPE);
        // Device type has changed, update NVM and reset device.
        stored_device_type = CURRENT_DEVICE_TYPE;
        hal_nvm_write(NV_ITEM_DEVICE_TYPE, sizeof(stored_device_type),
                      (uint8_t *)&stored_device_type);
        // Perform a factory reset to clear incompatible network settings.
        hal_factory_reset();
        schedule_reboot(2000);
    }
}

void app_init(void) {
    handle_version_changes();
    parse_config(); // Does most of the setup, including all callbacks
                    // registration
    hal_zigbee_init_ota();
    init_global_attr_write_callback();
    app_network_init();

    process_device_type_change();
}

void app_task() {
#ifdef END_DEVICE
    poll_control_cluster_update();
#endif

    // TODO: add jitter to avoid all devices trying to join at once
    if (pairing_allowed &&
        hal_zigbee_get_network_status() != HAL_ZIGBEE_NETWORK_JOINED &&
        hal_zigbee_get_network_status() != HAL_ZIGBEE_NETWORK_JOINING) {
        hal_zigbee_start_network_steering();
    }
    if (!boot_announce_sent &&
        hal_zigbee_get_network_status() == HAL_ZIGBEE_NETWORK_JOINED) {
        hal_zigbee_send_announce();
        boot_announce_sent = true;
    }
}
