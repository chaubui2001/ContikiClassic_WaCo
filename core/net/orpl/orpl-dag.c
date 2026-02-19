/**
 * @addtogroup uip6
 * @{
 */
/*
 * Copyright (c) 2010, Swedish Institute of Computer Science.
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
 *         Logic for Directed Acyclic Graphs in ORPL.
 *         Ported from Contiki RPL rpl-dag.c with ORPL modifications.
 *
 * @author Joakim Eriksson <joakime@sics.se>, Nicolas Tsiftes <nvt@sics.se>
 *         (ORPL modifications: Simon Duquennoy <simonduq@sics.se>)
 */

#include "contiki.h"
#include "orpl-private.h"
#include "orpl.h"
#include "net/uip.h"
#include "net/uip-nd6.h"
#include "net/nbr-table.h"
#include "net/packetbuf.h"
#include "lib/list.h"
#include "lib/memb.h"
#include "sys/ctimer.h"

#include <limits.h>
#include <string.h>

#define DEBUG DEBUG_NONE
#include "net/uip-debug.h"

#if UIP_CONF_IPV6
/*---------------------------------------------------------------------------*/
extern orpl_of_t orpl_of_edc;
static orpl_of_t * const objective_functions[] = {&orpl_of_edc};

/*---------------------------------------------------------------------------*/
/* Per-parent ORPL information */
NBR_TABLE_GLOBAL(orpl_parent_t, orpl_parents);

/*---------------------------------------------------------------------------*/
/* Allocate instance table. */
orpl_instance_t orpl_instance_table[ORPL_MAX_INSTANCES];
orpl_instance_t *orpl_default_instance;

/*---------------------------------------------------------------------------*/
/**
 * @brief Initialize the ORPL DAG subsystem.
 *
 * Registers the neighbor table for ORPL parents with
 * orpl_remove_parent() as the eviction callback.
 */
void
orpl_dag_init(void)
{
  nbr_table_register(orpl_parents, (nbr_table_callback *)orpl_remove_parent);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Get the rank of a parent by its link-layer address.
 * @param[in] addr  Link-layer address of the parent.
 * @return Parent’s rank, or 0 if unknown.
 */
orpl_rank_t
orpl_get_parent_rank(uip_lladdr_t *addr)
{
  orpl_parent_t *p = nbr_table_get_from_lladdr(orpl_parents, (linkaddr_t *)addr);
  if(p != NULL) {
    return p->rank;
  } else {
    return 0;
  }
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Look up a parent by its link-layer address.
 * @param[in] addr  Link-layer address.
 * @return Pointer to the parent struct, or NULL.
 */
orpl_parent_t *
orpl_get_parent(const uip_lladdr_t *addr)
{
  return nbr_table_get_from_lladdr(orpl_parents, (linkaddr_t *)addr);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Update the stored rank for a parent.
 * @param[in] addr  Link-layer address of the parent.
 * @param[in] rank  New rank value.
 */
void
orpl_set_parent_rank(const uip_lladdr_t *addr, orpl_rank_t rank)
{
  orpl_parent_t *p = nbr_table_get_from_lladdr(orpl_parents, (linkaddr_t *)addr);
  if(p != NULL) {
    p->rank = rank;
  }
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Get the link metric of a parent.
 * @param[in] addr  Link-layer address of the parent.
 * @return Link metric, or 0 if unknown.
 */
uint16_t
orpl_get_parent_link_metric(uip_lladdr_t *addr)
{
  orpl_parent_t *p = nbr_table_get_from_lladdr(orpl_parents, (linkaddr_t *)addr);
  if(p != NULL) {
    return p->link_metric;
  } else {
    return 0;
  }
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Resolve a parent’s IPv6 address from the neighbor table.
 * @param[in] p  Parent struct.
 * @return IPv6 address, or NULL if resolution fails.
 */
uip_ipaddr_t *
orpl_get_parent_ipaddr(orpl_parent_t *p)
{
  linkaddr_t *lladdr = nbr_table_get_lladdr(orpl_parents, p);
  return uip_ds6_nbr_ipaddr_from_lladdr((uip_lladdr_t *)lladdr);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Set the preferred parent for a DAG.
 * @param[in,out] dag  The DAG.
 * @param[in]     p    New preferred parent (may be NULL to clear).
 *
 * Manages nbr_table locks to prevent eviction of the preferred parent.
 */
static void
orpl_set_preferred_parent(orpl_dag_t *dag, orpl_parent_t *p)
{
  if(dag != NULL && dag->preferred_parent != p) {
    PRINTF("ORPL: orpl_set_preferred_parent ");
    if(p != NULL) {
      PRINT6ADDR(orpl_get_parent_ipaddr(p));
    } else {
      PRINTF("NULL");
    }
    PRINTF(" used to be ");
    if(dag->preferred_parent != NULL) {
      PRINT6ADDR(orpl_get_parent_ipaddr(dag->preferred_parent));
    } else {
      PRINTF("NULL");
    }
    PRINTF("\n");

    nbr_table_unlock(orpl_parents, dag->preferred_parent);
    nbr_table_lock(orpl_parents, p);
    dag->preferred_parent = p;
  }
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Lollipop counter greater-than comparison (RFC 6550 Section 7.2).
 * @param[in] a  First counter value.
 * @param[in] b  Second counter value.
 * @return Non-zero if @p a is logically greater than @p b.
 */
static int
lollipop_greater_than(int a, int b)
{
  if(a > ORPL_LOLLIPOP_CIRCULAR_REGION && b <= ORPL_LOLLIPOP_CIRCULAR_REGION) {
    return (ORPL_LOLLIPOP_MAX_VALUE + 1 + b - a) > ORPL_LOLLIPOP_SEQUENCE_WINDOWS;
  }
  return (a > b && (a - b) < ORPL_LOLLIPOP_SEQUENCE_WINDOWS) ||
    (a < b && (b - a) > (ORPL_LOLLIPOP_CIRCULAR_REGION + 1 -
                          ORPL_LOLLIPOP_SEQUENCE_WINDOWS));
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Remove all parents from a DAG whose rank ≥ @p minimum_rank.
 * @param[in,out] dag           The DAG.
 * @param[in]     minimum_rank  Rank threshold (0 = remove all).
 */
static void
remove_parents(orpl_dag_t *dag, orpl_rank_t minimum_rank)
{
  orpl_parent_t *p;

  PRINTF("ORPL: Removing parents (minimum rank %u)\n", minimum_rank);

  p = nbr_table_head(orpl_parents);
  while(p != NULL) {
    if(dag == p->dag && p->rank >= minimum_rank) {
      orpl_remove_parent(p);
    }
    p = nbr_table_next(orpl_parents, p);
  }
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Nullify (reset rank) parents whose rank ≥ @p minimum_rank.
 * @param[in,out] dag           The DAG.
 * @param[in]     minimum_rank  Rank threshold.
 *
 * Unlike remove_parents(), does not evict entries from the neighbor table.
 */
static void
nullify_parents(orpl_dag_t *dag, orpl_rank_t minimum_rank)
{
  orpl_parent_t *p;

  p = nbr_table_head(orpl_parents);
  while(p != NULL) {
    if(dag == p->dag && p->rank >= minimum_rank) {
      orpl_nullify_parent(p);
    }
    p = nbr_table_next(orpl_parents, p);
  }
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Check if @p rank is within the acceptable increase window.
 * @param[in] dag   The DAG context.
 * @param[in] rank  Rank value to test.
 * @return Non-zero if acceptable, 0 if too far from min_rank.
 */
static int
acceptable_rank(orpl_dag_t *dag, orpl_rank_t rank)
{
  return rank != ORPL_INFINITE_RANK &&
    ((dag->instance->max_rankinc == 0) ||
     ORPL_DAG_RANK(rank, dag->instance) <=
       ORPL_DAG_RANK(dag->min_rank + dag->instance->max_rankinc, dag->instance));
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Look up a DAG by instance ID and DAG ID.
 * @param[in] instance_id  RPL instance ID.
 * @param[in] dag_id       DAG identifier (DODAGID).
 * @return Pointer to the DAG, or NULL if not found.
 */
static orpl_dag_t *
get_dag(uint8_t instance_id, uip_ipaddr_t *dag_id)
{
  orpl_instance_t *instance;
  orpl_dag_t *dag;
  int i;

  instance = orpl_get_instance(instance_id);
  if(instance == NULL) {
    return NULL;
  }

  for(i = 0; i < ORPL_MAX_DAG_PER_INSTANCE; ++i) {
    dag = &instance->dag_table[i];
    if(dag->used && uip_ipaddr_cmp(&dag->dag_id, dag_id)) {
      return dag;
    }
  }

  return NULL;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Configure this node as the DAG root.
 * @param[in] instance_id  RPL instance ID.
 * @param[in] dag_id       DAG identifier (typically the root’s global address).
 * @return Pointer to the newly created DAG, or NULL on failure.
 *
 * Allocates an instance and DAG, sets root rank, configures
 * Trickle parameters, and resets the DIO timer.
 */
orpl_dag_t *
orpl_set_root(uint8_t instance_id, uip_ipaddr_t *dag_id)
{
  orpl_dag_t *dag;
  orpl_instance_t *instance;
  uint8_t version;

  version = ORPL_LOLLIPOP_INIT;
  dag = get_dag(instance_id, dag_id);
  if(dag != NULL) {
    version = dag->version;
    ORPL_LOLLIPOP_INCREMENT(version);
    PRINTF("ORPL: Dropping a joined DAG when setting this node as root");
    if(dag == dag->instance->current_dag) {
      dag->instance->current_dag = NULL;
    }
    orpl_free_dag(dag);
  }

  dag = orpl_alloc_dag(instance_id, dag_id);
  if(dag == NULL) {
    PRINTF("ORPL: Failed to allocate a DAG\n");
    return NULL;
  }

  instance = dag->instance;

  dag->version = version;
  dag->joined = 1;
  dag->grounded = ORPL_GROUNDED;
  instance->mop = ORPL_MOP_DEFAULT;
  instance->of = &orpl_of_edc;
  orpl_set_preferred_parent(dag, NULL);

  memcpy(&dag->dag_id, dag_id, sizeof(dag->dag_id));

  instance->dio_intdoubl = ORPL_DIO_INTERVAL_DOUBLINGS;
  instance->dio_intmin = ORPL_DIO_INTERVAL_MIN;
  instance->dio_intcurrent = ORPL_DIO_INTERVAL_MIN + ORPL_DIO_INTERVAL_DOUBLINGS;
  instance->dio_redundancy = ORPL_DIO_REDUNDANCY;
  instance->max_rankinc = ORPL_MAX_RANKINC;
  instance->min_hoprankinc = ORPL_MIN_HOPRANKINC;
  instance->default_lifetime = ORPL_DEFAULT_LIFETIME;
  instance->lifetime_unit = ORPL_DEFAULT_LIFETIME_UNIT;

  dag->rank = ORPL_ROOT_RANK(instance);

  if(instance->current_dag != dag && instance->current_dag != NULL) {
    orpl_remove_routes(instance->current_dag);
    instance->current_dag->joined = 0;
  }

  instance->current_dag = dag;
  instance->dtsn_out = ORPL_LOLLIPOP_INIT;
  instance->of->update_metric_container(instance);
  orpl_default_instance = instance;

  PRINTF("ORPL: Node set to be a DAG root with DAG ID ");
  PRINT6ADDR(&dag->dag_id);
  PRINTF("\n");

  ANNOTATE("#A root=%u\n", dag->dag_id.u8[sizeof(dag->dag_id) - 1]);

  orpl_reset_dio_timer(instance);

  return dag;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Trigger a global repair from the DAG root.
 * @param[in] instance_id  RPL instance ID.
 * @return 1 on success, 0 if this node is not root.
 *
 * Increments the DAG version and DTSN, then resets the DIO timer.
 */
int
orpl_repair_root(uint8_t instance_id)
{
  orpl_instance_t *instance;

  instance = orpl_get_instance(instance_id);
  if(instance == NULL ||
     instance->current_dag->rank != ORPL_ROOT_RANK(instance)) {
    PRINTF("ORPL: orpl_repair_root triggered but not root\n");
    return 0;
  }

  ORPL_LOLLIPOP_INCREMENT(instance->current_dag->version);
  ORPL_LOLLIPOP_INCREMENT(instance->dtsn_out);
  PRINTF("ORPL: orpl_repair_root initiating global repair with version %d\n",
         instance->current_dag->version);
  orpl_reset_dio_timer(instance);
  return 1;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Build an IPv6 address from a prefix and the local IID.
 * @param[out] ipaddr  Result address.
 * @param[in]  prefix  Prefix information from DIO.
 */
static void
set_ip_from_prefix(uip_ipaddr_t *ipaddr, orpl_prefix_t *prefix)
{
  memset(ipaddr, 0, sizeof(uip_ipaddr_t));
  memcpy(ipaddr, &prefix->prefix, (prefix->length + 7) / 8);
  uip_ds6_set_addr_iid(ipaddr, &uip_lladdr);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Handle prefix changes: remove old global addr, add new one.
 * @param[in] last_prefix  Previous prefix (NULL if none).
 * @param[in] new_prefix   Incoming prefix (NULL to only remove).
 */
static void
check_prefix(orpl_prefix_t *last_prefix, orpl_prefix_t *new_prefix)
{
  uip_ipaddr_t ipaddr;
  uip_ds6_addr_t *rep;

  if(last_prefix != NULL && new_prefix != NULL &&
     last_prefix->length == new_prefix->length &&
     uip_ipaddr_prefixcmp(&last_prefix->prefix, &new_prefix->prefix, new_prefix->length) &&
     last_prefix->flags == new_prefix->flags) {
    return;
  }

  if(last_prefix != NULL) {
    set_ip_from_prefix(&ipaddr, last_prefix);
    rep = uip_ds6_addr_lookup(&ipaddr);
    if(rep != NULL) {
      PRINTF("ORPL: removing global IP address ");
      PRINT6ADDR(&ipaddr);
      PRINTF("\n");
      uip_ds6_addr_rm(rep);
    }
  }

  if(new_prefix != NULL) {
    set_ip_from_prefix(&ipaddr, new_prefix);
    if(uip_ds6_addr_lookup(&ipaddr) == NULL) {
      PRINTF("ORPL: adding global IP address ");
      PRINT6ADDR(&ipaddr);
      PRINTF("\n");
      uip_ds6_addr_add(&ipaddr, 0, ADDR_AUTOCONF);
    }
  }
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Set (or update) the prefix for a DAG.
 * @param[in,out] dag     The DAG.
 * @param[in]     prefix  Prefix address.
 * @param[in]     len     Prefix length in bits (≤ 128).
 * @return 1 on success, 0 on invalid length.
 */
int
orpl_set_prefix(orpl_dag_t *dag, uip_ipaddr_t *prefix, unsigned len)
{
  orpl_prefix_t last_prefix;
  uint8_t last_len = dag->prefix_info.length;

  if(len > 128) {
    return 0;
  }
  if(dag->prefix_info.length != 0) {
    memcpy(&last_prefix, &dag->prefix_info, sizeof(orpl_prefix_t));
  }
  memset(&dag->prefix_info.prefix, 0, sizeof(dag->prefix_info.prefix));
  memcpy(&dag->prefix_info.prefix, prefix, (len + 7) / 8);
  dag->prefix_info.length = len;
  dag->prefix_info.flags = UIP_ND6_RA_FLAG_AUTONOMOUS;
  PRINTF("ORPL: Prefix set - will announce this in DIOs\n");

  if(last_len == 0) {
    check_prefix(NULL, &dag->prefix_info);
  } else {
    check_prefix(&last_prefix, &dag->prefix_info);
  }
  return 1;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Set (or replace) the IPv6 default route for an instance.
 * @param[in,out] instance  The ORPL instance.
 * @param[in]     from      New default gateway (NULL to clear).
 * @return 1 on success, 0 on failure.
 */
int
orpl_set_default_route(orpl_instance_t *instance, uip_ipaddr_t *from)
{
  if(instance->def_route != NULL) {
    PRINTF("ORPL: Removing default route through ");
    PRINT6ADDR(&instance->def_route->ipaddr);
    PRINTF("\n");
    uip_ds6_defrt_rm(instance->def_route);
    instance->def_route = NULL;
  }

  if(from != NULL) {
    PRINTF("ORPL: Adding default route through ");
    PRINT6ADDR(from);
    PRINTF("\n");
    instance->def_route = uip_ds6_defrt_add(from,
        ORPL_LIFETIME(instance, instance->default_lifetime));
    if(instance->def_route == NULL) {
      return 0;
    }
  }
  return 1;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Allocate a free ORPL instance from the instance table.
 * @param[in] instance_id  RPL instance ID.
 * @return Pointer to the allocated instance, or NULL if full.
 */
orpl_instance_t *
orpl_alloc_instance(uint8_t instance_id)
{
  orpl_instance_t *instance, *end;

  for(instance = &orpl_instance_table[0], end = instance + ORPL_MAX_INSTANCES;
      instance < end; ++instance) {
    if(instance->used == 0) {
      memset(instance, 0, sizeof(*instance));
      instance->instance_id = instance_id;
      instance->def_route = NULL;
      instance->used = 1;
      return instance;
    }
  }
  return NULL;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Allocate a DAG within an instance (creating the instance if needed).
 * @param[in] instance_id  RPL instance ID.
 * @param[in] dag_id       DAG identifier.
 * @return Pointer to the allocated DAG, or NULL if full.
 */
orpl_dag_t *
orpl_alloc_dag(uint8_t instance_id, uip_ipaddr_t *dag_id)
{
  orpl_dag_t *dag, *end;
  orpl_instance_t *instance;

  instance = orpl_get_instance(instance_id);
  if(instance == NULL) {
    instance = orpl_alloc_instance(instance_id);
    if(instance == NULL) {
      ORPL_STAT(orpl_stats.mem_overflows++);
      return NULL;
    }
  }

  for(dag = &instance->dag_table[0], end = dag + ORPL_MAX_DAG_PER_INSTANCE;
      dag < end; ++dag) {
    if(!dag->used) {
      memset(dag, 0, sizeof(*dag));
      dag->used = 1;
      dag->rank = ORPL_INFINITE_RANK;
      dag->min_rank = ORPL_INFINITE_RANK;
      dag->instance = instance;
      return dag;
    }
  }

  ORPL_STAT(orpl_stats.mem_overflows++);
  orpl_free_instance(instance);
  return NULL;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Free an ORPL instance and all its DAGs.
 * @param[in,out] instance  The instance to free.
 *
 * Stops the DIO timer, removes the default route, and frees all DAGs.
 */
void
orpl_free_instance(orpl_instance_t *instance)
{
  orpl_dag_t *dag;
  orpl_dag_t *end;

  PRINTF("ORPL: Leaving the instance %u\n", instance->instance_id);

  for(dag = &instance->dag_table[0], end = dag + ORPL_MAX_DAG_PER_INSTANCE;
      dag < end; ++dag) {
    if(dag->used) {
      orpl_free_dag(dag);
    }
  }

  orpl_set_default_route(instance, NULL);
  ctimer_stop(&instance->dio_timer);

  if(orpl_default_instance == instance) {
    orpl_default_instance = NULL;
  }

  instance->used = 0;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Free a DAG: leave, remove routes/prefixes, evict parents.
 * @param[in,out] dag  The DAG to free.
 */
void
orpl_free_dag(orpl_dag_t *dag)
{
  if(dag->joined) {
    PRINTF("ORPL: Leaving the DAG ");
    PRINT6ADDR(&dag->dag_id);
    PRINTF("\n");
    dag->joined = 0;

    orpl_remove_routes(dag);

    if((dag->prefix_info.flags & UIP_ND6_RA_FLAG_AUTONOMOUS)) {
      check_prefix(&dag->prefix_info, NULL);
    }

    remove_parents(dag, 0);
  }
  dag->used = 0;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Add a new parent from a received DIO.
 * @param[in,out] dag   The DAG the parent belongs to.
 * @param[in]     dio   Parsed DIO fields.
 * @param[in]     addr  IPv6 address of the new parent.
 * @return Pointer to the parent, or NULL on failure.
 */
orpl_parent_t *
orpl_add_parent(orpl_dag_t *dag, orpl_dio_t *dio, uip_ipaddr_t *addr)
{
  orpl_parent_t *p = NULL;
  uip_lladdr_t *lladdr = uip_ds6_nbr_lladdr_from_ipaddr(addr);

  PRINTF("ORPL: orpl_add_parent lladdr %p\n", lladdr);
  if(lladdr != NULL) {
    p = nbr_table_add_lladdr(orpl_parents, (linkaddr_t *)lladdr);
    if(p != NULL) {
      p->dag = dag;
      p->rank = dio->rank;
      p->dtsn = dio->dtsn;
      p->link_metric = ORPL_INIT_LINK_METRIC * ORPL_DAG_MC_ETX_DIVISOR;
      p->bc_ackcount = 0;
#if ORPL_DAG_MC != ORPL_DAG_MC_NONE
      memcpy(&p->mc, &dio->mc, sizeof(p->mc));
#endif
    }
  }

  return p;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Find a parent in any DAG/instance by IPv6 address.
 * @param[in] addr  IPv6 address.
 * @return Pointer to the parent, or NULL.
 */
static orpl_parent_t *
find_parent_any_dag_any_instance(uip_ipaddr_t *addr)
{
  uip_ds6_nbr_t *ds6_nbr = uip_ds6_nbr_lookup(addr);
  uip_lladdr_t *lladdr = uip_ds6_nbr_get_ll(ds6_nbr);
  return nbr_table_get_from_lladdr(orpl_parents, (linkaddr_t *)lladdr);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Find a parent within a specific DAG.
 * @param[in] dag   The DAG to search.
 * @param[in] addr  IPv6 address.
 * @return Pointer to the parent, or NULL if not in this DAG.
 */
orpl_parent_t *
orpl_find_parent(orpl_dag_t *dag, uip_ipaddr_t *addr)
{
  orpl_parent_t *p = find_parent_any_dag_any_instance(addr);
  if(p != NULL && p->dag == dag) {
    return p;
  }
  return NULL;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Find which DAG a parent belongs to within an instance.
 * @param[in] instance  The ORPL instance.
 * @param[in] addr      IPv6 address.
 * @return Pointer to the DAG, or NULL.
 */
static orpl_dag_t *
find_parent_dag(orpl_instance_t *instance, uip_ipaddr_t *addr)
{
  orpl_parent_t *p = find_parent_any_dag_any_instance(addr);
  if(p != NULL) {
    return p->dag;
  }
  return NULL;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Find a parent across all DAGs in an instance.
 * @param[in] instance  The ORPL instance.
 * @param[in] addr      IPv6 address.
 * @return Pointer to the parent, or NULL.
 */
orpl_parent_t *
orpl_find_parent_any_dag(orpl_instance_t *instance, uip_ipaddr_t *addr)
{
  orpl_parent_t *p = find_parent_any_dag_any_instance(addr);
  if(p && p->dag && p->dag->instance == instance) {
    return p;
  }
  return NULL;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Select the best DAG after a parent event.
 * @param[in,out] instance  The ORPL instance.
 * @param[in]     p         Triggering parent.
 * @return The current DAG (ORPL uses single-DAG).
 *
 * ORPL only supports one DAG; this recalculates rank and returns it.
 */
orpl_dag_t *
orpl_select_dag(orpl_instance_t *instance, orpl_parent_t *p)
{
  /* ORPL supports only one DAG, and does not have the concept of
   * preferred parent. We just update the rank and return the DAG. */
  instance->of->calculate_rank(p, 0);
  return instance->current_dag;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Select the best parent for a DAG using the objective function.
 * @param[in,out] dag  The DAG.
 * @return Best parent, or NULL if none.
 */
orpl_parent_t *
orpl_select_parent(orpl_dag_t *dag)
{
  orpl_parent_t *p, *best;

  best = NULL;

  p = nbr_table_head(orpl_parents);
  while(p != NULL) {
    if(p->rank == ORPL_INFINITE_RANK) {
      /* ignore */
    } else if(best == NULL) {
      best = p;
    } else {
      best = dag->instance->of->best_parent(best, p);
    }
    p = nbr_table_next(orpl_parents, p);
  }

  if(best != NULL) {
    orpl_set_preferred_parent(dag, best);
  }

  return best;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Remove a parent from the DAG and the neighbor table.
 * @param[in,out] parent  Parent to remove.
 */
void
orpl_remove_parent(orpl_parent_t *parent)
{
  PRINTF("ORPL: Removing parent ");
  PRINT6ADDR(orpl_get_parent_ipaddr(parent));
  PRINTF("\n");

  orpl_nullify_parent(parent);
  nbr_table_remove(orpl_parents, parent);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Nullify a parent (recalculate EDC) without removing it.
 * @param[in,out] parent  Parent to nullify.
 */
void
orpl_nullify_parent(orpl_parent_t *parent)
{
  orpl_dag_t *dag = parent->dag;

  /* In ORPL, we don't have a preferred parent concept.
   * We simply recalculate our EDC. */
  dag->instance->of->calculate_rank(parent, 0);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Move a parent from one DAG to another.
 * @param[in,out] dag_src  Source DAG.
 * @param[in,out] dag_dst  Destination DAG.
 * @param[in,out] parent   Parent to move.
 */
void
orpl_move_parent(orpl_dag_t *dag_src, orpl_dag_t *dag_dst, orpl_parent_t *parent)
{
  if(parent == dag_src->preferred_parent) {
    orpl_set_preferred_parent(dag_src, NULL);
    dag_src->rank = ORPL_INFINITE_RANK;
  }

  PRINTF("ORPL: Moving parent ");
  PRINT6ADDR(orpl_get_parent_ipaddr(parent));
  PRINTF("\n");

  list_remove(dag_src->parents, parent);
  parent->dag = dag_dst;
  list_add(dag_dst->parents, parent);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Get any joined DAG across all instances.
 * @return Pointer to a joined DAG, or NULL.
 */
orpl_dag_t *
orpl_get_any_dag(void)
{
  int i;

  for(i = 0; i < ORPL_MAX_INSTANCES; ++i) {
    if(orpl_instance_table[i].used && orpl_instance_table[i].current_dag->joined) {
      return orpl_instance_table[i].current_dag;
    }
  }
  return NULL;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Look up an ORPL instance by ID.
 * @param[in] instance_id  RPL instance ID.
 * @return Pointer to the instance, or NULL.
 */
orpl_instance_t *
orpl_get_instance(uint8_t instance_id)
{
  int i;

  for(i = 0; i < ORPL_MAX_INSTANCES; ++i) {
    if(orpl_instance_table[i].used && orpl_instance_table[i].instance_id == instance_id) {
      return &orpl_instance_table[i];
    }
  }
  return NULL;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Look up an Objective Function by its OCP.
 * @param[in] ocp  Objective Code Point.
 * @return Pointer to the OF, or NULL.
 */
orpl_of_t *
orpl_find_of(orpl_ocp_t ocp)
{
  unsigned int i;

  for(i = 0; i < sizeof(objective_functions) / sizeof(objective_functions[0]); i++) {
    if(objective_functions[i]->ocp == ocp) {
      return objective_functions[i];
    }
  }

  return NULL;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Join a new ORPL instance from a received DIO.
 * @param[in] from  IPv6 address of the DIO sender.
 * @param[in] dio   Parsed DIO structure.
 *
 * Allocates a DAG and instance, configures Trickle parameters,
 * computes initial rank using the EDC OF, and sets the default route.
 * ORPL uses MOP_NO_DOWNWARD_ROUTES, so no DAO is scheduled.
 */
void
orpl_join_instance(uip_ipaddr_t *from, orpl_dio_t *dio)
{
  orpl_instance_t *instance;
  orpl_dag_t *dag;
  orpl_parent_t *p;
  orpl_of_t *of;

  dag = orpl_alloc_dag(dio->instance_id, &dio->dag_id);
  if(dag == NULL) {
    PRINTF("ORPL: Failed to allocate a DAG object!\n");
    return;
  }

  instance = dag->instance;

  p = orpl_add_parent(dag, dio, from);
  PRINTF("ORPL: Adding ");
  PRINT6ADDR(from);
  PRINTF(" as a parent: ");
  if(p == NULL) {
    PRINTF("failed\n");
    instance->used = 0;
    return;
  }
  p->dtsn = dio->dtsn;
  PRINTF("succeeded\n");

  of = orpl_find_of(dio->ocp);
  if(of == NULL) {
    PRINTF("ORPL: DIO for DAG instance %u does not specify a supported OF\n",
        dio->instance_id);
    orpl_remove_parent(p);
    instance->used = 0;
    return;
  }

  if(dio->prefix_info.flags & UIP_ND6_RA_FLAG_AUTONOMOUS) {
    check_prefix(NULL, &dio->prefix_info);
  }

  dag->joined = 1;
  dag->preference = dio->preference;
  dag->grounded = dio->grounded;
  dag->version = dio->version;

  instance->of = of;
  instance->mop = dio->mop;
  instance->current_dag = dag;
  instance->dtsn_out = ORPL_LOLLIPOP_INIT;

  instance->max_rankinc = dio->dag_max_rankinc;
  instance->min_hoprankinc = dio->dag_min_hoprankinc;
  instance->dio_intdoubl = dio->dag_intdoubl;
  instance->dio_intmin = dio->dag_intmin;
  instance->dio_intcurrent = instance->dio_intmin + instance->dio_intdoubl;
  instance->dio_redundancy = dio->dag_redund;
  instance->default_lifetime = dio->default_lifetime;
  instance->lifetime_unit = dio->lifetime_unit;

  memcpy(&dag->dag_id, &dio->dag_id, sizeof(dio->dag_id));
  memcpy(&dag->prefix_info, &dio->prefix_info, sizeof(orpl_prefix_t));

  orpl_set_preferred_parent(dag, p);
  instance->of->update_metric_container(instance);
  dag->rank = instance->of->calculate_rank(p, 0);
  dag->min_rank = dag->rank;

  if(orpl_default_instance == NULL) {
    orpl_default_instance = instance;
  }

  PRINTF("ORPL: Joined DAG with instance ID %u, rank %hu, DAG ID ",
         dio->instance_id, dag->rank);
  PRINT6ADDR(&dag->dag_id);
  PRINTF("\n");

  ANNOTATE("#A join=%u\n", dag->dag_id.u8[sizeof(dag->dag_id) - 1]);

  orpl_reset_dio_timer(instance);
  orpl_set_default_route(instance, from);

  /* ORPL uses MOP_NO_DOWNWARD_ROUTES, so no DAO is scheduled */
  PRINTF("ORPL: MOP=NO_DOWNWARD_ROUTES, no DAO scheduled\n");
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Handle a global repair triggered by a newer DAG version.
 * @param[in] from  DIO sender.
 * @param[in,out] dag   The DAG being repaired.
 * @param[in] dio   Parsed DIO.
 */
static void
global_repair(uip_ipaddr_t *from, orpl_dag_t *dag, orpl_dio_t *dio)
{
  orpl_parent_t *p;

  remove_parents(dag, 0);
  dag->version = dio->version;
  dag->instance->of->reset(dag);
  dag->min_rank = ORPL_INFINITE_RANK;
  ORPL_LOLLIPOP_INCREMENT(dag->instance->dtsn_out);

  p = orpl_add_parent(dag, dio, from);
  if(p == NULL) {
    PRINTF("ORPL: Failed to add a parent during global repair\n");
    dag->rank = ORPL_INFINITE_RANK;
  } else {
    dag->rank = dag->instance->of->calculate_rank(p, 0);
    dag->min_rank = dag->rank;
    PRINTF("ORPL: orpl_process_parent_event global repair\n");
    orpl_process_parent_event(dag->instance, p);
  }

  PRINTF("ORPL: Participating in a global repair (version=%u, rank=%hu)\n",
         dag->version, dag->rank);

  ORPL_STAT(orpl_stats.global_repairs++);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Initiate a local repair for an instance.
 * @param[in,out] instance  The ORPL instance.
 *
 * Resets all DAG ranks to infinite and nullifies parents, then
 * resets the DIO timer for rapid re-convergence.
 */
void
orpl_local_repair(orpl_instance_t *instance)
{
  int i;

  if(instance == NULL) {
    PRINTF("ORPL: local repair requested for instance NULL\n");
    return;
  }
  PRINTF("ORPL: Starting a local instance repair\n");
  for(i = 0; i < ORPL_MAX_DAG_PER_INSTANCE; i++) {
    if(instance->dag_table[i].used) {
      instance->dag_table[i].rank = ORPL_INFINITE_RANK;
      nullify_parents(&instance->dag_table[i], 0);
    }
  }

  orpl_reset_dio_timer(instance);

  ORPL_STAT(orpl_stats.local_repairs++);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Recalculate EDC ranks using the first available parent.
 *
 * In ORPL the rank is not bound to a particular parent.
 * Called periodically by the periodic timer.
 */
void
orpl_recalculate_ranks(void)
{
  orpl_parent_t *p;

  /* In ORPL the rank is not bound to a particular parent.
   * We just want to calculate it once. */
  p = nbr_table_head(orpl_parents);
  while(p != NULL) {
    if(p->dag != NULL && p->dag->instance) {
      p->dag->instance->of->calculate_rank(p, 0);
      break;
    }
    p = nbr_table_next(orpl_parents, p);
  }
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Process a parent event (rank change, new parent, etc.).
 * @param[in,out] instance  The ORPL instance.
 * @param[in]     p         The parent that triggered the event.
 * @return 1 if accepted, 0 if rejected or local repair initiated.
 */
int
orpl_process_parent_event(orpl_instance_t *instance, orpl_parent_t *p)
{
  int return_value;

  return_value = 1;

  if(!acceptable_rank(p->dag, p->rank)) {
    PRINTF("ORPL: Unacceptable rank %u\n", (unsigned)p->rank);
    orpl_nullify_parent(p);
    if(p != instance->current_dag->preferred_parent) {
      return 0;
    } else {
      return_value = 0;
    }
  }

  if(orpl_select_dag(instance, p) == NULL) {
    PRINTF("ORPL: No parents found in any DAG\n");
    orpl_local_repair(instance);
    return 0;
  }

  return return_value;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Process an incoming DIO message.
 * @param[in] from  IPv6 address of the DIO sender.
 * @param[in] dio   Parsed DIO structure.
 *
 * Main DIO handler: joins new instances, handles global repairs,
 * updates parent ranks, and triggers EDC recalculation.
 */
void
orpl_process_dio(uip_ipaddr_t *from, orpl_dio_t *dio)
{
  orpl_instance_t *instance;
  orpl_dag_t *dag, *previous_dag;
  orpl_parent_t *p;

  if(dio->mop != ORPL_MOP_DEFAULT) {
    PRINTF("ORPL: Ignoring a DIO with an unsupported MOP: %d\n", dio->mop);
    return;
  }

  dag = get_dag(dio->instance_id, &dio->dag_id);
  instance = orpl_get_instance(dio->instance_id);

  if(dag != NULL && instance != NULL) {
    if(lollipop_greater_than(dio->version, dag->version)) {
      if(dag->rank == ORPL_ROOT_RANK(instance)) {
        PRINTF("ORPL: Root received inconsistent DIO version number\n");
        dag->version = dio->version;
        ORPL_LOLLIPOP_INCREMENT(dag->version);
        orpl_reset_dio_timer(instance);
      } else {
        PRINTF("ORPL: Global Repair\n");
        if(dio->prefix_info.length != 0) {
          if(dio->prefix_info.flags & UIP_ND6_RA_FLAG_AUTONOMOUS) {
            PRINTF("ORPL: Prefix announced in DIO\n");
            orpl_set_prefix(dag, &dio->prefix_info.prefix, dio->prefix_info.length);
          }
        }
        global_repair(from, dag, dio);
      }
      return;
    }

    if(lollipop_greater_than(dag->version, dio->version)) {
      PRINTF("ORPL: old version received => inconsistency detected\n");
      if(dag->joined) {
        orpl_reset_dio_timer(instance);
        return;
      }
    }
  }

  if(instance == NULL) {
    PRINTF("ORPL: New instance detected: Joining...\n");
    orpl_join_instance(from, dio);
    return;
  }

  if(dag == NULL) {
    PRINTF("ORPL: Adding new DAG to known instance.\n");
    /* For ORPL, we only support one DAG, so we join the instance */
    orpl_join_instance(from, dio);
    return;
  }

  if(dio->rank == ORPL_INFINITE_RANK && dag->joined) {
    orpl_reset_dio_timer(instance);
  }

  /* Prefix Information Option */
  if(dio->prefix_info.length != 0) {
    if(dio->prefix_info.flags & UIP_ND6_RA_FLAG_AUTONOMOUS) {
      PRINTF("ORPL: Prefix announced in DIO\n");
      orpl_set_prefix(dag, &dio->prefix_info.prefix, dio->prefix_info.length);
    }
  }

  if(dag->rank == ORPL_ROOT_RANK(instance)) {
    if(dio->rank != ORPL_INFINITE_RANK) {
      instance->dio_counter++;
    }
    /* ORPL: Root still needs neighbors in table for routing set operations */
  }

  /* Add the DIO sender as a candidate parent */
  p = orpl_find_parent(dag, from);
  if(p == NULL) {
    previous_dag = find_parent_dag(instance, from);
    if(previous_dag == NULL) {
      p = orpl_add_parent(dag, dio, from);
      if(p == NULL) {
        PRINTF("ORPL: Failed to add a new parent (");
        PRINT6ADDR(from);
        PRINTF(")\n");
        return;
      }
      PRINTF("ORPL: New candidate parent with rank %u: ", (unsigned)p->rank);
      PRINT6ADDR(from);
      PRINTF("\n");
    } else {
      p = orpl_find_parent(previous_dag, from);
      if(p != NULL) {
        orpl_move_parent(previous_dag, dag, p);
      }
    }
  } else {
    if(p->rank == dio->rank) {
      PRINTF("ORPL: Received consistent DIO\n");
      if(dag->joined) {
        instance->dio_counter++;
      }
    } else {
      p->rank = dio->rank;
    }
  }

  /* If we are root, we've added the parent, now return */
  if(dag->rank == ORPL_ROOT_RANK(instance)) {
    return;
  }

  PRINTF("ORPL: preferred DAG ");
  PRINT6ADDR(&instance->current_dag->dag_id);
  PRINTF(", rank %u, min_rank %u\n",
         instance->current_dag->rank, instance->current_dag->min_rank);

#if ORPL_DAG_MC != ORPL_DAG_MC_NONE
  memcpy(&p->mc, &dio->mc, sizeof(p->mc));
#endif
  if(orpl_process_parent_event(instance, p) == 0) {
    PRINTF("ORPL: The candidate parent is rejected\n");
    return;
  }

  p->dtsn = dio->dtsn;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Stub: ORPL uses routing sets, not routing table entries.
 * @param[in] dag  The DAG (unused).
 */
void
orpl_remove_routes(orpl_dag_t *dag)
{
  /* No-op: ORPL uses routing sets, not routing table entries */
}

/**
 * @brief Stub: no routing entries to remove by nexthop in ORPL.
 */
void
orpl_remove_routes_by_nexthop(uip_ipaddr_t *nexthop, orpl_dag_t *dag)
{
  /* No-op */
}

/**
 * @brief Stub: no routing entries to purge in ORPL.
 */
void
orpl_purge_routes(void)
{
  /* No-op */
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Print the ORPL neighbor list (debug utility).
 */
void
orpl_print_neighbor_list(void)
{
  orpl_parent_t *p;
  PRINTF("ORPL: Neighbor list:\n");
  p = nbr_table_head(orpl_parents);
  while(p != NULL) {
    PRINTF("  ");
    PRINT6ADDR(orpl_get_parent_ipaddr(p));
    PRINTF(" rank=%u ack=%u lm=%u\n",
           (unsigned)p->rank, (unsigned)p->bc_ackcount,
           (unsigned)p->link_metric);
    p = nbr_table_next(orpl_parents, p);
  }
}

/*---------------------------------------------------------------------------*/
#endif /* UIP_CONF_IPV6 */
