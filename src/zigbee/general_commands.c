#include "basic_cluster.h"
#include "consts.h"
#include "cover_cluster.h"
#include "cover_switch_cluster.h"
#include "hal/printf_selector.h"
#include "poll_control_cluster.h"
#include "relay_cluster.h"
#include "switch_cluster.h"

static void zigbee_on_attr_change(uint8_t endpoint, uint16_t cluster_id,
                                  uint16_t attribute_id) {
    printf("Attribute changed, ep: %d, cluster: %d, attr: %d\r\n", endpoint,
           cluster_id, attribute_id);
    if (cluster_id == ZCL_CLUSTER_BASIC) {
        basic_cluster_callback_attr_write_trampoline(attribute_id);
    } else if (cluster_id == ZCL_CLUSTER_ON_OFF_SWITCH_CONFIG) {
        switch_cluster_callback_attr_write_trampoline(endpoint, attribute_id);
    } else if (cluster_id == ZCL_CLUSTER_COVER_SWITCH_CONFIG) {
        cover_switch_cluster_callback_attr_write_trampoline(endpoint, attribute_id);
    } else if (cluster_id == ZCL_CLUSTER_ON_OFF) {
        relay_cluster_callback_attr_write_trampoline(endpoint, attribute_id);
    } else if (cluster_id == ZCL_CLUSTER_WINDOW_COVERING) {
        cover_cluster_callback_attr_write_trampoline(endpoint, attribute_id);
    }
#ifdef END_DEVICE
    else if (cluster_id == ZCL_CLUSTER_POLL_CONTROL) {
        poll_control_cluster_callback_attr_write(attribute_id);
    }
#endif
}

static void zigbee_on_attr_report(uint8_t endpoint, uint16_t cluster_id,
                                  uint16_t src_addr, uint8_t src_endpoint,
                                  uint16_t attribute_id, uint8_t data_type,
                                  const uint8_t *value) {
    if (cluster_id == ZCL_CLUSTER_WINDOW_COVERING || cluster_id == ZCL_CLUSTER_SONOFF_EWELINK) {
        cover_switch_cluster_on_attribute_report(endpoint, cluster_id, src_addr,
                                                 src_endpoint, attribute_id,
                                                 data_type, value);
    }
}

void init_global_attr_write_callback() {
    hal_zigbee_register_on_attribute_change_callback(zigbee_on_attr_change);
    hal_zigbee_register_on_attribute_report_callback(zigbee_on_attr_report);
}
