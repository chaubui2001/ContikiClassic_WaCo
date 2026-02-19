/**
 * @file aodv-rpl-route.h
 * @brief P2P route table types and API for AODV-RPL (RFC 9854).
 *
 * Defines the `aodv_rpl_p2p_route_t` structure and functions for
 * managing both DAG-based (uip-ds6) and P2P routes discovered via
 * RREQ/RREP exchanges.
 *
 * @see RFC 9854 Section 6-9
 * @see aodv-rpl-route.c
 *
 * @author AODV-RPL Project
 * @date   2026-02-18
 */

#ifndef AODV_RPL_ROUTE_H
#define AODV_RPL_ROUTE_H

#include "net/aodv-rpl/aodv-rpl-conf.h"
#include "net/ip/uip.h"
#include "net/ipv6/uip-ds6-route.h"

/*---------------------------------------------------------------------------*/
/** @name Forward declarations
 *  @{ */
struct aodv_rpl_dag;
/** @} */

/*---------------------------------------------------------------------------*/
/** @name P2P Route Flags
 *  @{ */
#define AODV_RPL_ROUTE_FLAG_VALID     0x01  /**< Route is usable. */
#define AODV_RPL_ROUTE_FLAG_STALE     0x02  /**< Pending deletion. */
#define AODV_RPL_ROUTE_FLAG_SYMMETRIC 0x04  /**< Symmetric link verified. */
#define AODV_RPL_ROUTE_FLAG_P2P       0x08  /**< Route discovered via P2P. */
/** @} */

/*---------------------------------------------------------------------------*/
/** @name P2P Route Structure
 *  @{ */

/**
 * A point-to-point route discovered via AODV-RPL RREQ/RREP.
 *
 * Stored in a MEMB/LIST pool managed by aodv-rpl-route.c.
 */
typedef struct aodv_rpl_p2p_route {
  struct aodv_rpl_p2p_route *next;  /**< Linked-list pointer. */
  uip_ipaddr_t dest;                /**< Destination address. */
  uip_ipaddr_t next_hop;            /**< Next-hop towards dest. */
  uip_ipaddr_t originator;          /**< OrigNode that initiated RREQ. */
  struct aodv_rpl_dag *dag;         /**< Associated DAG (may be NULL). */
  uint32_t lifetime;                /**< Route lifetime in seconds. */
  uint16_t seqno;                   /**< Destination Sequence Number. */
  uint8_t hop_count;                /**< Hop count to destination. */
  uint8_t flags;                    /**< AODV_RPL_ROUTE_FLAG_* flags. */
} aodv_rpl_p2p_route_t;

/** @} */

/*---------------------------------------------------------------------------*/
/** @name P2P Route Table API
 *
 *  Functions marked **User API** are safe to call from application code.
 *  Functions marked **Internal API** are called by other AODV-RPL modules.
 *  @{ */

/**
 * @brief Initialize the P2P route table.
 * @note **Internal API** — called once by aodv_rpl_init().
 */
void aodv_rpl_route_init(void);

/**
 * @brief Look up a DAG route (uip-ds6 routing table).
 * @param dest  Destination IPv6 address.
 * @return Pointer to the uip-ds6 route entry, or NULL.
 *
 * @note **Internal API** — called by aodv_rpl_route_get_nexthop(),
 *       aodv_rpl_route_refresh().
 */
uip_ds6_route_t *aodv_rpl_route_lookup(const uip_ipaddr_t *dest);

/**
 * @brief Look up a P2P route to a destination.
 * @param dest  Destination IPv6 address.
 * @return Pointer to the P2P route entry, or NULL.
 *
 * @note **User API** — call to check if a P2P route exists.
 * @note Called by: example apps, aodv_rpl_route_get_nexthop(),
 *       aodv_rpl_p2p_route_add(), aodv_rpl_route_invalidate().
 */
aodv_rpl_p2p_route_t *aodv_rpl_p2p_route_lookup(const uip_ipaddr_t *dest);

/**
 * @brief Resolve the next-hop for a destination.
 *
 * Lookup order (RFC 9854 §7): P2P first, then DAG, then default route.
 *
 * @param dest      Destination IPv6 address.
 * @param next_hop  [out] Buffer to receive the next-hop address.
 * @return 1 if a next hop was found, 0 otherwise.
 *
 * @note **User API** — call from application code to determine
 *       the next hop before sending data.
 */
int aodv_rpl_route_get_nexthop(const uip_ipaddr_t *dest,
                                uip_ipaddr_t *next_hop);

/**
 * @brief Add or update a P2P route.
 * @param dest        Destination address.
 * @param next_hop    Next-hop address towards dest.
 * @param originator  OrigNode that initiated the RREQ (may be NULL).
 * @param hop_count   Hop count to destination.
 * @param seqno       Destination Sequence Number.
 * @param lifetime    Route lifetime in seconds.
 * @param dag         Associated DAG (may be NULL).
 * @return Pointer to the route entry, or NULL on failure.
 *
 * @note **Internal API** — called by dio_input() in aodv-rpl-icmp6.c
 *       when processing an RREP option.
 * @see RFC 9854 §6.4 — TargNode sends RREP.
 */
aodv_rpl_p2p_route_t *aodv_rpl_p2p_route_add(const uip_ipaddr_t *dest,
                                               const uip_ipaddr_t *next_hop,
                                               const uip_ipaddr_t *originator,
                                               uint8_t hop_count,
                                               uint16_t seqno,
                                               uint32_t lifetime,
                                               struct aodv_rpl_dag *dag);

/**
 * @brief Remove a P2P route by destination address.
 * @note **Internal API** — called by route maintenance logic.
 */
void aodv_rpl_p2p_route_remove(const uip_ipaddr_t *dest);

/**
 * @brief Remove all P2P routes associated with a DAG.
 * @note **Internal API** — called by aodv_rpl_free_dag().
 */
void aodv_rpl_p2p_route_remove_by_dag(struct aodv_rpl_dag *dag);

/**
 * @brief Remove all P2P routes passing through a next hop.
 * @note **Internal API** — called by neighbor failure handling.
 */
void aodv_rpl_p2p_route_remove_by_nexthop(const uip_ipaddr_t *next_hop);

/**
 * @brief Invalidate a P2P route (mark stale, enter delete period).
 * @note **Internal API** — called on link failure detection.
 */
void aodv_rpl_route_invalidate(const uip_ipaddr_t *dest);

/**
 * @brief Refresh a P2P route's lifetime.
 * @note **Internal API** — called when data is forwarded via a route.
 */
int aodv_rpl_route_refresh(const uip_ipaddr_t *dest, uint32_t lifetime);

/**
 * @brief Update the sequence number for a P2P route.
 * @note **Internal API** — called when a newer RREP is received.
 */
int aodv_rpl_route_update_seqno(const uip_ipaddr_t *dest, uint16_t seqno);

/**
 * @brief Purge expired P2P routes from the table.
 * @note **Internal API** — called by handle_periodic_timer().
 */
void aodv_rpl_p2p_route_purge(void);

/**
 * @brief Get the number of active P2P routes.
 * @note **User API** — safe to call for monitoring/diagnostics.
 */
int aodv_rpl_p2p_route_count(void);

/**
 * @brief Iterator: get the first P2P route in the list.
 * @note **User API** — call for debugging or route enumeration.
 */
aodv_rpl_p2p_route_t *aodv_rpl_p2p_route_head(void);

/**
 * @brief Iterator: get the next P2P route after @p route.
 * @note **User API** — call for debugging or route enumeration.
 */
aodv_rpl_p2p_route_t *aodv_rpl_p2p_route_next(aodv_rpl_p2p_route_t *route);

/** @} */

#endif /* AODV_RPL_ROUTE_H */
