/**
 * @file aodv-rpl-route.c
 * @brief Routing table management for AODV-RPL (RFC 9854).
 *
 * Manages two types of routes used by AODV-RPL:
 *
 * 1. **DAG routes**: Traditional RPL routes stored in uip-ds6-route,
 *    used for parent-based forwarding toward the DODAG root.
 * 2. **P2P routes**: Peer-to-peer routes discovered via RREQ/RREP,
 *    stored in a dedicated memory pool (aodv_rpl_p2p_route_t).
 *
 * Key operations:
 * - Route lookup with P2P-first priority (MOP=4 preference)
 * - Route installation from RREP processing (with lifetime/seqno)
 * - Route purging on timer expiry
 * - Neighbor callback integration for link failure detection
 * - Forwarding decision helpers
 *
 * @see RFC 9854 Section 9 — Route Maintenance
 * @see RFC 6550 Section 9 — Routing Table management
 *
 * @author AODV-RPL Project
 * @date   2026-02-17
 */

#include "net/ip/uip.h"
#include "net/ip/tcpip.h"
#include "net/ipv6/uip-ds6.h"
#include "net/ipv6/uip-ds6-route.h"
#include "net/aodv-rpl/aodv-rpl-private.h"
#include "net/aodv-rpl/aodv-rpl-route.h"
#include "net/aodv-rpl/aodv-rpl-ns.h"
#include "lib/list.h"
#include "lib/memb.h"

#define DEBUG DEBUG_NONE
#include "net/ip/uip-debug.h"

#include <string.h>

/*---------------------------------------------------------------------------*/
/* P2P Route Table */
LIST(p2p_route_list);
MEMB(p2p_route_memb, aodv_rpl_p2p_route_t, AODV_RPL_MAX_P2P_ROUTES);
static int p2p_route_count = 0;

/*---------------------------------------------------------------------------*/
/**
 * @brief Initialize the P2P route table.
 *
 * Sets up the memory block and linked list for P2P routes.
 * Called once during aodv_rpl_init().
 *
 * ### Call Graph
 * - Called by: aodv_rpl_init() in aodv-rpl.c
 * - Calls:    memb_init(), list_init()
 */
void
aodv_rpl_route_init(void)
{
  memb_init(&p2p_route_memb);
  list_init(p2p_route_list);
  p2p_route_count = 0;
  PRINTF("AODV-RPL Route: Initialized\n");
}
/*---------------------------------------------------------------------------*/
/* Route Lookup Functions                                                    */
/*---------------------------------------------------------------------------*/
/**
 * @brief Look up a DAG route to a destination address.
 * @param[in] dest  Destination IPv6 address to look up.
 * @return Pointer to the uip-ds6 route entry, or NULL if not found.
 *
 * Thin wrapper around uip_ds6_route_lookup(). Only searches the DAG
 * routing table, not P2P routes.
 *
 * ### Call Graph
 * - Called by: aodv_rpl_route_get_nexthop(), aodv_rpl_route_refresh(),
 *             aodv_rpl_needs_route_discovery()
 * - Calls:    uip_ds6_route_lookup()
 */
uip_ds6_route_t *
aodv_rpl_route_lookup(const uip_ipaddr_t *dest)
{
  return uip_ds6_route_lookup((uip_ipaddr_t *)dest);
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Look up a P2P (point-to-point) route to a destination.
 * @param[in] dest  Destination IPv6 address to look up.
 * @return Pointer to the P2P route entry, or NULL if not found.
 *
 * Scans the P2P route list for a valid route matching @p dest.
 * Only returns routes with AODV_RPL_ROUTE_FLAG_VALID set.
 *
 * ### Call Graph
 * - Called by: aodv_rpl_route_get_nexthop(), aodv_rpl_p2p_route_add(),
 *             aodv_rpl_p2p_route_remove(), aodv_rpl_route_invalidate(),
 *             aodv_rpl_route_refresh(), aodv_rpl_route_update_seqno(),
 *             aodv_rpl_needs_route_discovery()
 * - Calls:    list_head(), list_item_next(), uip_ipaddr_cmp()
 */
aodv_rpl_p2p_route_t *
aodv_rpl_p2p_route_lookup(const uip_ipaddr_t *dest)
{
  aodv_rpl_p2p_route_t *route;
  
  for(route = list_head(p2p_route_list); route != NULL;
      route = list_item_next(route)) {
    if(uip_ipaddr_cmp(&route->dest, dest) &&
       (route->flags & AODV_RPL_ROUTE_FLAG_VALID)) {
      return route;
    }
  }
  return NULL;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Resolve the next-hop address for a given destination.
 * @param[in]  dest      Destination IPv6 address.
 * @param[out] next_hop  Buffer to receive the resolved next-hop address.
 * @return 1 if a next hop was found, 0 otherwise.
 *
 * Lookup order (RFC 9854 Section 7: P2P routes take priority):
 * 1. P2P route table (MOP=4 specific routes)
 * 2. DAG route table (uip-ds6 routes)
 * 3. Default route (towards DAG root)
 *
 * ### Call Graph
 * - Called by: aodv_rpl_should_forward(), application layer
 * - Calls:    aodv_rpl_p2p_route_lookup(), aodv_rpl_route_lookup(),
 *             uip_ds6_route_nexthop()
 */
int
aodv_rpl_route_get_nexthop(const uip_ipaddr_t *dest, uip_ipaddr_t *next_hop)
{
  aodv_rpl_p2p_route_t *p2p_route;
  uip_ds6_route_t *dag_route;
  uip_ipaddr_t *nh;
  
  /* First, check P2P routes (preferred for MOP=4) */
  p2p_route = aodv_rpl_p2p_route_lookup(dest);
  if(p2p_route != NULL) {
    uip_ipaddr_copy(next_hop, &p2p_route->next_hop);
    return 1;
  }
  
  /* Check DAG routes */
  dag_route = aodv_rpl_route_lookup(dest);
  if(dag_route != NULL) {
    nh = uip_ds6_route_nexthop(dag_route);
    if(nh != NULL) {
      uip_ipaddr_copy(next_hop, nh);
      return 1;
    }
  }
  
  /* Check if destination is via default route (towards root) */
  if(aodv_rpl_default_instance != NULL &&
     aodv_rpl_default_instance->def_route != NULL) {
    uip_ipaddr_copy(next_hop, &aodv_rpl_default_instance->def_route->ipaddr);
    return 1;
  }
  
  return 0;
}
/*---------------------------------------------------------------------------*/
/* Route Management Functions                                                */
/*---------------------------------------------------------------------------*/
/**
 * @brief Add a DAG route (standard RPL route via uip-ds6).
 * @param[in] dag         Associated DAG.
 * @param[in] prefix      Route prefix.
 * @param[in] prefix_len  Prefix length in bits.
 * @param[in] next_hop    Next-hop address.
 * @return Pointer to the new route entry, or NULL if table is full.
 *
 * Sets the route's state.dag and default lifetime from the instance
 * configuration.
 *
 * ### Call Graph
 * - Called by: dio_input() in aodv-rpl-icmp6.c (on RREP reception),
 *             aodv_rpl_dag_root_init_dag_immediately()
 * - Calls:    uip_ds6_route_add()
 */
uip_ds6_route_t *
aodv_rpl_route_add(aodv_rpl_dag_t *dag, const uip_ipaddr_t *prefix,
                    int prefix_len, const uip_ipaddr_t *next_hop)
{
  uip_ds6_route_t *route;
  
  route = uip_ds6_route_add((uip_ipaddr_t *)prefix, prefix_len,
                            (uip_ipaddr_t *)next_hop);
  if(route == NULL) {
    PRINTF("AODV-RPL Route: No space for route entry\n");
    return NULL;
  }
  
  /* Set DAG-specific state */
  route->state.dag = (struct rpl_dag *)dag;
  route->state.lifetime = AODV_RPL_LIFETIME(dag->instance, 
                                             dag->instance->default_lifetime);
  RPL_ROUTE_CLEAR_NOPATH_RECEIVED(route);
  
  PRINTF("AODV-RPL Route: Added route to ");
  PRINT6ADDR(prefix);
  PRINTF("/%d via ", prefix_len);
  PRINT6ADDR(next_hop);
  PRINTF("\n");
  
  return route;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Add or update a P2P route discovered via RREQ/RREP.
 * @param[in] dest        Destination IPv6 address.
 * @param[in] next_hop    Next-hop address towards destination.
 * @param[in] originator  Originator (OrigNode) of the route discovery.
 * @param[in] hop_count   Hop count to destination.
 * @param[in] seqno       AODV sequence number (RREP seqno).
 * @param[in] lifetime    Route lifetime in seconds.
 * @param[in] dag         Associated DAG.
 * @return Pointer to the route entry (new or updated), or NULL if full.
 *
 * If a route to @p dest already exists, it is updated only if the new
 * information is fresher per AODV rules:
 * - Newer sequence number, OR
 * - Same sequence number with fewer hops.
 *
 * @note This is the core P2P route installation function for RFC 9854.
 * @see RFC 9854 Section 6.4 — TargNode sends RREP
 *
 * ### Call Graph
 * - Called by: dio_input() in aodv-rpl-icmp6.c (upon processing RREP)
 * - Calls:    aodv_rpl_p2p_route_lookup(), memb_alloc(), list_add()
 */
aodv_rpl_p2p_route_t *
aodv_rpl_p2p_route_add(const uip_ipaddr_t *dest,
                        const uip_ipaddr_t *next_hop,
                        const uip_ipaddr_t *originator,
                        uint8_t hop_count,
                        uint16_t seqno,
                        uint32_t lifetime,
                        aodv_rpl_dag_t *dag)
{
  aodv_rpl_p2p_route_t *route;
  aodv_rpl_p2p_route_t *existing;
  
  /* Check if route already exists */
  existing = aodv_rpl_p2p_route_lookup(dest);
  
  if(existing != NULL) {
    /* Update existing route if new info is better */
    /* AODV comparison: newer sequence number or same seqno with fewer hops */
    if(seqno > existing->seqno ||
       (seqno == existing->seqno && hop_count < existing->hop_count)) {
      uip_ipaddr_copy(&existing->next_hop, next_hop);
      if(originator != NULL) {
        uip_ipaddr_copy(&existing->originator, originator);
      }
      existing->hop_count = hop_count;
      existing->seqno = seqno;
      existing->lifetime = lifetime;
      existing->dag = dag;
      existing->flags |= AODV_RPL_ROUTE_FLAG_VALID;
      
      PRINTF("AODV-RPL Route: Updated P2P route to ");
      PRINT6ADDR(dest);
      PRINTF(" via ");
      PRINT6ADDR(next_hop);
      PRINTF(" hops=%u seqno=%u\n", hop_count, seqno);
      
      return existing;
    } else {
      /* Existing route is better, don't update */
      return existing;
    }
  }
  
  /* Allocate new route */
  route = memb_alloc(&p2p_route_memb);
  if(route == NULL) {
    PRINTF("AODV-RPL Route: No space for P2P route\n");
    return NULL;
  }
  
  /* Initialize route */
  uip_ipaddr_copy(&route->dest, dest);
  uip_ipaddr_copy(&route->next_hop, next_hop);
  if(originator != NULL) {
    uip_ipaddr_copy(&route->originator, originator);
  } else {
    memset(&route->originator, 0, sizeof(uip_ipaddr_t));
  }
  route->hop_count = hop_count;
  route->seqno = seqno;
  route->lifetime = lifetime;
  route->dag = dag;
  route->flags = AODV_RPL_ROUTE_FLAG_VALID | AODV_RPL_ROUTE_FLAG_P2P;
  
  list_add(p2p_route_list, route);
  p2p_route_count++;
  
  PRINTF("AODV-RPL Route: Added P2P route to ");
  PRINT6ADDR(dest);
  PRINTF(" via ");
  PRINT6ADDR(next_hop);
  PRINTF(" hops=%u seqno=%u\n", hop_count, seqno);
  
  return route;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Remove all routes (DAG + P2P) associated with a specific DAG.
 * @param[in] dag  The DAG whose routes should be removed.
 *
 * Called when a DAG is freed or during global repair.
 *
 * ### Call Graph
 * - Called by: aodv_rpl_free_instance() in aodv-rpl.c
 * - Calls:    uip_ds6_route_rm(), list_remove(), memb_free()
 */
void
aodv_rpl_remove_routes(aodv_rpl_dag_t *dag)
{
  uip_ds6_route_t *route;
  aodv_rpl_p2p_route_t *p2p_route;
  aodv_rpl_p2p_route_t *next;
  
  /* Remove DAG routes */
  route = uip_ds6_route_head();
  while(route != NULL) {
    if(route->state.dag == (struct rpl_dag *)dag) {
      uip_ds6_route_rm(route);
      route = uip_ds6_route_head();
    } else {
      route = uip_ds6_route_next(route);
    }
  }
  
  /* Remove P2P routes associated with this DAG */
  p2p_route = list_head(p2p_route_list);
  while(p2p_route != NULL) {
    next = list_item_next(p2p_route);
    if(p2p_route->dag == dag) {
      list_remove(p2p_route_list, p2p_route);
      memb_free(&p2p_route_memb, p2p_route);
      p2p_route_count--;
    }
    p2p_route = next;
  }
  
  PRINTF("AODV-RPL Route: Removed routes for DAG\n");
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Invalidate all routes that use a specific next-hop.
 * @param[in] next_hop  Next-hop address to match.
 * @param[in] dag       DAG scope for matching.
 *
 * Sets lifetime to 0 for DAG routes and clears VALID flag for P2P
 * routes.  Used when a neighbor becomes unreachable.
 *
 * ### Call Graph
 * - Called by: aodv_rpl_ipv6_neighbor_callback()
 * - Calls:    uip_ds6_route_nexthop(), uip_ipaddr_cmp()
 */
void
aodv_rpl_remove_routes_by_nexthop(const uip_ipaddr_t *next_hop,
                                   aodv_rpl_dag_t *dag)
{
  uip_ds6_route_t *route;
  aodv_rpl_p2p_route_t *p2p_route;
  aodv_rpl_p2p_route_t *next;
  
  /* Mark DAG routes for removal */
  route = uip_ds6_route_head();
  while(route != NULL) {
    if(uip_ipaddr_cmp(uip_ds6_route_nexthop(route), next_hop) &&
       route->state.dag == (struct rpl_dag *)dag) {
      route->state.lifetime = 0;
    }
    route = uip_ds6_route_next(route);
  }
  
  /* Remove P2P routes via this next hop */
  p2p_route = list_head(p2p_route_list);
  while(p2p_route != NULL) {
    next = list_item_next(p2p_route);
    if(uip_ipaddr_cmp(&p2p_route->next_hop, next_hop) &&
       p2p_route->dag == dag) {
      p2p_route->flags &= ~AODV_RPL_ROUTE_FLAG_VALID;
      p2p_route->lifetime = 0;
    }
    p2p_route = next;
  }
  
  PRINTF("AODV-RPL Route: Invalidated routes via ");
  PRINT6ADDR(next_hop);
  PRINTF("\n");
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Remove a single P2P route by destination address.
 * @param[in] dest  Destination IPv6 address of the route to remove.
 *
 * Looks up the route, removes it from the list, and frees memory.
 * No-op if the route does not exist.
 */
void
aodv_rpl_p2p_route_remove(const uip_ipaddr_t *dest)
{
  aodv_rpl_p2p_route_t *route;
  
  route = aodv_rpl_p2p_route_lookup(dest);
  if(route != NULL) {
    PRINTF("AODV-RPL Route: Removing P2P route to ");
    PRINT6ADDR(dest);
    PRINTF("\n");
    
    list_remove(p2p_route_list, route);
    memb_free(&p2p_route_memb, route);
    p2p_route_count--;
  }
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Invalidate a P2P route (mark as stale, start delete period).
 * @param[in] dest  Destination IPv6 address.
 *
 * The route is not immediately deleted — its VALID flag is cleared
 * and lifetime set to AODV_RPL_DELETE_PERIOD, after which
 * aodv_rpl_purge_routes() will garbage-collect it.
 *
 * @see RFC 9854 Section 9 — Route Maintenance
 */
void
aodv_rpl_route_invalidate(const uip_ipaddr_t *dest)
{
  aodv_rpl_p2p_route_t *route;
  
  route = aodv_rpl_p2p_route_lookup(dest);
  if(route != NULL) {
    route->flags &= ~AODV_RPL_ROUTE_FLAG_VALID;
    route->lifetime = AODV_RPL_DELETE_PERIOD;
    PRINTF("AODV-RPL Route: Invalidated route to ");
    PRINT6ADDR(dest);
    PRINTF("\n");
  }
}
/*---------------------------------------------------------------------------*/
/* Route Maintenance                                                         */
/*---------------------------------------------------------------------------*/
/**
 * @brief Periodic route maintenance — decrement lifetimes and purge expired.
 *
 * Scans both DAG and P2P route tables:
 * - Decrements route lifetimes (unless infinite).
 * - Removes entries with lifetime == 0.
 * - For DAG routes, sends a No-Path DAO if the node is not root
 *   and MOP != 4 (AODV-RPL uses RREQ/RREP, not DAO).
 *
 * @note Processes one expired DAG route per call to avoid CPU spikes.
 *
 * ### Call Graph
 * - Called by: handle_periodic_timer() in aodv-rpl-timers.c
 * - Calls:    uip_ds6_route_rm(), aodv_rpl_dao_output_target(),
 *             list_remove(), memb_free()
 */
void
aodv_rpl_purge_routes(void)
{
  uip_ds6_route_t *route;
  uip_ipaddr_t prefix;
  aodv_rpl_dag_t *dag;
  aodv_rpl_p2p_route_t *p2p_route;
  aodv_rpl_p2p_route_t *next;
  
  /* Purge DAG routes - decrement lifetime */
  route = uip_ds6_route_head();
  while(route != NULL) {
    if(route->state.lifetime >= 1 &&
       route->state.lifetime != AODV_RPL_ROUTE_INFINITE_LIFETIME) {
      route->state.lifetime--;
    }
    route = uip_ds6_route_next(route);
  }
  
  /* Remove expired DAG routes */
  route = uip_ds6_route_head();
  while(route != NULL) {
    if(route->state.lifetime < 1) {
      uip_ipaddr_copy(&prefix, &route->ipaddr);
      uip_ds6_route_rm(route);
      route = uip_ds6_route_head();
      
      PRINTF("AODV-RPL Route: Expired route to ");
      PRINT6ADDR(&prefix);
      PRINTF("\n");
      
      /*
       * Send No-Path DAO if not root and not using MOP=4 (AODV-RPL).
       * RFC 9854 MOP=4 uses RREQ/RREP, not DAO for route signaling.
       */
      dag = (aodv_rpl_dag_t *)aodv_rpl_default_instance->current_dag;
      if(dag != NULL && dag->rank != AODV_RPL_ROOT_RANK(aodv_rpl_default_instance) &&
         aodv_rpl_default_instance->mop != AODV_RPL_MOP_P2P_ROUTE_DISCOVERY) {
        aodv_rpl_dao_output_target(dag->preferred_parent, &prefix, 0);
        return; /* Handle one at a time */
      }
    } else {
      route = uip_ds6_route_next(route);
    }
  }
  
  /* Purge P2P routes - decrement lifetime */
  p2p_route = list_head(p2p_route_list);
  while(p2p_route != NULL) {
    next = list_item_next(p2p_route);
    
    if(p2p_route->lifetime != AODV_RPL_ROUTE_INFINITE_LIFETIME &&
       p2p_route->lifetime > 0) {
      p2p_route->lifetime--;
    }
    
    /* Remove expired P2P routes */
    if(p2p_route->lifetime == 0) {
      PRINTF("AODV-RPL Route: Expired P2P route to ");
      PRINT6ADDR(&p2p_route->dest);
      PRINTF("\n");
      
      list_remove(p2p_route_list, p2p_route);
      memb_free(&p2p_route_memb, p2p_route);
      p2p_route_count--;
    }
    
    p2p_route = next;
  }
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Refresh (extend) the lifetime of a route.
 * @param[in] dest      Destination IPv6 address.
 * @param[in] lifetime  New lifetime value in seconds.
 * @return 1 if a route was refreshed, 0 if not found.
 *
 * Checks P2P routes first, then DAG routes.
 * Also re-sets the VALID flag on P2P routes.
 */
int
aodv_rpl_route_refresh(const uip_ipaddr_t *dest, uint32_t lifetime)
{
  aodv_rpl_p2p_route_t *p2p_route;
  uip_ds6_route_t *dag_route;
  
  p2p_route = aodv_rpl_p2p_route_lookup(dest);
  if(p2p_route != NULL) {
    p2p_route->lifetime = lifetime;
    p2p_route->flags |= AODV_RPL_ROUTE_FLAG_VALID;
    return 1;
  }
  
  dag_route = aodv_rpl_route_lookup(dest);
  if(dag_route != NULL) {
    dag_route->state.lifetime = lifetime;
    return 1;
  }
  
  return 0;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Update the sequence number of a P2P route.
 * @param[in] dest    Destination IPv6 address.
 * @param[in] seqno   New sequence number (only applied if > current).
 * @return 1 if updated, 0 if route not found or seqno not newer.
 */
int
aodv_rpl_route_update_seqno(const uip_ipaddr_t *dest, uint16_t seqno)
{
  aodv_rpl_p2p_route_t *route;
  
  route = aodv_rpl_p2p_route_lookup(dest);
  if(route != NULL && seqno > route->seqno) {
    route->seqno = seqno;
    return 1;
  }
  return 0;
}
/*---------------------------------------------------------------------------*/
/* Route Statistics and Iteration                                            */
/*---------------------------------------------------------------------------*/
/**
 * @brief Get the number of P2P routes currently stored.
 * @return Count of P2P route entries.
 */
int
aodv_rpl_p2p_route_num(void)
{
  return p2p_route_count;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Get the first P2P route in the list.
 * @return Pointer to the head route, or NULL if empty.
 */
aodv_rpl_p2p_route_t *
aodv_rpl_p2p_route_head(void)
{
  return list_head(p2p_route_list);
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Get the next P2P route after a given entry.
 * @param[in] route  Current route entry.
 * @return Pointer to the next route, or NULL if at end.
 */
aodv_rpl_p2p_route_t *
aodv_rpl_p2p_route_next(aodv_rpl_p2p_route_t *route)
{
  return list_item_next(route);
}
/*---------------------------------------------------------------------------*/
/* Callback Functions                                                        */
/*---------------------------------------------------------------------------*/
/**
 * @brief Link-layer neighbor callback — triggered on MAC TX events.
 * @param[in] addr    Link-layer address of the neighbor.
 * @param[in] status  MAC TX status (MAC_TX_OK, MAC_TX_NOACK, etc.).
 * @param[in] numtx   Number of transmission attempts.
 *
 * Converts the link-layer address to an IPv6 link-local address and
 * marks the UPDATED flag on all parents matching that address so that
 * rank recalculation is triggered.
 *
 * ### Call Graph
 * - Called by: Contiki nbr-table link callback mechanism
 * - Calls:    aodv_rpl_find_parent_any_dag()
 */
void
aodv_rpl_link_neighbor_callback(const linkaddr_t *addr, int status, int numtx)
{
  uip_ipaddr_t ipaddr;
  aodv_rpl_parent_t *parent;
  aodv_rpl_instance_t *instance;
  aodv_rpl_instance_t *end;
  
  /* Convert link address to IPv6 link-local */
  uip_ip6addr(&ipaddr, 0xfe80, 0, 0, 0, 0, 0, 0, 0);
  uip_ds6_set_addr_iid(&ipaddr, (uip_lladdr_t *)addr);
  
  /* Trigger rank recalculation for affected parents */
  for(instance = &aodv_rpl_instance_table[0],
      end = instance + AODV_RPL_MAX_INSTANCES;
      instance < end; ++instance) {
    if(instance->used == 1) {
      parent = aodv_rpl_find_parent_any_dag(instance, &ipaddr);
      if(parent != NULL) {
        PRINTF("AODV-RPL Route: Link callback triggering update\n");
        parent->flags |= AODV_RPL_PARENT_FLAG_UPDATED;
      }
    }
  }
}
/*---------------------------------------------------------------------------*/
/**
 * @brief IPv6 neighbor state-change callback.
 * @param[in] nbr  The neighbor whose state changed.
 *
 * When a neighbor becomes unreachable:
 * 1. Marks all parents matching that neighbor with INFINITE_RANK.
 * 2. Invalidates P2P routes using that neighbor as next hop.
 * 3. Triggers route rediscovery (RREQ) for invalidated P2P routes.
 *
 * @see RFC 9854 Section 9 — Route Maintenance
 *
 * ### Call Graph
 * - Called by: Contiki uip-ds6-nbr neighbor callback
 * - Calls:    aodv_rpl_find_parent_any_dag(), aodv_rpl_discover_route()
 */
void
aodv_rpl_ipv6_neighbor_callback(uip_ds6_nbr_t *nbr)
{
  aodv_rpl_parent_t *parent;
  aodv_rpl_instance_t *instance;
  aodv_rpl_instance_t *end;
  
  PRINTF("AODV-RPL Route: Neighbor state changed for ");
  PRINT6ADDR(&nbr->ipaddr);
  PRINTF(", state=%u\n", nbr->state);
  
  /* Mark affected parents with infinite rank */
  for(instance = &aodv_rpl_instance_table[0],
      end = instance + AODV_RPL_MAX_INSTANCES;
      instance < end; ++instance) {
    if(instance->used == 1) {
      parent = aodv_rpl_find_parent_any_dag(instance, &nbr->ipaddr);
      if(parent != NULL) {
        parent->rank = 0xFFFF; /* INFINITE_RANK */
        parent->flags |= AODV_RPL_PARENT_FLAG_UPDATED;
        PRINTF("AODV-RPL Route: Parent marked unreachable\n");
      }
    }
  }
  
  /*
   * RFC 9854 Section 9: Route Maintenance
   *
   * When a neighbor becomes unreachable, invalidate P2P routes
   * that use it as next hop and trigger route rediscovery.
   */
  {
    aodv_rpl_p2p_route_t *p2p_route;
    for(p2p_route = list_head(p2p_route_list); p2p_route != NULL;
        p2p_route = list_item_next(p2p_route)) {
      if(uip_ipaddr_cmp(&p2p_route->next_hop, &nbr->ipaddr)) {
        if(p2p_route->flags & AODV_RPL_ROUTE_FLAG_VALID) {
          p2p_route->flags &= ~AODV_RPL_ROUTE_FLAG_VALID;
          PRINTF("AODV-RPL Route: P2P route to ");
          PRINT6ADDR(&p2p_route->dest);
          PRINTF(" invalidated (neighbor unreachable)\n");

          /*
           * Trigger route rediscovery for the invalidated P2P route.
           * This re-initiates the RREQ process to find an alternative path.
           */
          PRINTF("AODV-RPL Route: Triggering rediscovery for ");
          PRINT6ADDR(&p2p_route->dest);
          PRINTF("\n");
          aodv_rpl_discover_route(&p2p_route->dest);
        }
      }
    }
  }
}
/*---------------------------------------------------------------------------*/
/* Forwarding Decision                                                       */
/*---------------------------------------------------------------------------*/
/**
 * @brief Decide whether this node should forward a packet to @p dest.
 * @param[in] dest  Destination IPv6 address.
 * @return 1 if a route exists (forward), 0 otherwise (drop).
 *
 * Link-local and multicast destinations are never forwarded.
 */
int
aodv_rpl_should_forward(const uip_ipaddr_t *dest)
{
  uip_ipaddr_t next_hop;
  
  /* Don't forward link-local or multicast */
  if(uip_is_addr_linklocal(dest) || uip_is_addr_mcast(dest)) {
    return 0;
  }
  
  /* Check if we have a route */
  return aodv_rpl_route_get_nexthop(dest, &next_hop);
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Check whether a new P2P route discovery is needed for @p dest.
 * @param[in] dest  Destination IPv6 address.
 * @return 1 if no route exists and discovery is needed, 0 otherwise.
 *
 * Returns 0 (no discovery needed) if any of the following holds:
 * - A valid P2P route exists.
 * - A DAG route exists.
 * - The destination is within the local DODAG (usable via default route).
 */
int
aodv_rpl_needs_route_discovery(const uip_ipaddr_t *dest)
{
  /* Check if we already have a valid route */
  if(aodv_rpl_p2p_route_lookup(dest) != NULL) {
    return 0;
  }
  
  if(aodv_rpl_route_lookup(dest) != NULL) {
    return 0;
  }
  
  /* Check if destination is in our DAG (can use default route) */
  if(aodv_rpl_get_dag(dest) != NULL) {
    return 0;
  }
  
  /* No route - discovery needed */
  return 1;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Remove all P2P routes associated with a specific DAG.
 * @param dag  The DAG whose P2P routes should be removed.
 *
 * Called when a DAG is freed (aodv_rpl_free_dag()).
 */
void
aodv_rpl_p2p_route_remove_by_dag(struct aodv_rpl_dag *dag)
{
  aodv_rpl_p2p_route_t *route;
  aodv_rpl_p2p_route_t *next;

  route = list_head(p2p_route_list);
  while(route != NULL) {
    next = list_item_next(route);
    if(route->dag == dag) {
      list_remove(p2p_route_list, route);
      memb_free(&p2p_route_memb, route);
      p2p_route_count--;
    }
    route = next;
  }
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Purge expired P2P routes (lifetime == 0 and no VALID flag).
 *
 * Called periodically by handle_periodic_timer() in aodv-rpl-timers.c.
 * Only removes routes that are both expired and not flagged as valid.
 */
void
aodv_rpl_p2p_route_purge(void)
{
  aodv_rpl_p2p_route_t *route;
  aodv_rpl_p2p_route_t *next;

  route = list_head(p2p_route_list);
  while(route != NULL) {
    next = list_item_next(route);
    if(route->lifetime == 0 &&
       !(route->flags & AODV_RPL_ROUTE_FLAG_VALID)) {
      PRINTF("AODV-RPL Route: Purging stale P2P route to ");
      PRINT6ADDR(&route->dest);
      PRINTF("\n");
      list_remove(p2p_route_list, route);
      memb_free(&p2p_route_memb, route);
      p2p_route_count--;
    }
    route = next;
  }
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Look up a DAG that serves a given destination address.
 * @param addr  Destination IPv6 address.
 * @return Pointer to the DAG if found (prefix match), or NULL.
 *
 * Scans all instances and DAGs looking for a prefix match.
 * Used by aodv_rpl_needs_route_discovery() to check if a
 * destination is reachable via the default DODAG root.
 */
aodv_rpl_dag_t *
aodv_rpl_get_dag(const uip_ipaddr_t *addr)
{
  int i, j;

  for(i = 0; i < AODV_RPL_MAX_INSTANCES; i++) {
    if(aodv_rpl_instance_table[i].used) {
      for(j = 0; j < AODV_RPL_MAX_DAG_PER_INSTANCE; j++) {
        aodv_rpl_dag_t *dag = &aodv_rpl_instance_table[i].dag_table[j];
        if(dag->used && dag->joined) {
          /* Check if dest shares the DAG prefix */
          if(dag->prefix_info.length > 0 &&
             uip_ipaddr_prefixcmp(&dag->prefix_info.prefix, addr,
                                   dag->prefix_info.length)) {
            return dag;
          }
        }
      }
    }
  }
  return NULL;
}
/*---------------------------------------------------------------------------*/
