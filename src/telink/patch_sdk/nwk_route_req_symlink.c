// Route requests over one-way links: the check the Telink SDK leaves out.
//
// With nwkSymLink TRUE, the Zigbee spec (R22, 3.6.3.5.2) has a router discard
// a route request from a sender that isn't in its neighbour table, or whose
// outgoing cost is 0: a sender whose link status doesn't list this router, so
// it may not hear this router at all. The Telink SDK (3.7.2.0) sets nwkSymLink,
// but nwkRouteReqCmdHandler in libzb_router.a only compares the sender's
// LQI-based cost with NWK_COST_THRESHOLD_ONEHOP (7), which every frame passes.
//
// So a router that overhears a route request straight from a device that can't
// hear it back takes that device as the next hop of its route to the request's
// originator. Frames sent over such a route can be lost without any failure
// the stack would react to, and the route is never repaired. Seen with Telink
// wall switches bound to a SONOFF MINI-ZBRBS blind controller two metres away:
// the switch routed straight to the blind, which acknowledged each command at
// the MAC level and then ignored it.
//
// The wrapper below (linker --wrap, routers only) applies the spec's check
// before the SDK's handler runs. Link status messages come every 15 s without
// retries and get lost in a busy network (for example while every router hunts
// for a coordinator that is switched off), and the SDK clears a neighbour's
// outgoing cost 45 s after its last one, so a neighbour that confirmed the link
// within the last two minutes still counts. Until some neighbour has confirmed
// the link after start-up, nothing is dropped.

#pragma pack(push, 1)
#include "tl_common.h"
#include "zb_api.h"
#pragma pack(pop)

#include "telink_size_t_hack.h"

#include "nwk_route_req_symlink.h"

#define CONFIRMED_SLOTS     32
#define CONFIRMED_HOLD_S    120

typedef struct {
    u16 addr;
    u32 at_s; // 0 = empty
} confirmed_slot_t;

static confirmed_slot_t confirmed[CONFIRMED_SLOTS];
static u8  confirmed_since_start; // some neighbour has confirmed the link
static u32 uptime_s;
static u32 last_tick;
static u32 tick_rem;              // system ticks not yet counted as a second

static void update_uptime(void) {
    // clock_time() wraps every ~268 s: accumulate deltas, at least once a second
    u32 now   = clock_time();
    u32 delta = now - last_tick;

    last_tick = now;
    tick_rem += delta;
    while (tick_rem >= CLOCK_16M_SYS_TIMER_CLK_1S) {
        tick_rem -= CLOCK_16M_SYS_TIMER_CLK_1S;
        uptime_s++;
    }
}

static void mark_confirmed(u16 addr) {
    u8 slot = 0;

    for (u8 i = 0; i < CONFIRMED_SLOTS; i++) {
        if (confirmed[i].at_s != 0 && confirmed[i].addr == addr) {
            slot = i;
            break;
        }
        if (confirmed[i].at_s < confirmed[slot].at_s) {
            slot = i;   // otherwise reuse the oldest (or an empty) slot
        }
    }
    confirmed[slot].addr = addr;
    confirmed[slot].at_s = uptime_s ? uptime_s : 1;
}

static u8 confirmed_lately(u16 addr) {
    for (u8 i = 0; i < CONFIRMED_SLOTS; i++) {
        if (confirmed[i].at_s != 0 && confirmed[i].addr == addr) {
            return uptime_s - confirmed[i].at_s <= CONFIRMED_HOLD_S;
        }
    }
    return 0;
}

// Neighbours whose latest link status lists this router
static u8 note_confirmed_neighbours(void) {
    u8 any = 0;

    for (u8 i = 0; i < TL_ZB_NEIGHBOR_TABLE_SIZE; i++) {
        tl_zb_normal_neighbor_entry_t *n = &g_zb_neighborTbl.neighborTbl[i];
        if (!n->used || n->outgoingCost == 0 || n->addrmapIdx >= TL_ZB_NWK_ADDR_MAP_SIZE) {
            continue;
        }
        mark_confirmed(g_nwkAddrMap.addrMap[n->addrmapIdx].shortAddr);
        any = 1;
    }
    return any;
}

static int tick(void *arg) {
    (void)arg;
    update_uptime();
    if (zb_isDeviceJoinedNwk() && note_confirmed_neighbours()) {
        confirmed_since_start = 1;
    }
    return 0;   // keep the 1 s period
}

static u8 sender_confirmed(u16 sender) {
    tl_zb_normal_neighbor_entry_t *n = nwk_neTblGetByShortAddr(sender);

    if ((n != NULL && n->outgoingCost != 0) || confirmed_lately(sender)) {
        return 1;
    }
    if (!confirmed_since_start && note_confirmed_neighbours()) {
        confirmed_since_start = 1;
    }
    return !confirmed_since_start;   // right after start-up, accept everything
}

void __real_nwkRouteReqCmdHandler(void *ind, void *hdr, void *cmd);

void __wrap_nwkRouteReqCmdHandler(void *ind, void *hdr, void *cmd) {
    // The SDK passes the received buffer, which starts with the MAC indication
    u16 sender = ((zb_mscp_data_ind_t *)ind)->srcAddr.addr.shortAddr;

    if (!sender_confirmed(sender)) {
        zb_buf_free((zb_buf_t *)ind);   // the handler owns the buffer and frees it the same way
        return;
    }
    __real_nwkRouteReqCmdHandler(ind, hdr, cmd);
}

void nwk_route_req_symlink_init(void) {
    static u8 started;

    if (started) {
        return;
    }
    started   = 1;
    last_tick = clock_time();
    ev_timer_taskPost(tick, NULL, 1000);
}
