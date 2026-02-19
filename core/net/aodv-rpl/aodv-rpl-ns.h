/**
 * @file aodv-rpl-ns.h
 * @brief Node storage and source routing API for AODV-RPL (RFC 9854).
 *
 * With MOP=4 (P2P Route Discovery) the DAG root may need to
 * compute source routes through the DODAG.  This module stores
 * discovered routes (from RREQ/RREP) as a linked-list of
 * `aodv_rpl_ns_node_t` entries, each carrying an 8-byte IID,
 * parent pointer, hop count, and route lifetime.
 *
 * Based on ContikiRPL's `rpl-ns.h`.
 *
 * @see RFC 9854 Section 6 — Route Discovery
 * @see aodv-rpl-ns.c
 *
 * @author AODV-RPL Project
 * @date   2026-02-17
 */

#ifndef AODV_RPL_NS_H
#define AODV_RPL_NS_H

#include "net/aodv-rpl/aodv-rpl-conf.h"
#include "net/ip/uip.h"

/*---------------------------------------------------------------------------*/
/* Maximum number of stored nodes/routes for source routing */
#ifdef AODV_RPL_NS_CONF_LINK_NUM
#define AODV_RPL_NS_LINK_NUM AODV_RPL_NS_CONF_LINK_NUM
#else
#define AODV_RPL_NS_LINK_NUM 32
#endif

/*---------------------------------------------------------------------------*/
/* Forward declarations (full definitions in aodv-rpl.h) */
struct aodv_rpl_dag;
typedef struct aodv_rpl_dag aodv_rpl_dag_t;

/*---------------------------------------------------------------------------*/
/**
 * Node structure for source routing in AODV-RPL.
 * Stores discovered routes from P2P RREQ/RREP exchanges.
 */
typedef struct aodv_rpl_ns_node {
  struct aodv_rpl_ns_node *next;
  uint32_t lifetime;           /* Route lifetime in seconds */
  aodv_rpl_dag_t *dag;         /* Associated DAG */
  /* Store only IPv6 link identifier (IID) - nodes share DAG prefix */
  unsigned char link_identifier[8];
  struct aodv_rpl_ns_node *parent; /* Next hop towards root/originator */
  
  /* AODV-RPL P2P specific fields */
  uint8_t hop_count;           /* Hop count to this node */
  uint8_t flags;               /* Node flags */
#define AODV_RPL_NS_NODE_FLAG_REACHABLE   0x01
#define AODV_RPL_NS_NODE_FLAG_P2P_ROUTE   0x02  /* Part of P2P route */
} aodv_rpl_ns_node_t;

/*---------------------------------------------------------------------------*/
/** @name Node Storage API
 *
 *  Functions marked **User API** are safe to call from application code.
 *  Functions marked **Internal API** are called by other AODV-RPL modules.
 *  @{ */

/**
 * @brief Initialize the node storage module.
 *
 * @note **Internal API** — called once by aodv_rpl_init().
 */
void aodv_rpl_ns_init(void);

/**
 * @brief Get the number of stored nodes.
 * @return Number of nodes in storage.
 *
 * @note **User API** — safe to call for diagnostics.
 */
int aodv_rpl_ns_num_nodes(void);

/**
 * @brief Iterator: get the first node in the list.
 * @return Pointer to the head node, or NULL if empty.
 *
 * @note **User API** — call for route table enumeration / debugging.
 */
aodv_rpl_ns_node_t *aodv_rpl_ns_node_head(void);

/**
 * @brief Iterator: get the next node in the list.
 * @param item Current node.
 * @return Pointer to the next node, or NULL if at end.
 *
 * @note **User API** — call for route table enumeration / debugging.
 */
aodv_rpl_ns_node_t *aodv_rpl_ns_node_next(aodv_rpl_ns_node_t *item);

/**
 * @brief Find a node by its IPv6 address.
 * @param dag  The DAG context.
 * @param addr The IPv6 address to look up (IID extracted internally).
 * @return Pointer to the node, or NULL if not found.
 *
 * @note **User API** — called by application code (e.g. example-contikimac-
 *       aodv-rpl.c) to check if a destination is known.
 * @note Also called internally by aodv_rpl_ns_is_node_reachable(),
 *       aodv_rpl_ns_update_node().
 */
aodv_rpl_ns_node_t *aodv_rpl_ns_get_node(const aodv_rpl_dag_t *dag,
                                          const uip_ipaddr_t *addr);

/**
 * @brief Check if a node is reachable (path to root/originator exists).
 * @param dag  The DAG context.
 * @param addr The IPv6 address to check.
 * @return Non-zero if reachable, 0 otherwise.
 *
 * @note **User API** — called by application code to verify a P2P
 *       route before sending data.
 * @note Internally delegates to aodv_rpl_ns_get_node() and checks
 *       the AODV_RPL_NS_NODE_FLAG_REACHABLE flag.
 */
int aodv_rpl_ns_is_node_reachable(const aodv_rpl_dag_t *dag,
                                   const uip_ipaddr_t *addr);

/**
 * @brief Add or update a node in storage.
 * @param dag      The DAG context.
 * @param child    The child node's IPv6 address.
 * @param parent   The parent node's IPv6 address (next hop).
 * @param lifetime Route lifetime in seconds.
 * @return Pointer to the node, or NULL on failure.
 *
 * @note **Internal API** — called by aodv_rpl_ns_add_p2p_route()
 *       and DIO processing in aodv-rpl-icmp6.c.
 */
aodv_rpl_ns_node_t *aodv_rpl_ns_update_node(aodv_rpl_dag_t *dag,
                                             const uip_ipaddr_t *child,
                                             const uip_ipaddr_t *parent,
                                             uint32_t lifetime);

/**
 * @brief Expire a parent relationship for a node.
 * @param dag    The DAG context.
 * @param child  The child node's address.
 * @param parent The parent node's address to expire.
 *
 * @note **Internal API** — called by neighbor failure handling.
 */
void aodv_rpl_ns_expire_parent(aodv_rpl_dag_t *dag,
                                const uip_ipaddr_t *child,
                                const uip_ipaddr_t *parent);

/**
 * @brief Get the full global IPv6 address for a node.
 * @param addr [out] Output buffer for the address.
 * @param node The node to get the address from.
 *
 * @note **Internal API** — called by SRH construction in
 *       aodv-rpl-ext-header.c.
 */
void aodv_rpl_ns_get_node_global_addr(uip_ipaddr_t *addr,
                                       aodv_rpl_ns_node_t *node);

/**
 * @brief Periodic maintenance (decrement lifetimes, remove expired nodes).
 *
 * @note **Internal API** — called by handle_periodic_timer()
 *       in aodv-rpl-timers.c.
 */
void aodv_rpl_ns_periodic(void);

/** @} */

/*---------------------------------------------------------------------------*/
/** @name AODV-RPL P2P-Specific Functions
 *  @{ */

/**
 * @brief Store a P2P route discovered via RREQ/RREP.
 * @param dag       The DAG context.
 * @param target    Target node's address.
 * @param next_hop  Next hop towards target.
 * @param hop_count Hop count to target.
 * @param lifetime  Route lifetime in seconds.
 * @return Pointer to the node, or NULL on failure.
 *
 * @note **Internal API** — called by RREP processing in
 *       aodv-rpl-icmp6.c when a P2P route is established.
 * @see RFC 9854 §6.4 — route installation.
 */
aodv_rpl_ns_node_t *aodv_rpl_ns_add_p2p_route(aodv_rpl_dag_t *dag,
                                               const uip_ipaddr_t *target,
                                               const uip_ipaddr_t *next_hop,
                                               uint8_t hop_count,
                                               uint32_t lifetime);

/**
 * @brief Look up a P2P route to a destination.
 * @param dag      The DAG context.
 * @param dest     Destination address.
 * @param next_hop [out] Buffer to receive the next-hop address.
 * @return Non-zero if route found, 0 otherwise.
 *
 * @note **Internal API** — called by SRH construction in
 *       aodv-rpl-ext-header.c.
 */
int aodv_rpl_ns_lookup_p2p_route(const aodv_rpl_dag_t *dag,
                                  const uip_ipaddr_t *dest,
                                  uip_ipaddr_t *next_hop);

/**
 * @brief Remove a P2P route.
 * @param dag    The DAG context.
 * @param target Target node's address.
 *
 * @note **Internal API** — called by route management when
 *       a P2P route expires or is invalidated.
 */
void aodv_rpl_ns_remove_p2p_route(aodv_rpl_dag_t *dag,
                                   const uip_ipaddr_t *target);

/**
 * @brief Get hop count to a destination.
 * @param dag  The DAG context.
 * @param dest Destination address.
 * @return Hop count, or 0xFF if not reachable.
 *
 * @note **User API** — safe to call for diagnostics/monitoring.
 */
uint8_t aodv_rpl_ns_get_hop_count(const aodv_rpl_dag_t *dag,
                                   const uip_ipaddr_t *dest);

/** @} */

#endif /* AODV_RPL_NS_H */
