#ifndef _COVER_SWITCH_CLUSTER_H_
#define _COVER_SWITCH_CLUSTER_H_

#include "base_components/button.h"
#include "hal/zigbee.h"
#include <stdint.h>

typedef struct {
    uint8_t cover_index;
    uint8_t reversal;
    uint8_t local_mode;
    uint8_t binded_mode;
    uint8_t switch_type;
} zigbee_cover_switch_cluster_config;

// Covers that report their lift position to a single-button cover switch
// (one entry per reporting device/endpoint).
#define COVER_SWITCH_MAX_REMOTE_COVERS        4
#define COVER_SWITCH_REMOTE_MOVING_UNKNOWN    0xFF

typedef struct {
    uint16_t addr;
    uint8_t  endpoint;
    uint8_t  valid;           // lift has been reported at least once
    uint8_t  lift;            // CurrentPositionLiftPercentage: 0 = open, 100 = closed
    uint8_t  lift_stale;      // movement may have left this position; don't use it as an end hint
    uint8_t  moving;          // reported moving state, or COVER_SWITCH_REMOTE_MOVING_UNKNOWN
    uint8_t  streak;          // lift changes in a row, each within the moving window of the last
    uint8_t  continuous;      // seen reporting while moving (not only when it stops)
    uint8_t  moving_assumed;  // moving state is our guess (we sent stop), not its report
    uint32_t last_change_ms;  // when lift last changed (0 = not recently)
    uint32_t last_report_ms;
    uint32_t moving_ms;       // when the moving state was reported
    uint32_t settled_ms;      // when it last repeated an unchanged position (0 = never)
} cover_switch_remote_cover_t;

typedef struct {
    // Parameters
    uint8_t                     cover_switch_idx;
    uint8_t                     endpoint;
    button_t *                  open_button;
    button_t *                  close_button;

    // Attributes
    uint8_t                     switch_type;
    uint8_t                     cover_index;
    uint8_t                     reversal;
    uint8_t                     local_mode;
    uint8_t                     binded_mode;
    hal_zigbee_attribute        config_attr_infos[6];

    uint16_t                    present_value;
    hal_zigbee_attribute        multistate_attr_infos[4];

    // State
    uint8_t                     binded_moving;

    // Single-button mode (config "X<pin><pull>"): one button cycles
    // stop / open / close based on the state the covers report.
    uint8_t                     single_button;
    uint8_t                     shared_button;   // button also drives a switch ("S" on the same pin)
    uint8_t                     hosted;          // lives on that switch's endpoint (no endpoint of its own)
    button_listener_t           shared_listener;
    uint8_t                     last_cmd;        // last command sent by single-button mode
    uint8_t                     last_direction;  // direction of the last movement (ours, or seen in reports)
    uint8_t                     travel_done;     // our last open/close has finished
    uint32_t                    last_cmd_ms;
    uint32_t                    stop_ms;         // when we last sent stop (0 = never)
    cover_switch_remote_cover_t remote_covers[COVER_SWITCH_MAX_REMOTE_COVERS];
} zigbee_cover_switch_cluster;

void cover_switch_cluster_add_to_endpoint(zigbee_cover_switch_cluster *cluster,
                                          hal_zigbee_endpoint *endpoint);

void cover_switch_cluster_callback_attr_write_trampoline(uint8_t endpoint, uint16_t attribute_id);

/** Attribute report from a bound cover (WindowCovering cluster) */
void cover_switch_cluster_on_attribute_report(uint8_t endpoint, uint16_t cluster_id,
                                              uint16_t src_addr, uint8_t src_endpoint,
                                              uint16_t attribute_id, uint8_t data_type,
                                              const uint8_t *value);

#endif
