/**
 * @addtogroup uip6
 * @{
 */
/*
 * Copyright (c) 2014, Swedish Institute of Computer Science.
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. Neither the name of the Institute nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE INSTITUTE AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE INSTITUTE OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 *
 */
/**
 * @file
 *         ORPL EDC (Expected Duty Cycles) objective function.
 *
 * @author
 *         Simon Duquennoy <simonduq@sics.se>
 */

#include "orpl-private.h"
#include "orpl.h"
#include "net/nbr-table.h"

#include <stdio.h>

#define DEBUG DEBUG_NONE
#include "net/uip-debug.h"

#if UIP_CONF_IPV6
/*---------------------------------------------------------------------------*/
/* The EDC objective function structure */
static void reset(orpl_dag_t *);
static void neighbor_link_callback(orpl_parent_t *, int, int);
static orpl_parent_t *best_parent(orpl_parent_t *, orpl_parent_t *);
static orpl_dag_t *best_dag(orpl_dag_t *, orpl_dag_t *);
static orpl_rank_t calculate_rank(orpl_parent_t *, orpl_rank_t);
static void update_metric_container(orpl_instance_t *);

/**
 * ORPL EDC Objective Function vtable.
 *
 * Unlike standard RPL which uses ETX/latency, ORPL uses Expected Duty
 * Cycles (EDC) as its rank metric.  EDC accounts for ALL neighbors’
 * link qualities simultaneously, reflecting opportunistic forwarding.
 *
 * Slot mapping:
 *   .reset                   → reset()
 *   .neighbor_link_callback  → neighbor_link_callback()
 *   .best_parent             → best_parent()  (lowest EDC wins)
 *   .best_dag                → best_dag()
 *   .calculate_rank          → calculate_rank()  (EDC formula)
 *   .update_metric_container → update_metric_container()
 *   .ocp                     → ORPL_CONF_OF_OCP
 */
orpl_of_t orpl_of_edc = {
  reset,
  neighbor_link_callback,
  best_parent,
  best_dag,
  calculate_rank,
  update_metric_container,
  ORPL_CONF_OF_OCP
};

/*---------------------------------------------------------------------------*/
/* EDC W parameter (weight for link quality in EDC estimation) */
#define W  ORPL_EDC_W

/*---------------------------------------------------------------------------*/
/**
 * @brief Reset the EDC Objective Function state for a given DAG.
 * @param[in] dag  The DAG whose OF state should be reset.
 *
 * ORPL-EDC has no persistent per-DAG state, so this is a no-op.
 */
static void
reset(orpl_dag_t *dag)
{
  PRINTF("ORPL OF-EDC: reset\n");
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Callback when a neighbor’s link quality changes.
 * @param[in] p      Parent whose link changed.
 * @param[in] known  Non-zero if the neighbor was previously known.
 * @param[in] etx    Updated ETX value.
 *
 * In ORPL-EDC, link quality changes trigger EDC recalculation
 * which happens in calculate_rank().
 */
static void
neighbor_link_callback(orpl_parent_t *p, int known, int etx)
{
  PRINTF("ORPL OF-EDC: neighbor_link_callback %d %d\n", known, etx);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Select the best parent based on EDC rank.
 * @param[in] p1  First candidate parent.
 * @param[in] p2  Second candidate parent.
 * @return Pointer to the parent with lower EDC.
 *
 * Tie-breaking: prefers the parent with more broadcast ACKs
 * (better link quality estimate in ORPL).
 */
static orpl_parent_t *
best_parent(orpl_parent_t *p1, orpl_parent_t *p2)
{
  /* In ORPL, parent selection is based on EDC (rank).
   * The parent with the lowest rank (EDC) is preferred. */
  if(p1->rank < p2->rank) {
    return p1;
  } else if(p2->rank < p1->rank) {
    return p2;
  }
  /* Tie-break: prefer the one with more broadcast ACKs (better link) */
  if(p1->bc_ackcount > p2->bc_ackcount) {
    return p1;
  }
  return p2;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Select the best DAG between two candidates.
 * @param[in] d1  First candidate DAG.
 * @param[in] d2  Second candidate DAG.
 * @return Pointer to the preferred DAG.
 *
 * ORPL typically uses a single DAG.  Prefers grounded DAGs, then
 * higher-preference DAGs.
 */
static orpl_dag_t *
best_dag(orpl_dag_t *d1, orpl_dag_t *d2)
{
  /* ORPL uses a single DAG, so just return the first */
  if(d1->grounded != d2->grounded) {
    return d1->grounded ? d1 : d2;
  }

  if(d1->preference != d2->preference) {
    return d1->preference > d2->preference ? d1 : d2;
  }

  return d1;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Calculate the EDC-based rank for ORPL.
 *
 * In ORPL, the rank (EDC) represents the expected number of duty cycles
 * to reach the root. It is computed based on the ranks and link qualities
 * of all neighbors, not just one preferred parent.
 *
 * The simplified formula: EDC = 1/(sum_i(1/(parent_edc_i + w_i)))
 * where w_i is related to the link quality to parent i.
 */
static orpl_rank_t
calculate_rank(orpl_parent_t *p, orpl_rank_t base_rank)
{
  orpl_instance_t *instance;
  orpl_dag_t *dag;
  orpl_parent_t *nbr;
  uint32_t edc_sum = 0;
  int neighbor_count = 0;

  if(p == NULL || p->dag == NULL || p->dag->instance == NULL) {
    return ORPL_INFINITE_RANK;
  }

  dag = p->dag;
  instance = dag->instance;

  /* If we are root, rank is ROOT_RANK */
  if(dag->rank == ORPL_ROOT_RANK(instance) && instance->current_dag == dag) {
    return dag->rank;
  }

  /* Iterate over all neighbors and compute aggregate EDC */
  nbr = nbr_table_head(orpl_parents);
  while(nbr != NULL) {
    if(nbr->rank != ORPL_INFINITE_RANK && nbr->rank != 0) {
      /* Only consider neighbors with valid (non-zero, non-infinite) rank */
      uint16_t nbr_edc = nbr->rank;
      uint16_t link_cost = W;

      /* Account for link quality via broadcast ACK count */
      if(nbr->bc_ackcount > 0) {
        /* Better link quality = lower link cost */
        link_cost = (W * ORPL_BROADCAST_COUNT) / nbr->bc_ackcount;
      }

      /* Accumulate: contribution of this neighbor to the EDC */
      uint32_t denom = nbr_edc + link_cost;
      if(denom > 0) {
        edc_sum += (EDC_DIVISOR * EDC_DIVISOR) / denom;
        neighbor_count++;
      }
    }
    nbr = nbr_table_next(orpl_parents, nbr);
  }

  if(edc_sum == 0 || neighbor_count == 0) {
    return ORPL_INFINITE_RANK;
  }

  /* EDC = 1 / sum(1/(edc_i + w_i)) expressed in fixed-point */
  orpl_rank_t new_rank = (orpl_rank_t)((EDC_DIVISOR * EDC_DIVISOR) / edc_sum);

  /* Update the DAG rank */
  dag->rank = new_rank;

  if(new_rank < dag->min_rank) {
    dag->min_rank = new_rank;
  }

  ORPL_LOG("ORPL: EDC calculated: %u (neighbors: %d)\n",
      (unsigned)new_rank, neighbor_count);

  return new_rank;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Update the metric container for the instance.
 * @param[in] instance  The ORPL instance.
 *
 * ORPL uses EDC as its rank metric directly; no separate metric
 * container is advertised.
 */
static void
update_metric_container(orpl_instance_t *instance)
{
  /* ORPL uses EDC as its metric, which is the rank itself.
   * No separate metric container is needed in the typical case. */
  instance->mc.type = ORPL_DAG_MC_NONE;
}

/*---------------------------------------------------------------------------*/
#endif /* UIP_CONF_IPV6 */
