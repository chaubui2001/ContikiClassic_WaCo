/**
 * @file aodv-rpl-nbr-policy.c
 * @brief Neighbor table eviction policy for AODV-RPL (RFC 9854).
 *
 * Determines which existing neighbor entry, if any, may be evicted
 * when the neighbor table is full and a new neighbor needs to be added.
 * The policy is invoked by the nbr-table module and makes decisions
 * based on the reason the addition was requested (DIO, DAO, DIS,
 * RREQ, or RREP).
 *
 * **Slot budget** (derived from NBR_TABLE_MAX_NEIGHBORS):
 * | Role             | Budget                             |
 * |------------------|------------------------------------|
 * | Default route    | 1 (preferred parent, locked)       |
 * | Children         | MAX_CHILDREN = NBR_MAX - 2         |
 * | Candidate parents| remaining slots                    |
 *
 * Eviction priority (from most to least expendable):
 * 1. Neighbors that are neither parent nor child (unused).
 * 2. Worst-rank non-preferred parent.
 * 3. No eviction possible.
 *
 * For AODV-RPL P2P messages (RREQ/RREP), the policy is intentionally
 * more permissive to avoid blocking route discovery.
 *
 * Based on ContikiRPL's rpl-nbr-policy.c.
 *
 * @see RFC 9854 Section 8 — RREQ/RREP neighbor management
 * @see Contiki nbr-table.h — nbr_table_reason_t
 *
 * @author AODV-RPL Project
 * @date   2026-02-17
 */

#include "net/aodv-rpl/aodv-rpl-private.h"
#include "net/nbr-table.h"
#include "net/ipv6/uip-ds6-nbr.h"
#include "net/ipv6/uip-ds6-route.h"

#define DEBUG DEBUG_NONE
#include "net/ip/uip-debug.h"

/*---------------------------------------------------------------------------*/
/**
 * @name Slot budget constants
 * @{
 */
/** Maximum number of children (downward-route next-hops). */
#define MAX_CHILDREN (NBR_TABLE_MAX_NEIGHBORS - 2)
/** Convenience macro for the incoming IPv6 header. */
#define UIP_IP_BUF   ((struct uip_ip_hdr *)&uip_buf[UIP_LLH_LEN])
/** @} */

/*---------------------------------------------------------------------------*/
/** @name Module state — recomputed on every policy query via update_nbr_counts(). */
/** @{ */
static int num_parents;             /**< Count of RPL parent neighbors. */
static int num_children;            /**< Count of children (route next-hops). */
static int num_free;                /**< Free neighbor table slots. */
static linkaddr_t *worst_rank_nbr;  /**< Link-layer address of worst-rank parent. */
static aodv_rpl_rank_t worst_rank;  /**< Rank of the worst candidate. */
/** @} */

/*---------------------------------------------------------------------------*/
#if DEBUG == DEBUG_FULL
static void update_nbr_counts(void);
static struct ctimer periodic_timer;
static int timer_init = 0;

/**
 * @brief Periodic debug callback to dump neighbor counts.
 * @param ptr  Unused.
 *
 * Active only at DEBUG_FULL; fires every 60 s.
 */
static void
handle_periodic_timer(void *ptr)
{
  update_nbr_counts();
  ctimer_restart(&periodic_timer);
}
#endif /* DEBUG == DEBUG_FULL */
/*---------------------------------------------------------------------------*/
/**
 * @brief Scan the neighbor table and classify each entry.
 *
 * Updates module-level counters (num_parents, num_children, num_free)
 * and identifies the worst-rank non-preferred parent as the primary
 * eviction candidate.  Must be called before every policy decision.
 */
static void
update_nbr_counts(void)
{
  uip_ds6_nbr_t *nbr;
  aodv_rpl_parent_t *parent;
  int num_used;
  int is_used;
  aodv_rpl_rank_t rank;

#if DEBUG == DEBUG_FULL
  if(!timer_init) {
    timer_init = 1;
    ctimer_set(&periodic_timer, 60 * CLOCK_SECOND,
               &handle_periodic_timer, NULL);
  }
#endif

  worst_rank = 0;
  worst_rank_nbr = NULL;
  num_used = 0;
  num_parents = 0;
  num_children = 0;

  nbr = nbr_table_head(ds6_neighbors);
  while(nbr != NULL) {
    linkaddr_t *lladdr = nbr_table_get_lladdr(ds6_neighbors, nbr);
    is_used = 0;

    /* Check if this neighbor is a child (nexthop for routes) */
    if(uip_ds6_route_is_nexthop(&nbr->ipaddr) != 0) {
      is_used++;
      num_children++;
    }

    /* Check if this neighbor is a parent */
    parent = aodv_rpl_get_parent((uip_lladdr_t *)lladdr);
    if(parent != NULL) {
      num_parents++;

      if(parent->dag != NULL && parent->dag->preferred_parent == parent) {
        /* This is the preferred parent - must not be removed */
      } else if(is_used == 0 && worst_rank < 0xFFFF &&
                parent->rank > 0 &&
                parent->dag != NULL &&
                parent->dag->instance != NULL) {
        /* Evaluate if this is the worst-rank parent (good removal candidate) */
        rank = parent->dag->instance->of->rank_via_parent(parent);
        if(rank > worst_rank) {
          worst_rank = rank;
          worst_rank_nbr = lladdr;
        }
      }
      is_used++;
    }

    if(is_used == 0) {
      /* Neighbor is neither parent nor child - can be safely removed */
      worst_rank_nbr = lladdr;
      worst_rank = 0xFFFF; /* INFINITE_RANK */
    } else if(is_used > 1) {
      PRINTF("AODV-RPL NBR-POLICY: Neighbor is both child and parent: ");
      PRINTLLADDR((uip_lladdr_t *)lladdr);
      PRINTF("\n");
    }

    nbr = nbr_table_next(ds6_neighbors, nbr);
    num_used++;
  }

  /* Calculate free slots */
  num_free = NBR_TABLE_MAX_NEIGHBORS - num_used;

  PRINTF("AODV-RPL NBR-POLICY: Free: %d, Children: %d, Parents: %d, Routes: %d\n",
         num_free, num_children, num_parents, uip_ds6_route_num_routes());
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Find a removable neighbor when a unicast DIS is received.
 * @param from  Source IPv6 address of the DIS sender.
 * @return Link-layer address of the neighbor to evict, or NULL.
 */
static const linkaddr_t *
find_removable_dis(uip_ipaddr_t *from)
{
  update_nbr_counts();
  
  if(num_free > 0) {
    PRINTF("AODV-RPL NBR-POLICY: num_free > 0 (%d) - unused entry exists\n",
           num_free);
  }
  
  if(num_children < MAX_CHILDREN) {
    return worst_rank_nbr;
  }
  return NULL;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Find a removable neighbor when a DIO is received.
 * @param from  Source IPv6 address of the DIO sender.
 * @param dio   Parsed DIO information.
 * @return Link-layer address of the neighbor to evict, or NULL.
 *
 * The new neighbor is admitted only if its advertised rank is
 * significantly better than the worst current parent, preventing
 * the table from being filled with poor-quality parents.
 */
static const linkaddr_t *
find_removable_dio(uip_ipaddr_t *from, aodv_rpl_dio_t *dio)
{
  aodv_rpl_instance_t *instance;

  update_nbr_counts();

  instance = aodv_rpl_get_instance(dio->instance_id);
  if(instance == NULL || instance->current_dag == NULL) {
    PRINTF("AODV-RPL NBR-POLICY: Did not find instance %d\n", dio->instance_id);
    return NULL;
  }

  /* Add new neighbor only if it's better than the worst parent */
  if(dio->rank + instance->min_hoprankinc < worst_rank - instance->min_hoprankinc / 2) {
    PRINTF("AODV-RPL NBR-POLICY: Found better neighbor %d < %d - add\n",
           dio->rank, worst_rank);
    return worst_rank_nbr;
  }

  PRINTF("AODV-RPL NBR-POLICY: Found worse neighbor %d vs %d - NOT adding\n",
         dio->rank, worst_rank);
  return NULL;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Find a removable neighbor when an RREQ is received.
 * @param from  Source IPv6 address of the RREQ sender.
 * @return Link-layer address of the neighbor to evict, or NULL.
 *
 * More permissive than DIO handling: any free slot is used first,
 * and the worst-rank parent is evicted only when children count
 * allows.  This ensures P2P route discovery is not blocked by a
 * full neighbor table.
 *
 * @see RFC 9854 Section 6.2 — RREQ reception
 */
static const linkaddr_t *
find_removable_rreq(uip_ipaddr_t *from)
{
  update_nbr_counts();

  /* For RREQ, we want to be more permissive to enable route discovery */
  if(num_free > 0) {
    return NULL; /* Use free slot */
  }

  /* If no free slots, try to remove the worst neighbor */
  if(num_children < MAX_CHILDREN) {
    return worst_rank_nbr;
  }

  return NULL;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Find a removable neighbor when an RREP is received.
 * @param from  Source IPv6 address of the RREP sender.
 * @return Link-layer address of the neighbor to evict, or NULL.
 *
 * Same permissive logic as find_removable_rreq().
 *
 * @see RFC 9854 Section 6.4 — RREP reception / forwarding
 */
static const linkaddr_t *
find_removable_rrep(uip_ipaddr_t *from)
{
  update_nbr_counts();

  /* For RREP, similar to RREQ - be permissive for route discovery */
  if(num_free > 0) {
    return NULL; /* Use free slot */
  }

  if(num_children < MAX_CHILDREN) {
    return worst_rank_nbr;
  }

  return NULL;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Find a removable neighbor when a DAO is received.
 * @param from     Source IPv6 address of the DAO sender.
 * @param instance RPL instance the DAO belongs to.
 * @return Link-layer address of the neighbor to evict, or NULL.
 *
 * At the DAG root, all slots may be used for children (no parents
 * needed).  Other nodes cap children at MAX_CHILDREN to preserve
 * parent slots.
 */
static const linkaddr_t *
find_removable_dao(uip_ipaddr_t *from, aodv_rpl_instance_t *instance)
{
  int max = MAX_CHILDREN;
  update_nbr_counts();

  if(instance != NULL) {
    /* Root doesn't need to reserve space for parents */
    if(instance->current_dag->rank == AODV_RPL_ROOT_RANK(instance)) {
      max = NBR_TABLE_MAX_NEIGHBORS;
    }
  }

  /* Check if already at max children */
  if(num_children >= max) {
    PRINTF("AODV-RPL NBR-POLICY: Cannot add another child - at max\n");
    return NULL;
  }

  return worst_rank_nbr;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Main entry point for neighbor eviction decisions.
 * @param reason  Why the addition was requested (DIO/DAO/DIS/RREQ/RREP).
 * @param data    Reason-specific context (e.g. parsed DIO, instance).
 * @return Link-layer address of the neighbor to evict, or NULL if
 *         the new neighbor should not be added.
 *
 * Called by nbr_table_add_lladdr() when the table is full.
 */
const linkaddr_t *
aodv_rpl_nbr_policy_find_removable(nbr_table_reason_t reason, void *data)
{
  switch(reason) {
    case NBR_TABLE_REASON_RPL_DIO:
      return find_removable_dio(&UIP_IP_BUF->srcipaddr, (aodv_rpl_dio_t *)data);
    case NBR_TABLE_REASON_RPL_DAO:
      return find_removable_dao(&UIP_IP_BUF->srcipaddr, (aodv_rpl_instance_t *)data);
    case NBR_TABLE_REASON_RPL_DIS:
      return find_removable_dis(&UIP_IP_BUF->srcipaddr);
    /* AODV-RPL specific reasons */
    case NBR_TABLE_REASON_AODV_RPL_RREQ:
      return find_removable_rreq(&UIP_IP_BUF->srcipaddr);
    case NBR_TABLE_REASON_AODV_RPL_RREP:
      return find_removable_rrep(&UIP_IP_BUF->srcipaddr);
    default:
      return NULL;
  }
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Retrieve current neighbor table statistics.
 * @param[out] parents    Number of RPL parent neighbors (may be NULL).
 * @param[out] children   Number of children / route next-hops (may be NULL).
 * @param[out] free_slots Number of unoccupied table slots (may be NULL).
 */
void
aodv_rpl_nbr_policy_get_stats(int *parents, int *children, int *free_slots)
{
  update_nbr_counts();
  if(parents != NULL) {
    *parents = num_parents;
  }
  if(children != NULL) {
    *children = num_children;
  }
  if(free_slots != NULL) {
    *free_slots = num_free;
  }
}
/*---------------------------------------------------------------------------*/
