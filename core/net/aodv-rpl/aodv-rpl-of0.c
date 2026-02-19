/**
 * @file aodv-rpl-of0.c
 * @brief Objective Function Zero (OF0) for AODV-RPL (RFC 6552).
 *
 * Implements the simplest RPL Objective Function: rank equals
 * parent rank + MinHopRankIncrease (i.e., pure hop-count metric).
 *
 * OF0 is useful for constrained networks where ETX computation
 * is too expensive or where hop-count minimization is preferred.
 *
 * @see RFC 6552 — Objective Function Zero for RPL
 * @see aodv-rpl-mrhof.c — the MRHOF alternative
 *
 * @author AODV-RPL Project
 * @date   2026-02-18
 */

#include "net/aodv-rpl/aodv-rpl-private.h"
#include "net/link-stats.h"

#define DEBUG DEBUG_NONE
#include "net/ip/uip-debug.h"

/*---------------------------------------------------------------------------*/
/** @name OF0 Configuration
 *  @{ */

/** Rank stretch — added to compute rank to prevent loops in dense networks. */
#ifndef AODV_RPL_OF0_RANK_STRETCH
#define AODV_RPL_OF0_RANK_STRETCH 0
#endif

/** Maximum acceptable link metric for parent selection. */
#ifndef AODV_RPL_OF0_MAX_LINK_METRIC
#define AODV_RPL_OF0_MAX_LINK_METRIC 512  /* ETX × DIVISOR */
#endif

/** @} */

/*---------------------------------------------------------------------------*/
/**
 * @brief Reset OF0 state for a DAG.
 *
 * OF0 has no per-DAG state, so this is a no-op.
 */
static void
reset(aodv_rpl_dag_t *dag)
{
  (void)dag;
  PRINTF("AODV-RPL OF0: Reset\n");
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Get the link metric for a parent.
 *
 * OF0 uses a fixed step of MinHopRankIncrease regardless of link quality.
 * However, we still return the actual ETX if available for comparison.
 *
 * @param p  Parent to evaluate.
 * @return Link metric value (ETX × DIVISOR), or 0xFFFF if unavailable.
 */
static uint16_t
parent_link_metric(aodv_rpl_parent_t *p)
{
  const struct link_stats *stats;

  if(p == NULL) {
    return 0xFFFF;
  }

  stats = aodv_rpl_get_parent_link_stats(p);
  if(stats != NULL && stats->etx != 0) {
    return stats->etx;
  }

  /* If no stats available, use MinHopRankIncrease as default */
  return AODV_RPL_MIN_HOPRANKINC;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Check if a parent has a usable link.
 *
 * OF0 accepts any link that has been probed at least once.
 */
static int
parent_has_usable_link(aodv_rpl_parent_t *p)
{
  const struct link_stats *stats;

  if(p == NULL) {
    return 0;
  }

  stats = aodv_rpl_get_parent_link_stats(p);
  if(stats == NULL) {
    return 0;
  }

  /* Accept if ETX is below the maximum threshold */
  return stats->etx != 0 && stats->etx < AODV_RPL_OF0_MAX_LINK_METRIC;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Compute the path cost through a parent.
 *
 * OF0 path cost = parent rank + MinHopRankIncrease.
 */
static uint16_t
parent_path_cost(aodv_rpl_parent_t *p)
{
  if(p == NULL) {
    return 0xFFFF;
  }
  return p->rank + AODV_RPL_MIN_HOPRANKINC;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Compute our rank if we select this parent.
 *
 * rank_via_parent = parent_rank + MinHopRankIncrease + rank_stretch
 */
static aodv_rpl_rank_t
rank_via_parent(aodv_rpl_parent_t *p)
{
  aodv_rpl_rank_t new_rank;

  if(p == NULL || p->rank == AODV_RPL_INFINITE_RANK) {
    return AODV_RPL_INFINITE_RANK;
  }

  new_rank = p->rank + AODV_RPL_MIN_HOPRANKINC + AODV_RPL_OF0_RANK_STRETCH;

  /* Overflow check */
  if(new_rank < p->rank) {
    return AODV_RPL_INFINITE_RANK;
  }

  return new_rank;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Check if a parent is acceptable (rank not infinite, within limits).
 */
static int
parent_is_acceptable(aodv_rpl_parent_t *p)
{
  if(p == NULL) {
    return 0;
  }
  if(p->rank == AODV_RPL_INFINITE_RANK) {
    return 0;
  }
  return parent_has_usable_link(p);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Select the best parent between two candidates.
 *
 * OF0: prefer lower rank. Tie-break by link metric (lower ETX preferred).
 */
static aodv_rpl_parent_t *
best_parent(aodv_rpl_parent_t *p1, aodv_rpl_parent_t *p2)
{
  aodv_rpl_rank_t r1, r2;

  if(p1 == NULL) return p2;
  if(p2 == NULL) return p1;

  r1 = rank_via_parent(p1);
  r2 = rank_via_parent(p2);

  /* Prefer lower rank */
  if(r1 < r2) {
    return p1;
  }
  if(r2 < r1) {
    return p2;
  }

  /* Equal rank — prefer lower link metric */
  if(parent_link_metric(p1) <= parent_link_metric(p2)) {
    return p1;
  }
  return p2;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Select the best DAG between two candidates.
 *
 * OF0: prefer grounded DAG, then higher preference, then lower rank.
 */
static aodv_rpl_dag_t *
best_dag(aodv_rpl_dag_t *d1, aodv_rpl_dag_t *d2)
{
  if(d1 == NULL) return d2;
  if(d2 == NULL) return d1;

  /* Prefer grounded */
  if(d1->grounded != d2->grounded) {
    return d1->grounded ? d1 : d2;
  }

  /* Prefer higher DAG preference */
  if(d1->preference != d2->preference) {
    return d1->preference > d2->preference ? d1 : d2;
  }

  /* Lower rank is better */
  if(d1->rank != d2->rank) {
    return d1->rank < d2->rank ? d1 : d2;
  }

  return d1;  /* Arbitrary tie-break */
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Update the metric container for outgoing DIOs.
 *
 * OF0 does not use metric containers — sets type to NONE.
 */
static void
update_metric_container(aodv_rpl_instance_t *instance)
{
  instance->mc.type = AODV_RPL_DAG_MC_NONE;
  instance->mc.length = 0;
}

/*---------------------------------------------------------------------------*/
/* ========================  OF0 VTABLE  =================================== */
/*---------------------------------------------------------------------------*/

/**
 * Global OF0 instance, selected when OCP=0.
 */
aodv_rpl_of_t aodv_rpl_of0 = {
  .reset                   = reset,
#if AODV_RPL_WITH_DAO_ACK
  .dao_ack_callback        = NULL,
#endif
  .parent_link_metric      = parent_link_metric,
  .parent_has_usable_link  = parent_has_usable_link,
  .parent_path_cost        = parent_path_cost,
  .rank_via_parent         = rank_via_parent,
  .parent_is_acceptable    = parent_is_acceptable,
  .best_parent             = best_parent,
  .best_dag                = best_dag,
  .update_metric_container = update_metric_container,
  .ocp                     = AODV_RPL_OCP_OF0,
};
