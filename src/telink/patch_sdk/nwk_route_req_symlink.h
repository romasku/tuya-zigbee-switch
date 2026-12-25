#ifndef _NWK_ROUTE_REQ_SYMLINK_H_
#define _NWK_ROUTE_REQ_SYMLINK_H_

// Routers only: makes route requests over one-way links get ignored, as the
// Zigbee spec requires (see nwk_route_req_symlink.c). Call once after zb_init().
void nwk_route_req_symlink_init(void);

#endif
