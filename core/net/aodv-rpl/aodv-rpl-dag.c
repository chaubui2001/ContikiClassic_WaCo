/**
 * @file aodv-rpl-dag.c
 * @brief DAG and instance management for AODV-RPL (RFC 9854).
 *
 * Provides the global instance table and core DAG lifecycle functions:
 * - Instance table (global storage referenced by aodv-rpl.c via extern)
 * - DAG allocation and deallocation
 * - DIO processing (join/update instance, parent management)
 * - Parent selection (preferred parent election)
 * - Neighbour/parent management helpers
 *
 * Extracted from aodv-rpl.c and aodv-rpl-icmp6.c to mirror
 * ContikiRPL's rpl-dag.c.
 *
 * @see RFC 9854 Section 6 — Route Discovery Operation
 * @see RFC 6550 Section 8 — Instance/DAG management
 *
 * @author AODV-RPL Project
 * @date   2026-02-18
 */

#include "net/aodv-rpl/aodv-rpl-private.h"

#include "net/ip/uip.h"
#include "net/ipv6/uip-ds6.h"
#include "net/ipv6/uip-ds6-nbr.h"
#include "net/nbr-table.h"
#include "net/link-stats.h"

#include <string.h>

#define DEBUG DEBUG_NONE
#include "net/ip/uip-debug.h"

/*---------------------------------------------------------------------------*/
/* ========================  GLOBAL INSTANCE TABLE  ======================== */
/*---------------------------------------------------------------------------*/

/**
 * The global instance table.  Every .c file in the module accesses
 * these two symbols via `extern` declarations in aodv-rpl.h.
 */
aodv_rpl_instance_t aodv_rpl_instance_table[AODV_RPL_MAX_INSTANCES];
aodv_rpl_instance_t *aodv_rpl_default_instance;

/*---------------------------------------------------------------------------*/
/* ====================  NEIGHBOR (PARENT) TABLE  ========================== */
/*---------------------------------------------------------------------------*/

/** Per-parent storage (allocated in the neighbour-table infrastructure). */
NBR_TABLE_GLOBAL(aodv_rpl_parent_t, aodv_rpl_parents);

/*---------------------------------------------------------------------------*/
/* =======================  DAG INITIALIZATION  ============================ */
/*---------------------------------------------------------------------------*/

/**
 * @brief Initialize the DAG subsystem.
 *
 * Clears the instance table and the parent neighbour table.
 * Called once from aodv_rpl_init().
 */
void
aodv_rpl_dag_init(void)
{
  memset(aodv_rpl_instance_table, 0, sizeof(aodv_rpl_instance_table));
  aodv_rpl_default_instance = NULL;
  nbr_table_register(aodv_rpl_parents, NULL);
  PRINTF("AODV-RPL DAG: Initialized\n");
}

/*---------------------------------------------------------------------------*/
/* ====================  DAG ALLOCATION / FREE  ============================ */
/*---------------------------------------------------------------------------*/

/**
 * @brief Allocate a DAG within an instance.
 * @param instance  The owning instance.
 * @param dag_id    The DODAGID (128-bit IPv6 address).
 * @return Pointer to the new DAG, or NULL if every slot is taken.
 */
aodv_rpl_dag_t *
aodv_rpl_alloc_dag(aodv_rpl_instance_t *instance,
                   const uip_ipaddr_t *dag_id)
{
  int i;
  aodv_rpl_dag_t *dag;

  if(instance == NULL) {
    return NULL;
  }

  for(i = 0; i < AODV_RPL_MAX_DAG_PER_INSTANCE; i++) {
    dag = &instance->dag_table[i];
    if(!dag->used) {
      memset(dag, 0, sizeof(*dag));
      dag->used = 1;
      dag->instance = instance;
      dag->rank = AODV_RPL_INFINITE_RANK;
      dag->min_rank = AODV_RPL_INFINITE_RANK;
      if(dag_id != NULL) {
        uip_ipaddr_copy(&dag->dag_id, dag_id);
      }
      PRINTF("AODV-RPL DAG: Allocated DAG %u in instance %u\n",
             i, instance->instance_id);
      return dag;
    }
  }
  PRINTF("AODV-RPL DAG: No free DAG slot in instance %u\n",
         instance->instance_id);
  return NULL;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Free a DAG, removing associated routes and parent references.
 * @param dag  Pointer to the DAG to free.
 */
void
aodv_rpl_free_dag(aodv_rpl_dag_t *dag)
{
  if(dag == NULL || !dag->used) {
    return;
  }

  PRINTF("AODV-RPL DAG: Freeing DAG ");
  PRINT6ADDR(&dag->dag_id);
  PRINTF("\n");

  /* Remove all DAG routes */
  aodv_rpl_remove_routes(dag);

  /* Remove P2P routes associated with this DAG */
  aodv_rpl_p2p_route_remove_by_dag(dag);

  /* Clear preferred parent */
  if(dag->preferred_parent != NULL) {
    dag->preferred_parent = NULL;
  }

  /* If this was the current DAG, clear instance reference */
  if(dag->instance != NULL && dag->instance->current_dag == dag) {
    dag->instance->current_dag = NULL;
  }

  dag->used = 0;
  dag->joined = 0;
}

/*---------------------------------------------------------------------------*/
/* ========================  PARENT MANAGEMENT  ============================ */
/*---------------------------------------------------------------------------*/

/**
 * @brief Get link stats for a parent.
 * @param p  The parent.
 * @return Pointer to the link stats, or NULL.
 */
const struct link_stats *
aodv_rpl_get_parent_link_stats(aodv_rpl_parent_t *p)
{
  const linkaddr_t *lladdr;
  lladdr = aodv_rpl_get_parent_lladdr(p);
  if(lladdr == NULL) {
    return NULL;
  }
  return link_stats_from_lladdr(lladdr);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Check if a parent's link probe is fresh.
 */
int
aodv_rpl_parent_is_fresh(aodv_rpl_parent_t *p)
{
  const struct link_stats *stats;
  stats = aodv_rpl_get_parent_link_stats(p);
  if(stats == NULL) {
    return 0;
  }
  return link_stats_is_fresh(stats);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Check if parent is reachable (has recent link metrics).
 */
int
aodv_rpl_parent_is_reachable(aodv_rpl_parent_t *p)
{
  const struct link_stats *stats;
  if(p == NULL) {
    return 0;
  }
  stats = aodv_rpl_get_parent_link_stats(p);
  if(stats == NULL) {
    return 0;
  }
  return stats->etx != 0;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Get parent's link metric (ETX).
 */
uint16_t
aodv_rpl_get_parent_link_metric(aodv_rpl_parent_t *p)
{
  const struct link_stats *stats;
  stats = aodv_rpl_get_parent_link_stats(p);
  if(stats == NULL) {
    return 0xFFFF;
  }
  return stats->etx;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Compute rank via a candidate parent.
 */
aodv_rpl_rank_t
aodv_rpl_rank_via_parent(aodv_rpl_parent_t *p)
{
  if(p == NULL || p->dag == NULL || p->dag->instance == NULL ||
     p->dag->instance->of == NULL) {
    return AODV_RPL_INFINITE_RANK;
  }
  return p->dag->instance->of->rank_via_parent(p);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Get parent's link-layer address.
 */
const linkaddr_t *
aodv_rpl_get_parent_lladdr(aodv_rpl_parent_t *p)
{
  return nbr_table_get_lladdr(aodv_rpl_parents, p);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Get parent's IPv6 address.
 */
uip_ipaddr_t *
aodv_rpl_get_parent_ipaddr(aodv_rpl_parent_t *nbr)
{
  const linkaddr_t *lladdr;
  uip_ds6_nbr_t *ds6_nbr;

  lladdr = aodv_rpl_get_parent_lladdr(nbr);
  if(lladdr == NULL) {
    return NULL;
  }
  ds6_nbr = uip_ds6_nbr_ll_lookup((uip_lladdr_t *)lladdr);
  if(ds6_nbr == NULL) {
    return NULL;
  }
  return &ds6_nbr->ipaddr;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Look up a parent by link-layer address.
 */
aodv_rpl_parent_t *
aodv_rpl_get_parent(uip_lladdr_t *addr)
{
  return nbr_table_get_from_lladdr(aodv_rpl_parents, (linkaddr_t *)addr);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Get parent's rank.
 */
aodv_rpl_rank_t
aodv_rpl_get_parent_rank(uip_lladdr_t *addr)
{
  aodv_rpl_parent_t *p;
  p = aodv_rpl_get_parent(addr);
  if(p == NULL) {
    return 0;
  }
  return p->rank;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Get uip_ds6_nbr for a parent.
 */
uip_ds6_nbr_t *
aodv_rpl_get_nbr(aodv_rpl_parent_t *parent)
{
  const linkaddr_t *lladdr;
  lladdr = aodv_rpl_get_parent_lladdr(parent);
  if(lladdr == NULL) {
    return NULL;
  }
  return uip_ds6_nbr_ll_lookup((uip_lladdr_t *)lladdr);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Add a new parent to a DAG from a received DIO.
 * @param dag   DAG to add the parent to.
 * @param dio   Parsed DIO structure.
 * @param from  IPv6 address of the potential parent.
 * @return Pointer to the new parent, or NULL.
 */
aodv_rpl_parent_t *
aodv_rpl_add_parent(aodv_rpl_dag_t *dag, aodv_rpl_dio_t *dio,
                    uip_ipaddr_t *from)
{
  aodv_rpl_parent_t *p;
  uip_ds6_nbr_t *nbr;

  if(dag == NULL || from == NULL) {
    return NULL;
  }

  /* Ensure the neighbor is in the DS6 table */
  nbr = uip_ds6_nbr_lookup(from);
  if(nbr == NULL) {
    return NULL;
  }

  /* Check if parent already exists */
  p = aodv_rpl_find_parent(dag, from);
  if(p != NULL) {
    /* Update existing parent */
    p->rank = dio->rank;
    p->dtsn = dio->dtsn;
#if AODV_RPL_WITH_MC
    memcpy(&p->mc, &dio->mc, sizeof(p->mc));
#endif
    return p;
  }

  /* Allocate a new parent entry */
  p = nbr_table_add_lladdr(aodv_rpl_parents,
                            (linkaddr_t *)uip_ds6_nbr_get_ll(nbr),
                            NBR_TABLE_REASON_RPL_DIO, NULL);
  if(p == NULL) {
    PRINTF("AODV-RPL DAG: Could not add parent ");
    PRINT6ADDR(from);
    PRINTF("\n");
    return NULL;
  }

  p->dag = dag;
  p->rank = dio->rank;
  p->dtsn = dio->dtsn;
  p->flags = AODV_RPL_PARENT_FLAG_UPDATED;
#if AODV_RPL_WITH_MC
  memcpy(&p->mc, &dio->mc, sizeof(p->mc));
#endif

  PRINTF("AODV-RPL DAG: Added parent ");
  PRINT6ADDR(from);
  PRINTF(" rank=%u\n", dio->rank);

  return p;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Find an existing parent in a DAG.
 */
aodv_rpl_parent_t *
aodv_rpl_find_parent(aodv_rpl_dag_t *dag, uip_ipaddr_t *from)
{
  aodv_rpl_parent_t *p;
  uip_ipaddr_t *parent_ip;

  if(dag == NULL) {
    return NULL;
  }

  for(p = nbr_table_head(aodv_rpl_parents); p != NULL;
      p = nbr_table_next(aodv_rpl_parents, p)) {
    if(p->dag == dag) {
      parent_ip = aodv_rpl_get_parent_ipaddr(p);
      if(parent_ip != NULL && uip_ipaddr_cmp(parent_ip, from)) {
        return p;
      }
    }
  }
  return NULL;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Select the preferred parent for a DAG.
 *
 * Iterates all parents in the DAG and uses the Objective Function to
 * compare them pairwise.  Sets `dag->preferred_parent`.
 *
 * @param dag  The DAG to select a parent for.
 * @return The selected preferred parent, or NULL.
 */
aodv_rpl_parent_t *
aodv_rpl_select_preferred_parent(aodv_rpl_dag_t *dag)
{
  aodv_rpl_parent_t *p, *best;

  if(dag == NULL || dag->instance == NULL || dag->instance->of == NULL) {
    return NULL;
  }

  best = NULL;
  for(p = nbr_table_head(aodv_rpl_parents); p != NULL;
      p = nbr_table_next(aodv_rpl_parents, p)) {
    if(p->dag != dag) {
      continue;
    }
    if(!aodv_rpl_parent_is_reachable(p)) {
      continue;
    }
    if(dag->instance->of->parent_has_usable_link != NULL &&
       !dag->instance->of->parent_has_usable_link(p)) {
      continue;
    }
    if(best == NULL) {
      best = p;
    } else {
      best = dag->instance->of->best_parent(best, p);
    }
  }

  if(best != dag->preferred_parent) {
    dag->preferred_parent = best;
    if(best != NULL) {
      dag->rank = aodv_rpl_rank_via_parent(best);
      PRINTF("AODV-RPL DAG: New preferred parent ");
      PRINT6ADDR(aodv_rpl_get_parent_ipaddr(best));
      PRINTF(" rank=%u\n", dag->rank);
    }
  }

  return best;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Remove a parent from the neighbour table.
 */
void
aodv_rpl_remove_parent(aodv_rpl_parent_t *parent)
{
  if(parent == NULL) {
    return;
  }

  PRINTF("AODV-RPL DAG: Removing parent ");
  PRINT6ADDR(aodv_rpl_get_parent_ipaddr(parent));
  PRINTF("\n");

  /* If this parent was preferred, clear the reference */
  if(parent->dag != NULL && parent->dag->preferred_parent == parent) {
    parent->dag->preferred_parent = NULL;
    parent->dag->rank = AODV_RPL_INFINITE_RANK;
  }

  nbr_table_remove(aodv_rpl_parents, parent);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Print all known parents (debug).
 */
void
aodv_rpl_print_neighbor_list(void)
{
  aodv_rpl_parent_t *p;
  uip_ipaddr_t *parent_ip;

  PRINTF("AODV-RPL DAG: Neighbor list:\n");
  for(p = nbr_table_head(aodv_rpl_parents); p != NULL;
      p = nbr_table_next(aodv_rpl_parents, p)) {
    parent_ip = aodv_rpl_get_parent_ipaddr(p);
    if(parent_ip != NULL) {
      PRINTF("  ");
      PRINT6ADDR(parent_ip);
      PRINTF(" rank=%u", p->rank);
      if(p->dag != NULL && p->dag->preferred_parent == p) {
        PRINTF(" *preferred*");
      }
      PRINTF("\n");
    }
  }
}

/*---------------------------------------------------------------------------*/
/* ========================  CROSS-DAG LOOKUPS  ============================ */
/*---------------------------------------------------------------------------*/

/**
 * @brief Find a parent in ANY DAG of the given instance.
 * @param instance  The instance to search.
 * @param addr      IPv6 address of the parent.
 * @return Pointer to the parent, or NULL.
 */
aodv_rpl_parent_t *
aodv_rpl_find_parent_any_dag(aodv_rpl_instance_t *instance,
                              const uip_ipaddr_t *addr)
{
  int i;
  aodv_rpl_parent_t *p;

  if(instance == NULL || addr == NULL) {
    return NULL;
  }

  for(i = 0; i < AODV_RPL_MAX_DAG_PER_INSTANCE; i++) {
    if(instance->dag_table[i].used) {
      p = aodv_rpl_find_parent(&instance->dag_table[i],
                                (uip_ipaddr_t *)addr);
      if(p != NULL) {
        return p;
      }
    }
  }
  return NULL;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Look up an Objective Function by its OCP.
 * @param ocp  Objective Code Point to match.
 * @return Pointer to the OF, or NULL.
 *
 * Currently supports OF0 (OCP 0) and MRHOF (OCP 1).
 */

/* OF objects defined in aodv-rpl-of0.c and aodv-rpl-mrhof.c */
extern aodv_rpl_of_t aodv_rpl_of0;
extern aodv_rpl_of_t aodv_rpl_mrhof;

aodv_rpl_of_t *
aodv_rpl_find_of(aodv_rpl_ocp_t ocp)
{
  if(aodv_rpl_of0.ocp == ocp) {
    return &aodv_rpl_of0;
  }
  if(aodv_rpl_mrhof.ocp == ocp) {
    return &aodv_rpl_mrhof;
  }
  PRINTF("AODV-RPL DAG: OF not found for OCP %u\n", ocp);
  return NULL;
}

/*---------------------------------------------------------------------------*/
/* ========================  DIO PROCESSING  =============================== */
/*---------------------------------------------------------------------------*/

/**
 * @brief Process a received DIO and update DAG state.
 *
 * Main DIO processing entry point.  Called from dio_input() in
 * aodv-rpl-icmp6.c after the DIO has been parsed.
 *
 * Updates or creates the corresponding instance/DAG, adds the
 * sender as a parent, and triggers preferred parent selection.
 *
 * @param from  Sender's IPv6 address.
 * @param dio   Parsed DIO structure.
 */
void
aodv_rpl_process_dio(uip_ipaddr_t *from, aodv_rpl_dio_t *dio)
{
  aodv_rpl_instance_t *instance;
  aodv_rpl_dag_t *dag;
  aodv_rpl_parent_t *p;

  if(from == NULL || dio == NULL) {
    return;
  }

  /* Look up or create the instance */
  instance = aodv_rpl_get_instance(dio->instance_id);
  if(instance == NULL) {
    /* Unknown instance — should we join? */
    if(dio->mop == AODV_RPL_MOP_P2P_ROUTE_DISCOVERY) {
      aodv_rpl_join_instance(from, dio);
    }
    return;
  }

  /* Find the DAG within the instance */
  dag = NULL;
  {
    int i;
    for(i = 0; i < AODV_RPL_MAX_DAG_PER_INSTANCE; i++) {
      if(instance->dag_table[i].used &&
         uip_ipaddr_cmp(&instance->dag_table[i].dag_id, &dio->dag_id)) {
        dag = &instance->dag_table[i];
        break;
      }
    }
  }

  if(dag == NULL) {
    /* New DAG within existing instance */
    aodv_rpl_join_dag(from, dio);
    return;
  }

  /* Existing DAG — update from DIO */
  if(dio->version != dag->version) {
    /* Version mismatch — possibly global repair */
    if(aodv_rpl_lollipop_greater_than(dio->version, dag->version)) {
      dag->version = dio->version;
      dag->min_rank = AODV_RPL_INFINITE_RANK;
      if(instance->of != NULL && instance->of->reset != NULL) {
        instance->of->reset(dag);
      }
    }
  }

  /* Add/update the sender as a parent */
  p = aodv_rpl_add_parent(dag, dio, from);
  if(p == NULL) {
    return;
  }

  /* Re-select preferred parent */
  aodv_rpl_select_preferred_parent(dag);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Join a new RPL Instance from a received DIO.
 *
 * Creates a new instance, allocates a DAG, adds the sender as
 * the first parent, and starts Trickle timers.
 *
 * @param from  Sender's IPv6 address.
 * @param dio   Parsed DIO structure.
 */
void
aodv_rpl_join_instance(uip_ipaddr_t *from, aodv_rpl_dio_t *dio)
{
  aodv_rpl_instance_t *instance;
  aodv_rpl_dag_t *dag;

  PRINTF("AODV-RPL DAG: Joining instance %u\n", dio->instance_id);

  instance = aodv_rpl_alloc_instance(dio->instance_id);
  if(instance == NULL) {
    PRINTF("AODV-RPL DAG: Failed to allocate instance\n");
    return;
  }

  /* Apply DIO configuration */
  instance->dio_intdoubl = dio->dag_intdoubl;
  instance->dio_intmin = dio->dag_intmin;
  instance->dio_redundancy = dio->dag_redund;
  instance->max_rankinc = dio->dag_max_rankinc;
  instance->min_hoprankinc = dio->dag_min_hoprankinc;
  instance->default_lifetime = dio->default_lifetime;
  instance->lifetime_unit = dio->lifetime_unit;

  /* Allocate DAG */
  dag = aodv_rpl_alloc_dag(instance, &dio->dag_id);
  if(dag == NULL) {
    aodv_rpl_free_instance(instance);
    return;
  }

  dag->version = dio->version;
  dag->grounded = dio->grounded;
  dag->preference = dio->preference;
  dag->joined = 1;

  /* Copy prefix info */
  if(dio->prefix_info.length > 0) {
    memcpy(&dag->prefix_info, &dio->prefix_info, sizeof(dag->prefix_info));
  }

  instance->current_dag = dag;

  /* Add first parent */
  aodv_rpl_add_parent(dag, dio, from);
  aodv_rpl_select_preferred_parent(dag);

  /* Set default instance if none exists */
  if(aodv_rpl_default_instance == NULL) {
    aodv_rpl_default_instance = instance;
  }

  /* Start Trickle DIO timer */
  aodv_rpl_reset_dio_timer(instance);

  PRINTF("AODV-RPL DAG: Joined DAG ");
  PRINT6ADDR(&dag->dag_id);
  PRINTF(" version=%u rank=%u\n", dag->version, dag->rank);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Join a new DAG within an existing instance.
 *
 * @param from  Sender's IPv6 address.
 * @param dio   Parsed DIO structure.
 */
void
aodv_rpl_join_dag(uip_ipaddr_t *from, aodv_rpl_dio_t *dio)
{
  aodv_rpl_instance_t *instance;
  aodv_rpl_dag_t *dag;

  instance = aodv_rpl_get_instance(dio->instance_id);
  if(instance == NULL) {
    return;
  }

  dag = aodv_rpl_alloc_dag(instance, &dio->dag_id);
  if(dag == NULL) {
    return;
  }

  dag->version = dio->version;
  dag->grounded = dio->grounded;
  dag->preference = dio->preference;
  dag->joined = 1;

  if(dio->prefix_info.length > 0) {
    memcpy(&dag->prefix_info, &dio->prefix_info, sizeof(dag->prefix_info));
  }

  /* Use OF to decide if this is the better DAG */
  if(instance->of != NULL && instance->of->best_dag != NULL &&
     instance->current_dag != NULL) {
    aodv_rpl_dag_t *best = instance->of->best_dag(instance->current_dag, dag);
    if(best == dag) {
      instance->current_dag = dag;
    }
  } else {
    instance->current_dag = dag;
  }

  aodv_rpl_add_parent(dag, dio, from);
  aodv_rpl_select_preferred_parent(dag);

  PRINTF("AODV-RPL DAG: Joined new DAG ");
  PRINT6ADDR(&dag->dag_id);
  PRINTF("\n");
}

/*---------------------------------------------------------------------------*/
/* ========================  ROOT / PREFIX SETUP  ========================== */
/*---------------------------------------------------------------------------*/

/**
 * @brief Create a root DODAG.
 * @param instance_id  RPLInstanceID for the new DODAG.
 * @param dag_id       DODAGID (typically this node's global address).
 * @return The new DAG, or NULL on failure.
 *
 * Allocates or re-uses an instance and a DAG, sets rank to ROOT_RANK,
 * MOP to the configured value, and starts the DIO Trickle timer.
 */
aodv_rpl_dag_t *
aodv_rpl_set_root(uint8_t instance_id, uip_ipaddr_t *dag_id)
{
  aodv_rpl_instance_t *instance;
  aodv_rpl_dag_t *dag;

  instance = aodv_rpl_get_instance(instance_id);
  if(instance == NULL) {
    instance = aodv_rpl_alloc_instance(instance_id);
    if(instance == NULL) {
      PRINTF("AODV-RPL DAG: Failed to allocate instance for root\n");
      return NULL;
    }
  }

  dag = aodv_rpl_alloc_dag(instance, dag_id);
  if(dag == NULL) {
    PRINTF("AODV-RPL DAG: Failed to allocate DAG for root\n");
    return NULL;
  }

  instance->mop = AODV_RPL_MOP_DEFAULT;
  instance->of = aodv_rpl_find_of(AODV_RPL_OF_OCP);
  if(instance->of == NULL) {
    instance->of = &aodv_rpl_of0;   /* fallback to OF0 */
  }
  instance->current_dag = dag;
  instance->dtsn_out = AODV_RPL_LOLLIPOP_INIT;

  /* DIO trickle parameters (defaults, can be overridden) */
  instance->dio_intdoubl = AODV_RPL_DIO_INTERVAL_DOUBLINGS;
  instance->dio_intmin = AODV_RPL_DIO_INTERVAL_MIN;
  instance->dio_redundancy = AODV_RPL_DIO_REDUNDANCY;
  instance->default_lifetime = AODV_RPL_DEFAULT_LIFETIME;
  instance->lifetime_unit = AODV_RPL_DEFAULT_LIFETIME_UNIT;
  instance->max_rankinc = AODV_RPL_MAX_RANKINC;
  instance->min_hoprankinc = AODV_RPL_MIN_HOPRANKINC;

  dag->rank = AODV_RPL_ROOT_RANK(instance);
  dag->min_rank = dag->rank;
  dag->version = AODV_RPL_LOLLIPOP_INIT;
  dag->grounded = 1;  /* root DODAG is always grounded */
  dag->preference = 0;
  dag->joined = 1;

  /* Make this the default instance */
  aodv_rpl_default_instance = instance;

  aodv_rpl_reset_dio_timer(instance);

  PRINTF("AODV-RPL DAG: Set root, instance %u, rank %u\n",
         instance_id, dag->rank);

  return dag;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Set a prefix on a DAG.
 * @param dag     Target DAG.
 * @param prefix  IPv6 prefix address.
 * @param len     Prefix length in bits.
 * @return 1 on success, 0 on failure.
 *
 * Updates the DAG's prefix_info and adds the resulting address
 * to the local IPv6 interface if not already present.
 */
int
aodv_rpl_set_prefix(aodv_rpl_dag_t *dag, uip_ipaddr_t *prefix, unsigned len)
{
  uip_ipaddr_t ipaddr;

  if(dag == NULL || prefix == NULL || len == 0 || len > 128) {
    return 0;
  }

  memcpy(&dag->prefix_info.prefix, prefix, sizeof(uip_ipaddr_t));
  dag->prefix_info.length = len;
  dag->prefix_info.flags = 0;   /* autonomous + on-link default */
  dag->prefix_info.lifetime = 0xFFFFFFFF; /* infinite */

  /* Build a full address from prefix + our IID and add it */
  memcpy(&ipaddr, prefix, sizeof(uip_ipaddr_t));
  uip_ds6_set_addr_iid(&ipaddr, &uip_lladdr);

  if(uip_ds6_addr_lookup(&ipaddr) == NULL) {
    uip_ds6_addr_add(&ipaddr, 0, ADDR_AUTOCONF);
  }

  PRINTF("AODV-RPL DAG: Prefix set, length %u\n", len);
  return 1;
}
/*---------------------------------------------------------------------------*/
