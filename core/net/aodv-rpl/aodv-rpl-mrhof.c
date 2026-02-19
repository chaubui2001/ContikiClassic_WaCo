/**
 * @file aodv-rpl-mrhof.c
 * @brief Minimum Rank with Hysteresis Objective Function (MRHOF) — RFC 6719.
 *
 * MRHOF is the recommended OF for RPL and is adapted here for AODV-RPL.
 * It uses Expected Transmission Count (ETX) as an additive, end-to-end
 * routing metric and applies a hysteresis threshold when switching the
 * preferred parent to reduce route flapping.
 *
 * Two link-metric modes are available:
 * - **Linear ETX** (default): raw ETX from link-stats.
 * - **Squared ETX** (AODV_RPL_MRHOF_SQUARED_ETX=1): penalises lossy
 *   links quadratically, improving reliability in dense deployments.
 *
 * @see RFC 6719 — The Minimum Rank with Hysteresis Objective Function
 * @see RFC 9854 Section 6.2 — Parent selection during RREQ propagation
 *
 * @author AODV-RPL Project
 * @date   2026-02-17
 */

#include "net/aodv-rpl/aodv-rpl.h"
#include "net/aodv-rpl/aodv-rpl-private.h"
#include "net/nbr-table.h"
#include "net/link-stats.h"

#define DEBUG DEBUG_NONE
#include "net/ip/uip-debug.h"

/*---------------------------------------------------------------------------*/
/**
 * @name Squared-ETX mode
 *
 * When enabled, the link metric is ETX² / ETX_DIVISOR.  A link with
 * 50 % PRR (raw ETX = 2 × DIVISOR) receives cost 4× DIVISOR instead
 * of 2× DIVISOR, strongly penalising lossy links while two perfect
 * hops still cost 2× DIVISOR.
 *
 * Recommended for reliability-focused networks.
 * @{
 */
#ifdef AODV_RPL_MRHOF_CONF_SQUARED_ETX
#define AODV_RPL_MRHOF_SQUARED_ETX AODV_RPL_MRHOF_CONF_SQUARED_ETX
#else
#define AODV_RPL_MRHOF_SQUARED_ETX 0
#endif
/** @} */

/*---------------------------------------------------------------------------*/
/**
 * @name RFC 6719 configuration constants
 *
 * Thresholds depend on the link-metric mode to keep semantics comparable.
 * @{
 */
#if !AODV_RPL_MRHOF_SQUARED_ETX
/** Maximum acceptable link metric (linear ETX of 8). */
#define MAX_LINK_METRIC     1024
/** Hysteresis band for parent switching (linear ETX of 0.75). */
#define PARENT_SWITCH_THRESHOLD 96
#else
/** Maximum acceptable link metric (squared ETX of 4). */
#define MAX_LINK_METRIC     2048
/** Hysteresis band for parent switching (squared ETX of 1.25). */
#define PARENT_SWITCH_THRESHOLD 160
#endif

/** Maximum acceptable path cost before rejecting a parent (ETX 256). */
#define MAX_PATH_COST      32768
/** @} */

/*---------------------------------------------------------------------------*/
/**
 * @brief Reset MRHOF state for a given DAG.
 * @param[in] dag  The DAG whose OF state should be reset.
 *
 * Called when the DAG is removed or a global repair triggers.
 * MRHOF has no persistent state, so this is a no-op.
 *
 * ### Call Graph
 * - Called by: OF vtable → aodv_rpl_mrhof.reset (via aodv-rpl-dag.c)
 * - Calls:    (none)
 */
static void
reset(aodv_rpl_dag_t *dag)
{
  PRINTF("AODV-RPL: Reset MRHOF\n");
}
/*---------------------------------------------------------------------------*/
#if AODV_RPL_WITH_DAO_ACK
/**
 * @brief Callback invoked on DAO-ACK reception.
 * @param p      Parent that sent (or should have sent) the ACK.
 * @param status DAO-ACK status code.
 *
 * If the downstream node was unable to accept the DAO, this function
 * penalises the link by injecting 10 virtual packet losses into the
 * link-stats module, which increases ETX and may trigger a parent switch.
 */
static void
dao_ack_callback(aodv_rpl_parent_t *p, int status)
{
  if(status == AODV_RPL_DAO_ACK_UNABLE_TO_ADD_ROUTE_AT_ROOT) {
    return;
  }
  PRINTF("AODV-RPL: MRHOF - DAO ACK received with status: %d\n", status);
  if(status >= AODV_RPL_DAO_ACK_UNABLE_TO_ACCEPT) {
    /* Punish ETX as if 10 packets lost */
    link_stats_packet_sent(aodv_rpl_get_parent_lladdr(p), MAC_TX_OK, 10);
  } else if(status == AODV_RPL_DAO_ACK_TIMEOUT) {
    link_stats_packet_sent(aodv_rpl_get_parent_lladdr(p), MAC_TX_OK, 10);
  }
}
#endif /* AODV_RPL_WITH_DAO_ACK */
/*---------------------------------------------------------------------------*/
/**
 * @brief Return the link metric for a given parent.
 * @param[in] p  Parent whose link quality is queried.
 * @return ETX (or squared ETX) in fixed-point, or 0xffff if unknown.
 *
 * In squared-ETX mode the returned value is ETX² / ETX_DIVISOR.
 *
 * ### Call Graph
 * - Called by: OF vtable → aodv_rpl_mrhof.parent_link_metric,
 *             parent_path_cost(), parent_is_acceptable(), parent_has_usable_link()
 * - Calls:    aodv_rpl_get_parent_link_stats()
 */
static uint16_t
parent_link_metric(aodv_rpl_parent_t *p)
{
  const struct link_stats *stats = aodv_rpl_get_parent_link_stats(p);
  if(stats != NULL) {
#if AODV_RPL_MRHOF_SQUARED_ETX
    uint32_t squared_etx = ((uint32_t)stats->etx * stats->etx) / LINK_STATS_ETX_DIVISOR;
    return (uint16_t)MIN(squared_etx, 0xffff);
#else
    return stats->etx;
#endif
  }
  return 0xffff;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Compute the end-to-end path cost through a parent.
 * @param p  Candidate parent.
 * @return Additive path cost (base + link metric), capped at 0xffff.
 *
 * The base cost depends on whether Metric Containers (MC) are used:
 * - MC-ETX: base = parent's advertised ETX object.
 * - MC-Energy: base = energy estimate shifted left 8 bits.
 * - No MC: base = parent rank.
 */
static uint16_t
parent_path_cost(aodv_rpl_parent_t *p)
{
  uint16_t base;

  if(p == NULL || p->dag == NULL || p->dag->instance == NULL) {
    return 0xffff;
  }

#if AODV_RPL_WITH_MC
  /* Handle different metric container types */
  switch(p->dag->instance->mc.type) {
    case AODV_RPL_DAG_MC_ETX:
      base = p->mc.obj.etx;
      break;
    case AODV_RPL_DAG_MC_ENERGY:
      base = p->mc.obj.energy.energy_est << 8;
      break;
    default:
      base = p->rank;
      break;
  }
#else
  base = p->rank;
#endif

  /* Path cost: base + link metric (capped at 0xffff) */
  return MIN((uint32_t)base + parent_link_metric(p), 0xffff);
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Compute our rank if we chose parent @p p.
 * @param p  Candidate parent.
 * @return Rank, or 0xFFFF (INFINITE_RANK) on error.
 *
 * MRHOF rank = MAX(parent_rank + MinHopRankIncrease, path_cost).
 * This ensures that rank always increases by at least MinHopRankIncrease
 * and at least reflects the end-to-end metric.
 */
static aodv_rpl_rank_t
rank_via_parent(aodv_rpl_parent_t *p)
{
  uint16_t min_hoprankinc;
  uint16_t path_cost;

  if(p == NULL || p->dag == NULL || p->dag->instance == NULL) {
    return 0xFFFF; /* INFINITE_RANK */
  }

  min_hoprankinc = p->dag->instance->min_hoprankinc;
  path_cost = parent_path_cost(p);

  /* Rank lower-bound: parent rank + min_hoprankinc */
  return MAX(MIN((uint32_t)p->rank + min_hoprankinc, 0xffff), path_cost);
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Check whether a parent meets MRHOF acceptance criteria.
 * @param p  Candidate parent.
 * @return Non-zero if acceptable, 0 if not.
 *
 * A parent is rejected when either its link metric exceeds
 * MAX_LINK_METRIC or the cumulative path cost exceeds MAX_PATH_COST
 * (RFC 6719 Section 3.2.2).
 */
static int
parent_is_acceptable(aodv_rpl_parent_t *p)
{
  uint16_t link_metric = parent_link_metric(p);
  uint16_t path_cost = parent_path_cost(p);
  /* Reject parents with excessive link metric or path cost (RFC 6719 3.2.2) */
  return link_metric <= MAX_LINK_METRIC && path_cost <= MAX_PATH_COST;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Check whether a parent has a usable (non-saturated) link.
 * @param p  Candidate parent.
 * @return Non-zero if the link metric is within MAX_LINK_METRIC.
 */
static int
parent_has_usable_link(aodv_rpl_parent_t *p)
{
  uint16_t link_metric = parent_link_metric(p);
  return link_metric <= MAX_LINK_METRIC;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Select the best parent among two candidates with hysteresis.
 * @param p1  First candidate parent.
 * @param p2  Second candidate parent.
 * @return Pointer to the better parent, or NULL if neither is acceptable.
 *
 * MRHOF applies a PARENT_SWITCH_THRESHOLD so that the preferred
 * parent is only replaced when the challenger is significantly better.
 * This prevents route flapping in the presence of metric noise.
 *
 * @see RFC 6719 Section 3.6
 */
static aodv_rpl_parent_t *
best_parent(aodv_rpl_parent_t *p1, aodv_rpl_parent_t *p2)
{
  aodv_rpl_dag_t *dag;
  uint16_t p1_cost;
  uint16_t p2_cost;
  int p1_is_acceptable;
  int p2_is_acceptable;

  p1_is_acceptable = p1 != NULL && parent_is_acceptable(p1);
  p2_is_acceptable = p2 != NULL && parent_is_acceptable(p2);

  if(!p1_is_acceptable) {
    return p2_is_acceptable ? p2 : NULL;
  }
  if(!p2_is_acceptable) {
    return p1_is_acceptable ? p1 : NULL;
  }

  dag = p1->dag; /* Both parents in same DAG */
  p1_cost = parent_path_cost(p1);
  p2_cost = parent_path_cost(p2);

  /* MRHOF: Apply hysteresis to maintain preferred parent stability */
  if(p1 == dag->preferred_parent || p2 == dag->preferred_parent) {
    if(p1_cost < p2_cost + PARENT_SWITCH_THRESHOLD &&
       p1_cost > p2_cost - PARENT_SWITCH_THRESHOLD) {
      return dag->preferred_parent;
    }
  }

  return p1_cost < p2_cost ? p1 : p2;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Select the best DAG among two candidates.
 * @param d1  First DAG.
 * @param d2  Second DAG.
 * @return Pointer to the preferred DAG.
 *
 * Preference order:
 * 1. Grounded DAG wins over floating.
 * 2. Higher DAG preference value wins.
 * 3. Lower rank breaks ties.
 */
static aodv_rpl_dag_t *
best_dag(aodv_rpl_dag_t *d1, aodv_rpl_dag_t *d2)
{
  /* Prefer grounded DAG */
  if(d1->grounded != d2->grounded) {
    return d1->grounded ? d1 : d2;
  }

  /* Prefer higher preference */
  if(d1->preference != d2->preference) {
    return d1->preference > d2->preference ? d1 : d2;
  }

  /* Prefer lower rank */
  return d1->rank < d2->rank ? d1 : d2;
}
/*---------------------------------------------------------------------------*/
#if !AODV_RPL_WITH_MC
/**
 * @brief Update the Metric Container (MC) — no-MC variant.
 * @param instance  RPL instance.
 *
 * When Metric Containers are disabled, this simply sets the MC type
 * to NONE so that DIO messages carry no metric object.
 */
static void
update_metric_container(aodv_rpl_instance_t *instance)
{
  instance->mc.type = AODV_RPL_DAG_MC_NONE;
}
#else
/**
 * @brief Update the Metric Container (MC) — with-MC variant.
 * @param instance  RPL instance whose MC should be refreshed.
 *
 * Populates the ETX or Energy metric object based on the current
 * path cost through the preferred parent.  Called before each DIO
 * transmission.
 *
 * @see RFC 6550 Section 6.7.4 — Metric Container option format
 */
static void
update_metric_container(aodv_rpl_instance_t *instance)
{
  aodv_rpl_dag_t *dag;
  uint16_t path_cost;

  dag = instance->current_dag;
  if(dag == NULL || !dag->joined) {
    PRINTF("AODV-RPL: Cannot update MC when not joined\n");
    return;
  }

  if(dag->rank == AODV_RPL_ROOT_RANK(instance)) {
    /* Root configures the MC type */
    instance->mc.type = AODV_RPL_DAG_MC;
    instance->mc.flags = 0;
    instance->mc.aggr = AODV_RPL_DAG_MC_AGGR_ADDITIVE;
    instance->mc.prec = 0;
    path_cost = dag->rank;
  } else {
    path_cost = parent_path_cost(dag->preferred_parent);
  }

  /* Update based on MC type */
  switch(instance->mc.type) {
    case AODV_RPL_DAG_MC_NONE:
      break;
    case AODV_RPL_DAG_MC_ETX:
      instance->mc.length = sizeof(instance->mc.obj.etx);
      instance->mc.obj.etx = path_cost;
      break;
    case AODV_RPL_DAG_MC_ENERGY:
      instance->mc.length = sizeof(instance->mc.obj.energy);
      if(dag->rank == AODV_RPL_ROOT_RANK(instance)) {
        instance->mc.obj.energy.flags = AODV_RPL_DAG_MC_ENERGY_TYPE_MAINS << 
                                         AODV_RPL_DAG_MC_ENERGY_TYPE;
      } else {
        instance->mc.obj.energy.flags = AODV_RPL_DAG_MC_ENERGY_TYPE_BATTERY << 
                                         AODV_RPL_DAG_MC_ENERGY_TYPE;
      }
      instance->mc.obj.energy.energy_est = path_cost >> 8;
      break;
    default:
      PRINTF("AODV-RPL: MRHOF, non-supported MC %u\n", instance->mc.type);
      break;
  }
}
#endif /* AODV_RPL_WITH_MC */
/*---------------------------------------------------------------------------*/
/**
 * AODV-RPL MRHOF Objective Function vtable (OCP = MRHOF).
 *
 * This struct is registered with the AODV-RPL core and its function
 * pointers are invoked as callbacks during parent selection, rank
 * computation, and metric container updates.  The AODV-RPL DAG
 * management code calls these via: instance->of->best_parent(...) etc.
 *
 * Slot mapping:
 *   .reset              → reset()
 *   .parent_link_metric → parent_link_metric()  (User API: indirect via OF)
 *   .parent_has_usable_link → parent_has_usable_link()
 *   .parent_path_cost   → parent_path_cost()
 *   .rank_via_parent    → rank_via_parent()
 *   .best_parent        → best_parent()         (core parent selection)
 *   .best_dag           → best_dag()
 *   .update_metric_container → update_metric_container()
 *   .ocp                → AODV_RPL_OCP_MRHOF
 */
aodv_rpl_of_t aodv_rpl_mrhof = {
  reset,
#if AODV_RPL_WITH_DAO_ACK
  dao_ack_callback,
#endif
  parent_link_metric,
  parent_has_usable_link,
  parent_path_cost,
  rank_via_parent,
  parent_is_acceptable,
  best_parent,
  best_dag,
  update_metric_container,
  AODV_RPL_OCP_MRHOF
};
/*---------------------------------------------------------------------------*/
