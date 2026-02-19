/**
 * @file aodv-rpl-ns.c
 * @brief Node storage for source routing in AODV-RPL (RFC 9854).
 *
 * Implements the `aodv_rpl_ns_*` API declared in aodv-rpl-ns.h.
 * Provides a MEMB/LIST-based pool of node entries, each storing
 * an 8-byte IID, parent pointer, hop count, and route lifetime.
 *
 * Used when the H-bit is 0 (source routing mode) to store
 * the topology discovered via RREQ/RREP address vectors,
 * enabling the OrigNode or root to compute source routes.
 *
 * Based on ContikiRPL's rpl-ns.c structure.
 *
 * @see RFC 9854 Section 6 — Address Vector in RREQ/RREP
 * @see RFC 6554 — Source Routing Header
 *
 * @author AODV-RPL Project
 * @date   2026-02-18
 */

#include "net/aodv-rpl/aodv-rpl-private.h"

#include "lib/list.h"
#include "lib/memb.h"

#include <string.h>

#define DEBUG DEBUG_NONE
#include "net/ip/uip-debug.h"

/*---------------------------------------------------------------------------*/
/* Node storage pool */
LIST(ns_list);
MEMB(ns_memb, aodv_rpl_ns_node_t, AODV_RPL_NS_LINK_NUM);
static int ns_count = 0;

/*---------------------------------------------------------------------------*/
/**
 * @brief Get an IID (last 8 bytes) from an IPv6 address.
 */
static void
get_iid_from_addr(const uip_ipaddr_t *addr, uint8_t *iid)
{
  memcpy(iid, &addr->u8[8], 8);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Compare two IIDs.
 * @return Non-zero if equal, 0 if different.
 */
static int
iid_cmp(const uint8_t *a, const uint8_t *b)
{
  return memcmp(a, b, 8) == 0;
}

/*---------------------------------------------------------------------------*/
/* =======================  NODE STORAGE API  ============================== */
/*---------------------------------------------------------------------------*/

/**
 * @brief Initialize the node storage module.
 */
void
aodv_rpl_ns_init(void)
{
  memb_init(&ns_memb);
  list_init(ns_list);
  ns_count = 0;
  PRINTF("AODV-RPL NS: Initialized (%u slots)\n", AODV_RPL_NS_LINK_NUM);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Get the number of stored nodes.
 */
int
aodv_rpl_ns_num_nodes(void)
{
  return ns_count;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Get the head node.
 */
aodv_rpl_ns_node_t *
aodv_rpl_ns_node_head(void)
{
  return list_head(ns_list);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Get the next node in the list.
 */
aodv_rpl_ns_node_t *
aodv_rpl_ns_node_next(aodv_rpl_ns_node_t *item)
{
  return item != NULL ? list_item_next(item) : NULL;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Find a node by IPv6 address.
 */
aodv_rpl_ns_node_t *
aodv_rpl_ns_get_node(const aodv_rpl_dag_t *dag, const uip_ipaddr_t *addr)
{
  aodv_rpl_ns_node_t *node;
  uint8_t iid[8];

  if(addr == NULL) {
    return NULL;
  }

  get_iid_from_addr(addr, iid);

  for(node = list_head(ns_list); node != NULL; node = list_item_next(node)) {
    if(iid_cmp(node->link_identifier, iid)) {
      if(dag == NULL || node->dag == dag) {
        return node;
      }
    }
  }
  return NULL;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Check if a node is reachable (has a path to root/originator).
 */
int
aodv_rpl_ns_is_node_reachable(const aodv_rpl_dag_t *dag,
                               const uip_ipaddr_t *addr)
{
  aodv_rpl_ns_node_t *node;

  node = aodv_rpl_ns_get_node(dag, addr);
  if(node == NULL) {
    return 0;
  }
  return (node->flags & AODV_RPL_NS_NODE_FLAG_REACHABLE) != 0;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Add or update a node in storage.
 */
aodv_rpl_ns_node_t *
aodv_rpl_ns_update_node(aodv_rpl_dag_t *dag,
                         const uip_ipaddr_t *child,
                         const uip_ipaddr_t *parent_addr,
                         uint32_t lifetime)
{
  aodv_rpl_ns_node_t *node;
  aodv_rpl_ns_node_t *parent_node;
  uint8_t child_iid[8];

  if(child == NULL) {
    return NULL;
  }

  get_iid_from_addr(child, child_iid);

  /* Check if node already exists */
  node = aodv_rpl_ns_get_node(dag, child);

  if(node == NULL) {
    /* Allocate new node */
    node = memb_alloc(&ns_memb);
    if(node == NULL) {
      PRINTF("AODV-RPL NS: No free slots\n");
      return NULL;
    }
    memset(node, 0, sizeof(*node));
    memcpy(node->link_identifier, child_iid, 8);
    node->dag = dag;
    list_add(ns_list, node);
    ns_count++;
  }

  /* Update node */
  node->lifetime = lifetime;
  node->flags |= AODV_RPL_NS_NODE_FLAG_REACHABLE;

  /* Set parent */
  if(parent_addr != NULL) {
    parent_node = aodv_rpl_ns_get_node(dag, parent_addr);
    node->parent = parent_node;
  }

  return node;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Expire a parent relationship.
 */
void
aodv_rpl_ns_expire_parent(aodv_rpl_dag_t *dag,
                            const uip_ipaddr_t *child,
                            const uip_ipaddr_t *parent_addr)
{
  aodv_rpl_ns_node_t *node;

  node = aodv_rpl_ns_get_node(dag, child);
  if(node == NULL) {
    return;
  }

  /* Clear the parent reference if it matches */
  if(node->parent != NULL && parent_addr != NULL) {
    uint8_t parent_iid[8];
    get_iid_from_addr(parent_addr, parent_iid);
    if(iid_cmp(node->parent->link_identifier, parent_iid)) {
      node->parent = NULL;
      node->flags &= ~AODV_RPL_NS_NODE_FLAG_REACHABLE;
    }
  }
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Get the global IPv6 address for a node.
 */
void
aodv_rpl_ns_get_node_global_addr(uip_ipaddr_t *addr,
                                  aodv_rpl_ns_node_t *node)
{
  if(addr == NULL || node == NULL || node->dag == NULL) {
    return;
  }

  /* Build address: DAG prefix + node IID */
  uip_ipaddr_copy(addr, &node->dag->dag_id);
  memcpy(&addr->u8[8], node->link_identifier, 8);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Periodic maintenance — decrement lifetimes, remove expired nodes.
 */
void
aodv_rpl_ns_periodic(void)
{
  aodv_rpl_ns_node_t *node, *next;

  for(node = list_head(ns_list); node != NULL; node = next) {
    next = list_item_next(node);

    if(node->lifetime != AODV_RPL_ROUTE_INFINITE_LIFETIME) {
      if(node->lifetime > AODV_RPL_PERIODIC_INTERVAL) {
        node->lifetime -= AODV_RPL_PERIODIC_INTERVAL;
      } else {
        /* Expired — remove */
        PRINTF("AODV-RPL NS: Expired node ");
        list_remove(ns_list, node);
        memb_free(&ns_memb, node);
        ns_count--;
      }
    }
  }
}

/*---------------------------------------------------------------------------*/
/* ==================  P2P-SPECIFIC NODE STORAGE  ========================== */
/*---------------------------------------------------------------------------*/

/**
 * @brief Store a P2P route discovered via RREQ/RREP.
 */
aodv_rpl_ns_node_t *
aodv_rpl_ns_add_p2p_route(aodv_rpl_dag_t *dag,
                            const uip_ipaddr_t *target,
                            const uip_ipaddr_t *next_hop,
                            uint8_t hop_count,
                            uint32_t lifetime)
{
  aodv_rpl_ns_node_t *node;

  node = aodv_rpl_ns_update_node(dag, target, next_hop, lifetime);
  if(node == NULL) {
    return NULL;
  }

  node->hop_count = hop_count;
  node->flags |= AODV_RPL_NS_NODE_FLAG_P2P_ROUTE;

  PRINTF("AODV-RPL NS: Added P2P route to ");
  PRINTF(" hops=%u\n", hop_count);

  return node;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Look up a P2P route.
 */
int
aodv_rpl_ns_lookup_p2p_route(const aodv_rpl_dag_t *dag,
                              const uip_ipaddr_t *dest,
                              uip_ipaddr_t *next_hop)
{
  aodv_rpl_ns_node_t *node;

  node = aodv_rpl_ns_get_node(dag, dest);
  if(node == NULL || !(node->flags & AODV_RPL_NS_NODE_FLAG_P2P_ROUTE)) {
    return 0;
  }

  if(next_hop != NULL && node->parent != NULL) {
    aodv_rpl_ns_get_node_global_addr(next_hop, node->parent);
    return 1;
  }

  return 0;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Remove a P2P route.
 */
void
aodv_rpl_ns_remove_p2p_route(aodv_rpl_dag_t *dag,
                              const uip_ipaddr_t *target)
{
  aodv_rpl_ns_node_t *node;

  node = aodv_rpl_ns_get_node(dag, target);
  if(node != NULL && (node->flags & AODV_RPL_NS_NODE_FLAG_P2P_ROUTE)) {
    list_remove(ns_list, node);
    memb_free(&ns_memb, node);
    ns_count--;
  }
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Get hop count to a destination.
 */
uint8_t
aodv_rpl_ns_get_hop_count(const aodv_rpl_dag_t *dag,
                           const uip_ipaddr_t *dest)
{
  aodv_rpl_ns_node_t *node;

  node = aodv_rpl_ns_get_node(dag, dest);
  if(node == NULL) {
    return 0xFF;
  }
  return node->hop_count;
}
