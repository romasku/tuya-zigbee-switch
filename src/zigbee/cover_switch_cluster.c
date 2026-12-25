#include "cover_switch_cluster.h"
#include "basic_cluster.h"
#include "cluster_common.h"
#include "consts.h"
#include "device_config/nvm_items.h"
#include "hal/nvm.h"
#include "hal/printf_selector.h"
#include "hal/system.h"
#include "hal/tasks.h"
#include "hal/timer.h"
#include "hal/zigbee.h"
#include "cover_cluster.h"
#include "zigbee_commands.h"

// ============================================================================
// Configuration & Constants
// ============================================================================

#define MULTISTATE_RELEASED      0
#define MULTISTATE_OPEN          1
#define MULTISTATE_CLOSE         2
#define MULTISTATE_STOP          3
#define MULTISTATE_LONG_OPEN     4
#define MULTISTATE_LONG_CLOSE    5

extern zigbee_cover_cluster cover_clusters[];
extern uint8_t cover_clusters_cnt;

static zigbee_cover_switch_cluster *      cover_switch_cluster_by_endpoint[10];
static zigbee_cover_switch_cluster_config nv_config_buffer;

static const uint8_t  multistate_out_of_service = 0;
static const uint8_t  multistate_flags          = 0;
static const uint16_t multistate_num_of_states  = 6;

// ============================================================================
// Input Handling
// ============================================================================

/**
 * Compares the new MultiStateInput state with the previous state and translates
 * it into a WindowCovering ZCL command based on the switch configuration.
 *
 * Returns a command byte (OPEN/CLOSE/STOP) when the action should trigger output or
 * returns 0xFF when no command can be derived from the current input/context and
 * the event should be ignored. (e.g. RELEASED action in IMMEDIATE mode)
 *
 * @param cluster The cover switch cluster instance.
 * @param present_value New MultiStateInput state to evaluate.
 * @param mode The cover switch mode.
 * @param moving The movement state of the local or binded window covering.
 * @return Window covering command or 0xFF when no command matches the input.
 */
uint8_t cover_switch_cluster_get_cmd(zigbee_cover_switch_cluster *cluster, uint8_t present_value,
                                     uint8_t mode, uint8_t moving) {
    if (present_value == MULTISTATE_STOP)
        return ZCL_CMD_WINDOW_COVERING_STOP;

    if (cluster->switch_type == ZCL_COVER_SWITCH_TYPE_TOGGLE) {
        if (present_value == MULTISTATE_OPEN)
            return ZCL_CMD_WINDOW_COVERING_UP_OPEN;
        else if (present_value == MULTISTATE_CLOSE)
            return ZCL_CMD_WINDOW_COVERING_DOWN_CLOSE;
        else
            return 0xFF;
    }

    uint8_t cmd = 0xFF;
    switch (mode) {
    case ZCL_COVER_SWITCH_MODE_IMMEDIATE:
        if (present_value == MULTISTATE_OPEN)
            cmd = ZCL_CMD_WINDOW_COVERING_UP_OPEN;
        else if (present_value == MULTISTATE_CLOSE)
            cmd = ZCL_CMD_WINDOW_COVERING_DOWN_CLOSE;
        break;
    case ZCL_COVER_SWITCH_MODE_SHORT_PRESS:
        if (present_value == MULTISTATE_RELEASED) {
            if (cluster->present_value == MULTISTATE_OPEN)
                cmd = ZCL_CMD_WINDOW_COVERING_UP_OPEN;
            else if (cluster->present_value == MULTISTATE_CLOSE)
                cmd = ZCL_CMD_WINDOW_COVERING_DOWN_CLOSE;
        }
        break;
    case ZCL_COVER_SWITCH_MODE_LONG_PRESS:
        if (present_value == MULTISTATE_LONG_OPEN)
            cmd = ZCL_CMD_WINDOW_COVERING_UP_OPEN;
        else if (present_value == MULTISTATE_LONG_CLOSE)
            cmd = ZCL_CMD_WINDOW_COVERING_DOWN_CLOSE;
        break;
    case ZCL_COVER_SWITCH_MODE_HYBRID:
        if (present_value == MULTISTATE_LONG_OPEN)
            return ZCL_CMD_WINDOW_COVERING_UP_OPEN;
        else if (present_value == MULTISTATE_LONG_CLOSE)
            return ZCL_CMD_WINDOW_COVERING_DOWN_CLOSE;
        else if (present_value == MULTISTATE_RELEASED) {
            if (cluster->present_value == MULTISTATE_LONG_OPEN ||
                cluster->present_value == MULTISTATE_LONG_CLOSE)
                return ZCL_CMD_WINDOW_COVERING_STOP;
            else if (cluster->present_value == MULTISTATE_OPEN)
                cmd = ZCL_CMD_WINDOW_COVERING_UP_OPEN;
            else if (cluster->present_value == MULTISTATE_CLOSE)
                cmd = ZCL_CMD_WINDOW_COVERING_DOWN_CLOSE;
        }
        break;
    }

    // Momentary switches send STOP command on repeated presses
    if (cmd == ZCL_CMD_WINDOW_COVERING_UP_OPEN && moving == ZCL_ATTR_WINDOW_COVERING_MOVING_OPENING)
        return ZCL_CMD_WINDOW_COVERING_STOP;
    else if (cmd == ZCL_CMD_WINDOW_COVERING_DOWN_CLOSE &&
             moving == ZCL_ATTR_WINDOW_COVERING_MOVING_CLOSING)
        return ZCL_CMD_WINDOW_COVERING_STOP;

    return cmd;
}

void cover_switch_trigger_local_cmd(zigbee_cover_switch_cluster *cluster, uint8_t cmd) {
    zigbee_cover_cluster *output = &cover_clusters[cluster->cover_index - 1];

    switch (cmd) {
    case ZCL_CMD_WINDOW_COVERING_UP_OPEN:
        cover_open(output);
        break;
    case ZCL_CMD_WINDOW_COVERING_DOWN_CLOSE:
        cover_close(output);
        break;
    case ZCL_CMD_WINDOW_COVERING_STOP:
        cover_stop(output);
        break;
    default:
        printf("Unknown cmd %d\r\n", cmd);
        break;
    }
}

void cover_switch_trigger_binding_cmd(zigbee_cover_switch_cluster *cluster, uint8_t cmd) {
    if (hal_zigbee_get_network_status() != HAL_ZIGBEE_NETWORK_JOINED) {
        return;
    }

    if (cmd == ZCL_CMD_WINDOW_COVERING_UP_OPEN) {
        cluster->binded_moving = ZCL_ATTR_WINDOW_COVERING_MOVING_OPENING;
    }else if (cmd == ZCL_CMD_WINDOW_COVERING_DOWN_CLOSE) {
        cluster->binded_moving = ZCL_ATTR_WINDOW_COVERING_MOVING_CLOSING;
    }else{
        cluster->binded_moving = ZCL_ATTR_WINDOW_COVERING_MOVING_STOPPED;
    }

    hal_zigbee_cmd c = build_window_covering_cmd(cluster->endpoint, cmd);
    hal_zigbee_send_cmd_to_bindings(&c);
}

void cover_switch_cluster_update_present_value(zigbee_cover_switch_cluster *cluster,
                                               uint8_t present_value) {
    if (present_value == cluster->present_value) {
        return;
    }

    // When local & binded modes match: use local cover's actual state for both to keep them synchronized
    // When modes differ (or no local cover): track binded state separately via last-triggered command
    uint8_t local_cmd  = 0xFF;
    uint8_t binded_cmd = 0xFF;
    if (cluster->cover_index != 0 && cluster->cover_index <= cover_clusters_cnt) {
        zigbee_cover_cluster *output = &cover_clusters[cluster->cover_index - 1];
        local_cmd = cover_switch_cluster_get_cmd(cluster, present_value, cluster->local_mode,
                                                 output->moving);
        if (cluster->local_mode == cluster->binded_mode) {
            binded_cmd = local_cmd;
        }
    }

    if (binded_cmd == 0xFF) {
        binded_cmd = cover_switch_cluster_get_cmd(cluster, present_value, cluster->binded_mode,
                                                  cluster->binded_moving);
    }

    cluster->present_value = present_value;
    hal_zigbee_notify_attribute_changed(cluster->endpoint,
                                        ZCL_CLUSTER_MULTISTATE_INPUT_BASIC,
                                        ZCL_ATTR_MULTISTATE_INPUT_PRESENT_VALUE);

    if (local_cmd != 0xFF) {
        cover_switch_trigger_local_cmd(cluster, local_cmd);
    }

    if (binded_cmd != 0xFF) {
        cover_switch_trigger_binding_cmd(cluster, binded_cmd);
    }
}

void cover_switch_cluster_on_button_press(zigbee_cover_switch_cluster *cluster) {
    if (cluster->open_button->pressed && cluster->close_button->pressed) {
        cover_switch_cluster_update_present_value(cluster, MULTISTATE_STOP);
    }else if (cluster->open_button->pressed) {
        cover_switch_cluster_update_present_value(cluster,
                                                  cluster->reversal ? MULTISTATE_CLOSE :
                                                  MULTISTATE_OPEN);
    }else if (cluster->close_button->pressed) {
        cover_switch_cluster_update_present_value(cluster,
                                                  cluster->reversal ? MULTISTATE_OPEN :
                                                  MULTISTATE_CLOSE);
    }else{
        printf("Button press detected, but no button is pressed\r\n");
    }
}

void cover_switch_cluster_on_button_long_press(zigbee_cover_switch_cluster *cluster) {
    if (cluster->switch_type == ZCL_COVER_SWITCH_TYPE_TOGGLE) {
        // Toggle does not support long press
        return;
    }

    if (cluster->open_button->pressed && cluster->close_button->pressed) {
        // We don't care about long presses in stop state
        return;
    }

    if (cluster->open_button->long_pressed) {
        cover_switch_cluster_update_present_value(cluster,
                                                  cluster->reversal ? MULTISTATE_LONG_CLOSE :
                                                  MULTISTATE_LONG_OPEN);
    }else if (cluster->close_button->long_pressed) {
        cover_switch_cluster_update_present_value(cluster,
                                                  cluster->reversal ? MULTISTATE_LONG_OPEN :
                                                  MULTISTATE_LONG_CLOSE);
    }else{
        printf("Button long press detected, but no button is long pressed\r\n");
    }
}

void cover_switch_cluster_on_button_release(zigbee_cover_switch_cluster *cluster) {
    if (!cluster->open_button->pressed && !cluster->close_button->pressed) {
        uint8_t action = cluster->switch_type ==
                         ZCL_COVER_SWITCH_TYPE_TOGGLE ? MULTISTATE_STOP : MULTISTATE_RELEASED;
        cover_switch_cluster_update_present_value(cluster, action);
        return;
    }

    if (cluster->switch_type == ZCL_COVER_SWITCH_TYPE_MOMENTARY) {
        // Momentary switches must not revert back to OPEN or CLOSE when one of the buttons is released, otherwise it would
        // generate unwanted commands when the stop button is released.
        return;
    }

    // Regular toggle-type cover switches won't be able to close both contacts at the same time, but it's possible to get
    // to this state if a regular 2-gang switch is used as cover switch.
    if (cluster->open_button->pressed) {
        cover_switch_cluster_update_present_value(cluster,
                                                  cluster->reversal ? MULTISTATE_CLOSE :
                                                  MULTISTATE_OPEN);
    }else if (cluster->close_button->pressed) {
        cover_switch_cluster_update_present_value(cluster,
                                                  cluster->reversal ? MULTISTATE_OPEN :
                                                  MULTISTATE_CLOSE);
    }
}

// ============================================================================
// Single-button mode
// ============================================================================
//
// Config "X<pin><pull>" (one pin instead of two) gives a cover switch whose
// one button works like a typical single-button blind control:
//   - a controlled cover is moving             -> STOP
//   - stopped, a cover is (nearly) closed      -> OPEN
//   - stopped, every cover is (nearly) open    -> CLOSE
//   - stopped part-way                         -> reverse the last movement
// The state comes from the local cover (when cover_index points to one), from
// the switch's own commands, and from reports of bound covers: bind the
// cover's WindowCovering server cluster to this endpoint and it reports
// CurrentPositionLiftPercentage here. Several covers can report to one switch
// (one button, many blinds).
//
// The moving state comes, best first, from:
//   - the cover's own moving state, when it reports one and is bound for it:
//     OperationalStatus, the Moving attribute of covers running this firmware,
//     or SONOFF's motor status (MINI-ZBRBS: cluster 0xFC11, attribute 0x5013;
//     bind that cluster to this endpoint as well);
//   - its position reports. Covers report either only when they stop, or
//     while moving too (the MINI-ZBRBS every 5 s, plus its final position
//     twice when it stops). After our open/close a cover counts as moving
//     until it reaches the end, repeats a position, reports a new position
//     (a cover that reports only when it stops), or goes quiet (one that
//     reports while moving); lift changes in quick succession also mean
//     moving when the movement was started elsewhere.
// The direction of the last movement is learnt from our commands and from
// the reports, so "reverse" also works after Home Assistant moved the cover.
// Without any feedback the button cycles open -> stop -> close -> stop.
// If the pin already belongs to a switch ("S" entry), the button is shared:
// the switch keeps working and this cover switch listens to the same presses.

#define SINGLE_MOVING_WINDOW_MS       7000  // lift changes this close together -> moving (covers that report
                                            // while moving do so every few seconds: MINI-ZBRBS every 5 s)
#define SINGLE_TRAVEL_TIMEOUT_MS      60000 // our open/close counts as running at most this long
#define SINGLE_STOP_SETTLE_MS         1500  // lift changes right after our stop are the cover settling
#define SINGLE_START_IGNORE_MS        500   // reports this soon after our open/close predate it
#define SINGLE_CLOSED_LIFT_PERCENT    95    // lift >= this (0 = open, 100 = closed) counts as closed,
                                            // lift <= 100 - this counts as open

static uint8_t single_lift_is_closed(zigbee_cover_switch_cluster *cluster, uint8_t lift) {
    // "reversal" flips the interpretation for covers that report 0 = closed
    return cluster->reversal ? (lift <= 100 - SINGLE_CLOSED_LIFT_PERCENT)
                             : (lift >= SINGLE_CLOSED_LIFT_PERCENT);
}

static uint8_t single_lift_is_open(zigbee_cover_switch_cluster *cluster, uint8_t lift) {
    return cluster->reversal ? (lift >= SINGLE_CLOSED_LIFT_PERCENT)
                             : (lift <= 100 - SINGLE_CLOSED_LIFT_PERCENT);
}

// Has a cover at this lift reached the end that `cmd` moves it to?
static uint8_t single_lift_at_end(zigbee_cover_switch_cluster *cluster, uint8_t cmd, uint8_t lift) {
    return cmd == ZCL_CMD_WINDOW_COVERING_DOWN_CLOSE ? single_lift_is_closed(cluster, lift)
                                                     : single_lift_is_open(cluster, lift);
}

static uint8_t single_has_local_cover(zigbee_cover_switch_cluster *cluster) {
    return cluster->cover_index != 0 && cluster->cover_index <= cover_clusters_cnt;
}

static uint8_t single_cmd_is_move(uint8_t cmd) {
    return cmd == ZCL_CMD_WINDOW_COVERING_UP_OPEN || cmd == ZCL_CMD_WINDOW_COVERING_DOWN_CLOSE;
}

// How long after `ref` time `t` is (negative: before it)
static int32_t single_since(uint32_t t, uint32_t ref) {
    return (int32_t)(t - ref);
}

static uint8_t single_remote_used(cover_switch_remote_cover_t *remote) {
    return remote->valid || remote->moving != COVER_SWITCH_REMOTE_MOVING_UNKNOWN;
}

// A position repeated after the last change: the cover stopped there
static uint8_t single_remote_settled(cover_switch_remote_cover_t *remote) {
    return remote->settled_ms != 0 && remote->last_change_ms != 0 &&
           single_since(remote->settled_ms, remote->last_change_ms) >= 0;
}

// Our last open/close hasn't finished, as far as our own commands go
static uint8_t single_move_pending(zigbee_cover_switch_cluster *cluster, uint32_t now) {
    return single_cmd_is_move(cluster->last_cmd) && !cluster->travel_done &&
           (now - cluster->last_cmd_ms) < SINGLE_TRAVEL_TIMEOUT_MS;
}

// Has this cover finished the movement our last open/close started?
static uint8_t single_remote_done(zigbee_cover_switch_cluster *cluster,
                                  cover_switch_remote_cover_t *remote, uint32_t now) {
    // Its own word, given since our command
    if (remote->moving != COVER_SWITCH_REMOTE_MOVING_UNKNOWN && !remote->moving_assumed &&
        single_since(remote->moving_ms, cluster->last_cmd_ms) >= 0) {
        if (remote->moving != ZCL_ATTR_WINDOW_COVERING_MOVING_STOPPED) {
            return 0;
        }
        if (single_since(remote->moving_ms, cluster->last_cmd_ms) >= SINGLE_START_IGNORE_MS) {
            return 1;
        }
        // "stopped" right after our command may predate it: go by the position
    }
    if (!remote->valid || remote->lift_stale) {
        return 0;  // no usable position or stopped report since the cover may have moved
    }
    // At the end this command drives it to (also when it was there already)
    if (single_lift_at_end(cluster, cluster->last_cmd, remote->lift)) {
        return 1;
    }
    if (remote->last_change_ms == 0 ||
        single_since(remote->last_change_ms, cluster->last_cmd_ms) < SINGLE_START_IGNORE_MS) {
        return 0;  // no movement seen since our command yet
    }
    if (single_remote_settled(remote)) {
        return 1;
    }
    // A cover that reports only when it stops: a new position means it stopped
    if (!remote->continuous) {
        return 1;
    }
    // A cover that reports while moving goes quiet when it stops
    return (now - remote->last_change_ms) >= SINGLE_MOVING_WINDOW_MS;
}

// Our last open/close is still under way (as far as we know)
static uint8_t single_is_running(zigbee_cover_switch_cluster *cluster, uint32_t now) {
    if (!single_move_pending(cluster, now)) {
        return 0;
    }
    uint8_t any = 0;
    for (int i = 0; i < COVER_SWITCH_MAX_REMOTE_COVERS; i++) {
        cover_switch_remote_cover_t *remote = &cluster->remote_covers[i];
        if (!single_remote_used(remote)) {
            continue;
        }
        any = 1;
        if (!single_remote_done(cluster, remote, now)) {
            return 1;
        }
    }
    return any ? 0 : 1;  // no feedback at all: running until the travel timeout
}

// Is this cover moving, whoever started it?
static uint8_t single_remote_moving(zigbee_cover_switch_cluster *cluster,
                                    cover_switch_remote_cover_t *remote, uint32_t now) {
    if (remote->moving != COVER_SWITCH_REMOTE_MOVING_UNKNOWN &&
        (now - remote->moving_ms) < SINGLE_TRAVEL_TIMEOUT_MS) {
        if (remote->moving_assumed && remote->last_change_ms != 0 &&
            single_since(remote->last_change_ms, remote->moving_ms) >= SINGLE_STOP_SETTLE_MS) {
            return 1;  // we assumed our stop stopped it, but its position kept changing: it missed the stop
        }
        return remote->moving != ZCL_ATTR_WINDOW_COVERING_MOVING_STOPPED;
    }
    // Lift changing in quick succession (a cover that reports while moving), unless it has
    // repeated its position since or reached an end
    return remote->valid && remote->streak >= 2 && remote->last_change_ms != 0 &&
           (now - remote->last_change_ms) < SINGLE_MOVING_WINDOW_MS &&
           !single_remote_settled(remote) &&
           !single_lift_is_closed(cluster, remote->lift) &&
           !single_lift_is_open(cluster, remote->lift);
}

uint8_t cover_switch_single_get_cmd(zigbee_cover_switch_cluster *cluster) {
    uint32_t now        = hal_millis();
    uint8_t  have_state = 0;
    uint8_t  any_moving = single_is_running(cluster, now);
    uint8_t  any_closed = 0;
    uint8_t  all_open   = 1;

    if (single_has_local_cover(cluster)) {
        zigbee_cover_cluster *cover = &cover_clusters[cluster->cover_index - 1];
        have_state = 1;
        if (cover->moving != ZCL_ATTR_WINDOW_COVERING_MOVING_STOPPED) {
            any_moving = 1;
        }
        if (single_lift_is_closed(cluster, cover->position)) {
            any_closed = 1;
        }
        if (!single_lift_is_open(cluster, cover->position)) {
            all_open = 0;
        }
    }

    for (int i = 0; i < COVER_SWITCH_MAX_REMOTE_COVERS; i++) {
        cover_switch_remote_cover_t *remote = &cluster->remote_covers[i];
        if (!single_remote_used(remote)) {
            continue;
        }
        if (single_remote_moving(cluster, remote, now)) {
            any_moving = 1;
        }
        if (!remote->valid || remote->lift_stale) {
            all_open = 0;
            continue;
        }
        have_state = 1;
        if (single_lift_is_closed(cluster, remote->lift)) {
            any_closed = 1;
        }
        if (!single_lift_is_open(cluster, remote->lift)) {
            all_open = 0;
        }
    }

    if (any_moving) {
        return ZCL_CMD_WINDOW_COVERING_STOP;
    }
    if (have_state && any_closed) {
        return ZCL_CMD_WINDOW_COVERING_UP_OPEN;
    }
    if (have_state && all_open) {
        return ZCL_CMD_WINDOW_COVERING_DOWN_CLOSE;
    }
    // Part-way, or no feedback at all: reverse the last movement
    return cluster->last_direction == ZCL_CMD_WINDOW_COVERING_UP_OPEN
           ? ZCL_CMD_WINDOW_COVERING_DOWN_CLOSE
           : ZCL_CMD_WINDOW_COVERING_UP_OPEN;
}

static void single_on_press(zigbee_cover_switch_cluster *cluster) {
    uint8_t  cmd = cover_switch_single_get_cmd(cluster);
    uint32_t now = hal_millis();

    if (now == 0) {
        now = 1;
    }
    for (int i = 0; i < COVER_SWITCH_MAX_REMOTE_COVERS; i++) {
        cover_switch_remote_cover_t *remote = &cluster->remote_covers[i];
        remote->streak = 0;  // "reports while moving" is learnt within one movement
        if (cmd == ZCL_CMD_WINDOW_COVERING_STOP) {
            remote->last_change_ms = 0;
            if (remote->moving != COVER_SWITCH_REMOTE_MOVING_UNKNOWN &&
                remote->moving != ZCL_ATTR_WINDOW_COVERING_MOVING_STOPPED) {
                // until it says so itself
                remote->moving         = ZCL_ATTR_WINDOW_COVERING_MOVING_STOPPED;
                remote->moving_ms      = now;
                remote->moving_assumed = 1;
            }
        } else if (remote->valid && !single_lift_at_end(cluster, cmd, remote->lift)) {
            // We may be leaving this position. A lost final report must not keep
            // telling the button to drive toward the same end on every press.
            remote->lift_stale = 1;
        }
    }
    if (cmd == ZCL_CMD_WINDOW_COVERING_STOP) {
        // Stopped: the last direction stays, so the next press reverses it
        cluster->travel_done = 1;
        cluster->stop_ms     = now;
    } else {
        cluster->last_direction = cmd;
        cluster->travel_done    = 0;
    }
    cluster->last_cmd    = cmd;
    cluster->last_cmd_ms = now;

    cluster->present_value = cmd == ZCL_CMD_WINDOW_COVERING_UP_OPEN ? MULTISTATE_OPEN
                           : cmd == ZCL_CMD_WINDOW_COVERING_DOWN_CLOSE ? MULTISTATE_CLOSE
                           : MULTISTATE_STOP;
    if (!cluster->hosted) {  // a hosted one shares the endpoint with a switch that reports presses itself
        hal_zigbee_notify_attribute_changed(cluster->endpoint,
                                            ZCL_CLUSTER_MULTISTATE_INPUT_BASIC,
                                            ZCL_ATTR_MULTISTATE_INPUT_PRESENT_VALUE);
    }

    if (single_has_local_cover(cluster)) {
        cover_switch_trigger_local_cmd(cluster, cmd);
    }
    cover_switch_trigger_binding_cmd(cluster, cmd);
}

static void single_on_release(zigbee_cover_switch_cluster *cluster) {
    cluster->present_value = MULTISTATE_RELEASED;
    if (!cluster->hosted) {
        hal_zigbee_notify_attribute_changed(cluster->endpoint,
                                            ZCL_CLUSTER_MULTISTATE_INPUT_BASIC,
                                            ZCL_ATTR_MULTISTATE_INPUT_PRESENT_VALUE);
    }
}

static cover_switch_remote_cover_t *single_find_remote(zigbee_cover_switch_cluster *cluster,
                                                       uint16_t addr, uint8_t endpoint) {
    cover_switch_remote_cover_t *free_slot = NULL;
    cover_switch_remote_cover_t *oldest    = &cluster->remote_covers[0];

    for (int i = 0; i < COVER_SWITCH_MAX_REMOTE_COVERS; i++) {
        cover_switch_remote_cover_t *remote = &cluster->remote_covers[i];
        uint8_t used = single_remote_used(remote);
        if (used && remote->addr == addr && remote->endpoint == endpoint) {
            return remote;
        }
        if (!used && free_slot == NULL) {
            free_slot = remote;
        }
        if (remote->last_report_ms < oldest->last_report_ms) {
            oldest = remote;
        }
    }

    cover_switch_remote_cover_t *slot = free_slot ? free_slot : oldest;
    slot->addr           = addr;
    slot->endpoint       = endpoint;
    slot->valid          = 0;
    slot->lift           = 0;
    slot->lift_stale     = 0;
    slot->moving         = COVER_SWITCH_REMOTE_MOVING_UNKNOWN;
    slot->moving_assumed = 0;
    slot->streak         = 0;
    slot->continuous     = 0;
    slot->last_change_ms = 0;
    slot->last_report_ms = 0;
    slot->moving_ms      = 0;
    slot->settled_ms     = 0;
    return slot;
}

// The moving state a cover reports, or COVER_SWITCH_REMOTE_MOVING_UNKNOWN if this isn't one
static uint8_t single_reported_moving(uint16_t cluster_id, uint16_t attribute_id, uint8_t data_type,
                                      const uint8_t *value) {
    if (cluster_id == ZCL_CLUSTER_WINDOW_COVERING &&
        attribute_id == ZCL_ATTR_WINDOW_COVERING_MOVING &&
        data_type == ZCL_DATA_TYPE_ENUM8) {
        return value[0];  // covers running this firmware
    }
    uint8_t lift_status = 0xFF;
    if (cluster_id == ZCL_CLUSTER_WINDOW_COVERING &&
        attribute_id == ZCL_ATTR_WINDOW_COVERING_OPERATIONAL_STATUS &&
        data_type == ZCL_DATA_TYPE_BITMAP8) {
        lift_status = (value[0] >> 2) & 0x03;  // standard OperationalStatus: bits 2-3 = lift
    } else if (cluster_id == ZCL_CLUSTER_SONOFF_EWELINK &&
               attribute_id == ZCL_ATTR_SONOFF_MOTOR_RUN_STATUS &&
               data_type == ZCL_DATA_TYPE_UINT8) {
        lift_status = value[0];                // SONOFF motor status
    }
    // 0 stopped, 1 opening, 2 closing
    return lift_status == 0 ? ZCL_ATTR_WINDOW_COVERING_MOVING_STOPPED
         : lift_status == 1 ? ZCL_ATTR_WINDOW_COVERING_MOVING_OPENING
         : lift_status == 2 ? ZCL_ATTR_WINDOW_COVERING_MOVING_CLOSING
         : COVER_SWITCH_REMOTE_MOVING_UNKNOWN;
}

void cover_switch_cluster_on_attribute_report(uint8_t endpoint, uint16_t cluster_id,
                                              uint16_t src_addr, uint8_t src_endpoint,
                                              uint16_t attribute_id, uint8_t data_type,
                                              const uint8_t *value) {
    if ((cluster_id != ZCL_CLUSTER_WINDOW_COVERING && cluster_id != ZCL_CLUSTER_SONOFF_EWELINK) ||
        value == NULL ||
        endpoint >=
        sizeof(cover_switch_cluster_by_endpoint) / sizeof(cover_switch_cluster_by_endpoint[0])) {
        return;
    }
    zigbee_cover_switch_cluster *cluster = cover_switch_cluster_by_endpoint[endpoint];
    if (cluster == NULL || !cluster->single_button) {
        return;
    }

    uint32_t now = hal_millis();
    if (now == 0) {
        now = 1;
    }
    uint8_t pending = single_move_pending(cluster, now);

    if (cluster_id == ZCL_CLUSTER_WINDOW_COVERING &&
        attribute_id == ZCL_ATTR_WINDOW_COVERING_CURRENT_POSITION_LIFT_PERCENTAGE) {
        if (data_type != ZCL_DATA_TYPE_UINT8 || value[0] > 100) {
            return;
        }
        cover_switch_remote_cover_t *remote = single_find_remote(cluster, src_addr, src_endpoint);
        uint8_t settling = cluster->stop_ms != 0 &&
                           (now - cluster->stop_ms) < SINGLE_STOP_SETTLE_MS;
        if (remote->valid && remote->lift != value[0] && !settling) {
            uint8_t quick = remote->last_change_ms != 0 &&
                            (now - remote->last_change_ms) < SINGLE_MOVING_WINDOW_MS;
            remote->streak = quick ? (remote->streak < 255 ? remote->streak + 1 : 255) : 1;
            if (remote->streak >= 2) {
                remote->continuous = 1;
            }
            remote->last_change_ms = now;
            // Learn the direction, also for movements started elsewhere
            uint8_t closing = cluster->reversal ? (value[0] < remote->lift) : (value[0] >
                                                                               remote->lift);
            cluster->last_direction = closing ? ZCL_CMD_WINDOW_COVERING_DOWN_CLOSE
                                              : ZCL_CMD_WINDOW_COVERING_UP_OPEN;
        } else if (remote->valid && remote->lift == value[0] && remote->last_change_ms != 0 &&
                   !settling) {
            remote->settled_ms = now;  // the same position again after moving: it stopped there
        }
        // Delayed repeats of the old sample don't prove the cover is still there.
        if (!remote->valid || remote->lift != value[0]) {
            remote->lift_stale = 0;
        }
        remote->lift           = value[0];
        remote->valid          = 1;
        remote->last_report_ms = now;
    } else {
        uint8_t moving = single_reported_moving(cluster_id, attribute_id, data_type, value);
        if (moving == COVER_SWITCH_REMOTE_MOVING_UNKNOWN) {
            return;
        }
        cover_switch_remote_cover_t *remote = single_find_remote(cluster, src_addr, src_endpoint);
        remote->moving         = moving;
        remote->moving_ms      = now;
        remote->moving_assumed = 0;
        remote->last_report_ms = now;
        if (moving == ZCL_ATTR_WINDOW_COVERING_MOVING_OPENING ||
            moving == ZCL_ATTR_WINDOW_COVERING_MOVING_CLOSING) {
            uint8_t cmd = moving == ZCL_ATTR_WINDOW_COVERING_MOVING_OPENING
                          ? ZCL_CMD_WINDOW_COVERING_UP_OPEN : ZCL_CMD_WINDOW_COVERING_DOWN_CLOSE;
            if (remote->valid && !single_lift_at_end(cluster, cmd, remote->lift)) {
                remote->lift_stale = 1;  // another switch can move it too
            }
            cluster->last_direction = cmd;
        }
    }
    // Every cover has finished our open/close
    if (pending && !single_is_running(cluster, now)) {
        cluster->travel_done = 1;
    }
}

// ============================================================================
// NVM Persistence
// ============================================================================

void cover_switch_cluster_store_attrs_to_nv(zigbee_cover_switch_cluster *cluster) {
    nv_config_buffer.cover_index = cluster->cover_index;
    nv_config_buffer.reversal    = cluster->reversal;
    nv_config_buffer.local_mode  = cluster->local_mode;
    nv_config_buffer.binded_mode = cluster->binded_mode;
    nv_config_buffer.switch_type = cluster->switch_type;

    hal_nvm_write(NV_ITEM_COVER_SWITCH_CONFIG(cluster->cover_switch_idx),
                  sizeof(zigbee_cover_switch_cluster_config),
                  (uint8_t *)&nv_config_buffer);
}

void cover_switch_cluster_load_attrs_from_nv(zigbee_cover_switch_cluster *cluster) {
    hal_nvm_status_t st = hal_nvm_read(
        NV_ITEM_COVER_SWITCH_CONFIG(cluster->cover_switch_idx),
        sizeof(zigbee_cover_switch_cluster_config),
        (uint8_t *)&nv_config_buffer);

    if (st != HAL_NVM_SUCCESS) {
        printf("No cover switch config in NV, using defaults\r\n");
        return;
    }

    cluster->cover_index = nv_config_buffer.cover_index;
    cluster->reversal    = nv_config_buffer.reversal;
    cluster->local_mode  = nv_config_buffer.local_mode;
    cluster->binded_mode = nv_config_buffer.binded_mode;
    cluster->switch_type = nv_config_buffer.switch_type;
}

// ============================================================================
// Attribute Handlers
// ============================================================================

void cover_switch_cluster_on_write_attr(zigbee_cover_switch_cluster *cluster,
                                        uint16_t attribute_id) {
    switch (attribute_id) {
    case ZCL_ATTR_COVER_SWITCH_CONFIG_SWITCH_TYPE:
        // Update the switch press action based on new switch type
        if (cluster->switch_type == ZCL_COVER_SWITCH_TYPE_TOGGLE) {
            cluster->present_value = MULTISTATE_STOP;
        }else{
            cluster->present_value = MULTISTATE_RELEASED;
        }
        hal_zigbee_notify_attribute_changed(cluster->endpoint,
                                            ZCL_CLUSTER_MULTISTATE_INPUT_BASIC,
                                            ZCL_ATTR_MULTISTATE_INPUT_PRESENT_VALUE);
        cover_switch_cluster_store_attrs_to_nv(cluster);
        break;
    case ZCL_ATTR_COVER_SWITCH_CONFIG_COVER_INDEX:
    case ZCL_ATTR_COVER_SWITCH_CONFIG_REVERSAL:
    case ZCL_ATTR_COVER_SWITCH_CONFIG_LOCAL_MODE:
    case ZCL_ATTR_COVER_SWITCH_CONFIG_BINDED_MODE:
        cover_switch_cluster_store_attrs_to_nv(cluster);
        break;
    case ZCL_ATTR_COVER_SWITCH_CONFIG_LONG_PRESS_DUR:
        // Long press duration is shared between open and close buttons
        cluster->close_button->long_press_duration_ms =
            cluster->open_button->long_press_duration_ms;
        cover_switch_cluster_store_attrs_to_nv(cluster);
        break;
    }
}

void cover_switch_cluster_callback_attr_write_trampoline(uint8_t endpoint,
                                                         uint16_t attribute_id) {
    cover_switch_cluster_on_write_attr(cover_switch_cluster_by_endpoint[endpoint],
                                       attribute_id);
}

// ============================================================================
// Initialization
// ============================================================================

void cover_switch_cluster_init(zigbee_cover_switch_cluster *cluster) {
    // Attributes
    cluster->switch_type   = ZCL_COVER_SWITCH_TYPE_MOMENTARY;
    cluster->cover_index   = cluster->cover_switch_idx + 1;
    cluster->reversal      = 0;
    cluster->local_mode    = ZCL_COVER_SWITCH_MODE_HYBRID;
    cluster->binded_mode   = ZCL_COVER_SWITCH_MODE_HYBRID;
    cluster->present_value = MULTISTATE_RELEASED;

    // State
    cluster->binded_moving  = ZCL_ATTR_WINDOW_COVERING_MOVING_STOPPED;
    cluster->last_cmd       = 0xFF;
    cluster->last_direction = ZCL_CMD_WINDOW_COVERING_DOWN_CLOSE;  // first press opens
    cluster->travel_done    = 1;
    cluster->last_cmd_ms    = 0;
    cluster->stop_ms        = 0;
    for (int i = 0; i < COVER_SWITCH_MAX_REMOTE_COVERS; i++) {
        cluster->remote_covers[i].valid          = 0;
        cluster->remote_covers[i].moving         = COVER_SWITCH_REMOTE_MOVING_UNKNOWN;
        cluster->remote_covers[i].streak         = 0;
        cluster->remote_covers[i].continuous     = 0;
        cluster->remote_covers[i].last_change_ms = 0;
        cluster->remote_covers[i].last_report_ms = 0;
        cluster->remote_covers[i].moving_ms      = 0;
    }
}

void cover_switch_cluster_add_to_endpoint(zigbee_cover_switch_cluster *cluster,
                                          hal_zigbee_endpoint *endpoint) {
    cover_switch_cluster_by_endpoint[endpoint->endpoint] = cluster;
    cluster->endpoint = endpoint->endpoint;
    cover_switch_cluster_init(cluster);
    cover_switch_cluster_load_attrs_from_nv(cluster);

    if (cluster->single_button) {
        if (cluster->shared_button) {
            cluster->shared_listener.on_press       = (ev_button_callback_t)single_on_press;
            cluster->shared_listener.on_release     = (ev_button_callback_t)single_on_release;
            cluster->shared_listener.on_long_press  = NULL;
            cluster->shared_listener.callback_param = cluster;
            cluster->open_button->extra_listener    = &cluster->shared_listener;
        } else {
            cluster->open_button->on_press       = (ev_button_callback_t)single_on_press;
            cluster->open_button->on_release     = (ev_button_callback_t)single_on_release;
            cluster->open_button->on_long_press  = NULL;
            cluster->open_button->callback_param = cluster;
        }
    } else {
        cluster->open_button->on_press =
            (ev_button_callback_t)cover_switch_cluster_on_button_press;
        cluster->open_button->on_release =
            (ev_button_callback_t)cover_switch_cluster_on_button_release;
        cluster->open_button->on_long_press =
            (ev_button_callback_t)cover_switch_cluster_on_button_long_press;
        cluster->open_button->callback_param = cluster;

        cluster->close_button->on_press =
            (ev_button_callback_t)cover_switch_cluster_on_button_press;
        cluster->close_button->on_release =
            (ev_button_callback_t)cover_switch_cluster_on_button_release;
        cluster->close_button->on_long_press =
            (ev_button_callback_t)cover_switch_cluster_on_button_long_press;
        cluster->close_button->callback_param = cluster;
    }

    // Configuration attributes on CoverSwitchConfig SERVER cluster (manufacturer-specific)
    SETUP_ATTR_FOR_TABLE(cluster->config_attr_infos, 0,
                         ZCL_ATTR_COVER_SWITCH_CONFIG_SWITCH_TYPE, ZCL_DATA_TYPE_ENUM8,
                         ATTR_WRITABLE, cluster->switch_type);
    SETUP_ATTR_FOR_TABLE(cluster->config_attr_infos, 1,
                         ZCL_ATTR_COVER_SWITCH_CONFIG_COVER_INDEX, ZCL_DATA_TYPE_UINT8,
                         ATTR_WRITABLE, cluster->cover_index);
    SETUP_ATTR_FOR_TABLE(cluster->config_attr_infos, 2,
                         ZCL_ATTR_COVER_SWITCH_CONFIG_REVERSAL, ZCL_DATA_TYPE_BOOLEAN,
                         ATTR_WRITABLE, cluster->reversal);
    SETUP_ATTR_FOR_TABLE(cluster->config_attr_infos, 3,
                         ZCL_ATTR_COVER_SWITCH_CONFIG_LOCAL_MODE, ZCL_DATA_TYPE_ENUM8,
                         ATTR_WRITABLE, cluster->local_mode);
    SETUP_ATTR_FOR_TABLE(cluster->config_attr_infos, 4,
                         ZCL_ATTR_COVER_SWITCH_CONFIG_BINDED_MODE, ZCL_DATA_TYPE_ENUM8,
                         ATTR_WRITABLE, cluster->binded_mode);
    SETUP_ATTR_FOR_TABLE(cluster->config_attr_infos, 5,
                         ZCL_ATTR_COVER_SWITCH_CONFIG_LONG_PRESS_DUR, ZCL_DATA_TYPE_UINT16,
                         ATTR_WRITABLE, cluster->open_button->long_press_duration_ms);

    // CoverSwitchConfig SERVER cluster (manufacturer-specific)
    endpoint->clusters[endpoint->cluster_count].cluster_id      = ZCL_CLUSTER_COVER_SWITCH_CONFIG;
    endpoint->clusters[endpoint->cluster_count].attribute_count = 6;
    endpoint->clusters[endpoint->cluster_count].attributes      = cluster->config_attr_infos;
    endpoint->clusters[endpoint->cluster_count].is_server       = 1;
    endpoint->cluster_count++;

    // WindowCovering CLIENT cluster (for binding to other devices)
    endpoint->clusters[endpoint->cluster_count].cluster_id      = ZCL_CLUSTER_WINDOW_COVERING;
    endpoint->clusters[endpoint->cluster_count].attribute_count = 0;
    endpoint->clusters[endpoint->cluster_count].attributes      = NULL;
    endpoint->clusters[endpoint->cluster_count].is_server       = 0; // CLIENT
    endpoint->cluster_count++;

    if (cluster->single_button) {
        // SONOFF's manufacturer cluster, CLIENT: lets a MINI-ZBRBS bind its motor status here
        endpoint->clusters[endpoint->cluster_count].cluster_id      = ZCL_CLUSTER_SONOFF_EWELINK;
        endpoint->clusters[endpoint->cluster_count].attribute_count = 0;
        endpoint->clusters[endpoint->cluster_count].attributes      = NULL;
        endpoint->clusters[endpoint->cluster_count].is_server       = 0; // CLIENT
        endpoint->cluster_count++;
    }

    if (cluster->hosted) {
        return;  // the switch on this endpoint already reports the button's presses (MultiStateInput)
    }

    // MultiStateInput for button press action reporting
    SETUP_ATTR_FOR_TABLE(cluster->multistate_attr_infos, 0,
                         ZCL_ATTR_MULTISTATE_INPUT_NUMBER_OF_STATES, ZCL_DATA_TYPE_UINT16,
                         ATTR_READONLY, multistate_num_of_states);
    SETUP_ATTR_FOR_TABLE(cluster->multistate_attr_infos, 1,
                         ZCL_ATTR_MULTISTATE_INPUT_OUT_OF_SERVICE, ZCL_DATA_TYPE_BOOLEAN,
                         ATTR_READONLY, multistate_out_of_service);
    SETUP_ATTR_FOR_TABLE(cluster->multistate_attr_infos, 2,
                         ZCL_ATTR_MULTISTATE_INPUT_PRESENT_VALUE, ZCL_DATA_TYPE_UINT16,
                         ATTR_READONLY, cluster->present_value);
    SETUP_ATTR_FOR_TABLE(cluster->multistate_attr_infos, 3,
                         ZCL_ATTR_MULTISTATE_INPUT_STATUS_FLAGS, ZCL_DATA_TYPE_BITMAP8,
                         ATTR_READONLY, multistate_flags);

    endpoint->clusters[endpoint->cluster_count].cluster_id =
        ZCL_CLUSTER_MULTISTATE_INPUT_BASIC;
    endpoint->clusters[endpoint->cluster_count].attribute_count = 4;
    endpoint->clusters[endpoint->cluster_count].attributes      = cluster->multistate_attr_infos;
    endpoint->clusters[endpoint->cluster_count].is_server       = 1;
    endpoint->cluster_count++;
}
