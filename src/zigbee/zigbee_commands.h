#ifndef _ZIGBEE_COMMANDS_H_
#define _ZIGBEE_COMMANDS_H_

#include "consts.h"
#include "hal/zigbee.h"
#include <stddef.h>
#include <stdint.h>

#define ZIGBEE_SCENE_RECALL_DISABLED    0xFFFF
#define ZIGBEE_SCENE_GROUP_MAX          0xFFF7

typedef struct {
    uint16_t on_group;
    uint8_t  on_scene;
    uint16_t off_group;
    uint8_t  off_scene;
} zigbee_onoff_recall_t;

static inline void zigbee_scene_recall_set_defaults(zigbee_onoff_recall_t *recall) {
    recall->on_group  = ZIGBEE_SCENE_RECALL_DISABLED;
    recall->on_scene  = 0;
    recall->off_group = ZIGBEE_SCENE_RECALL_DISABLED;
    recall->off_scene = 0;
}

static inline void zigbee_scene_recall_validate(zigbee_onoff_recall_t *recall) {
    if (recall->on_group > ZIGBEE_SCENE_GROUP_MAX &&
        recall->on_group != ZIGBEE_SCENE_RECALL_DISABLED) {
        recall->on_group = ZIGBEE_SCENE_RECALL_DISABLED;
    }
    if (recall->off_group > ZIGBEE_SCENE_GROUP_MAX &&
        recall->off_group != ZIGBEE_SCENE_RECALL_DISABLED) {
        recall->off_group = ZIGBEE_SCENE_RECALL_DISABLED;
    }
}

static inline hal_zigbee_cmd build_onoff_cmd(uint8_t endpoint,
                                             uint8_t onoff_cmd_id) {
    hal_zigbee_cmd c = {
        .endpoint            = endpoint,
        .profile_id          = ZCL_HA_PROFILE,
        .cluster_id          = ZCL_CLUSTER_ON_OFF,
        .command_id          = onoff_cmd_id,
        .cluster_specific    =                               1,
        .direction           = HAL_ZIGBEE_DIR_CLIENT_TO_SERVER,
        .disable_default_rsp =                               1,
        .manufacturer_code   =                               0,
        .payload             = NULL,
        .payload_len         =                               0,
    };

    return c;
}

static inline hal_zigbee_cmd
build_level_move_onoff_cmd(uint8_t endpoint, uint8_t dir, uint8_t rate) {
    static uint8_t buf[2];

    buf[0] = dir;
    buf[1] = rate;

    hal_zigbee_cmd c = {
        .endpoint            = endpoint,
        .profile_id          = ZCL_HA_PROFILE,
        .cluster_id          = ZCL_CLUSTER_LEVEL_CONTROL,
        .command_id          = ZCL_CMD_LEVEL_MOVE_WITH_ON_OFF,
        .cluster_specific    =                               1,
        .direction           = HAL_ZIGBEE_DIR_CLIENT_TO_SERVER,
        .disable_default_rsp =                               1,
        .manufacturer_code   =                               0,
        .payload             = buf,
        .payload_len         = sizeof(buf),
    };
    return c;
}

static inline hal_zigbee_cmd build_level_stop_onoff_cmd(uint8_t endpoint) {
    hal_zigbee_cmd c = {
        .endpoint            = endpoint,
        .profile_id          = ZCL_HA_PROFILE,
        .cluster_id          = ZCL_CLUSTER_LEVEL_CONTROL,
        .command_id          = ZCL_CMD_LEVEL_STOP_WITH_ON_OFF,
        .cluster_specific    =                               1,
        .direction           = HAL_ZIGBEE_DIR_CLIENT_TO_SERVER,
        .disable_default_rsp =                               1,
        .manufacturer_code   =                               0,
        .payload             = NULL,
        .payload_len         =                               0,
    };

    return c;
}

static inline hal_zigbee_cmd build_recall_scene_cmd(uint8_t endpoint,
                                                    uint16_t group_id,
                                                    uint8_t scene_id) {
    static uint8_t buf[3];

    buf[0] = (uint8_t)(group_id & 0xff);
    buf[1] = (uint8_t)(group_id >> 8);
    buf[2] = scene_id;

    hal_zigbee_cmd c = {
        .endpoint            = endpoint,
        .profile_id          = ZCL_HA_PROFILE,
        .cluster_id          = ZCL_CLUSTER_SCENES,
        .command_id          = ZCL_CMD_SCENES_RECALL_SCENE,
        .cluster_specific    =                               1,
        .direction           = HAL_ZIGBEE_DIR_CLIENT_TO_SERVER,
        .disable_default_rsp =                               1,
        .manufacturer_code   =                               0,
        .payload             = buf,
        .payload_len         = sizeof(buf),
    };

    return c;
}

static inline void send_binding_or_scene(uint8_t endpoint, uint8_t onoff_cmd,
                                         const zigbee_onoff_recall_t *recall,
                                         uint8_t on_side) {
    if (hal_zigbee_get_network_status() != HAL_ZIGBEE_NETWORK_JOINED) {
        return;
    }

    if (on_side && recall->on_group != ZIGBEE_SCENE_RECALL_DISABLED) {
        hal_zigbee_cmd c = build_recall_scene_cmd(endpoint, recall->on_group,
                                                  recall->on_scene);
        hal_zigbee_send_cmd_to_bindings(&c);
        return;
    }

    if (!on_side && recall->off_group != ZIGBEE_SCENE_RECALL_DISABLED) {
        hal_zigbee_cmd c = build_recall_scene_cmd(endpoint, recall->off_group,
                                                  recall->off_scene);
        hal_zigbee_send_cmd_to_bindings(&c);
        return;
    }

    hal_zigbee_cmd c = build_onoff_cmd(endpoint, onoff_cmd);
    hal_zigbee_send_cmd_to_bindings(&c);
}

static inline hal_zigbee_cmd build_window_covering_cmd(uint8_t endpoint,
                                                       uint8_t cmd_id) {
    hal_zigbee_cmd c = {
        .endpoint            = endpoint,
        .profile_id          = ZCL_HA_PROFILE,
        .cluster_id          = ZCL_CLUSTER_WINDOW_COVERING,
        .command_id          = cmd_id,
        .cluster_specific    =                               1,
        .direction           = HAL_ZIGBEE_DIR_CLIENT_TO_SERVER,
        .disable_default_rsp =                               1,
        .manufacturer_code   =                               0,
        .payload             = NULL,
        .payload_len         =                               0,
    };

    return c;
}

#endif
