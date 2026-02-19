/**
 * @file aodv-rpl.c
 * @brief AODV-RPL (RFC 9854) — core glue, initialization, and instance management.
 *
 * This file is the main entry point for the AODV-RPL module. It provides:
 * - Protocol initialization (aodv_rpl_init)
 * - Instance table management (alloc, free, get)
 * - P2P route discovery entry point (aodv_rpl_discover_route)
 * - Route table helpers (lookup, add, purge)
 * - Neighbor link callbacks
 * - Operating mode control (mesh/feather/leaf)
 *
 * @note This module is STANDALONE: it MUST NOT depend on core/net/rpl/.
 *       It mirrors ContikiRPL's rpl.c structure for easier maintenance.
 *
 * @see RFC 9854 — "Ad Hoc On-Demand Distance Vector Routing Protocol
 *                  for Low-Power and Lossy Networks (AODV-RPL)"
 * @see RFC 6550 — "RPL: IPv6 Routing Protocol for LLNs"
 * @see RFC 6206 — "The Trickle Algorithm"
 *
 * @author AODV-RPL Project
 * @date   2026-02-17
 */

#include "net/ip/uip.h"
#include "net/ip/tcpip.h"
#include "net/ipv6/uip-ds6.h"
#include "net/ipv6/uip-ds6-nbr.h"
#include "net/ipv6/uip-ds6-route.h"
#include "net/ipv6/uip-icmp6.h"
#include "net/ipv6/multicast/uip-mcast6.h"

#include "net/aodv-rpl/aodv-rpl-private.h"

#define DEBUG DEBUG_NONE
#include "net/ip/uip-debug.h"

#include <limits.h>
#include <string.h>

/*---------------------------------------------------------------------------*/
/* Safety defaults (until you define them globally) */
#ifndef AODV_RPL_WITH_MULTICAST
#define AODV_RPL_WITH_MULTICAST 0
#endif

#ifndef AODV_RPL_WITH_NON_STORING
#define AODV_RPL_WITH_NON_STORING 0
#endif

/* Use AODV_RPL_INFINITE_RANK from aodv-rpl-conf.h */
#ifndef INFINITE_RANK
#define INFINITE_RANK AODV_RPL_INFINITE_RANK
#endif

/* AODV_RPL_ROUTE_INFINITE_LIFETIME is defined in aodv-rpl-conf.h */

#ifndef AODV_RPL_LIFETIME
#define AODV_RPL_LIFETIME(instance, default_lifetime) (default_lifetime)
#endif

/* RPL multicast address (ff02::1a) — may not be defined on all platforms. */
#ifndef uip_create_linklocal_rplnodes_mcast
#define uip_create_linklocal_rplnodes_mcast(a) \
  uip_ip6addr(a, 0xff02, 0, 0, 0, 0, 0, 0, 0x001a)
#endif

/* Forward declaration for functions used here but defined elsewhere. */
aodv_rpl_parent_t *aodv_rpl_find_parent_any_dag(
    aodv_rpl_instance_t *instance, const uip_ipaddr_t *addr);

/*---------------------------------------------------------------------------*/
/* Global AODV-RPL variables (defined in aodv-rpl-dag.c) */
extern aodv_rpl_instance_t aodv_rpl_instance_table[AODV_RPL_MAX_INSTANCES];
extern aodv_rpl_instance_t *aodv_rpl_default_instance;

/** Current operating mode: mesh (default), feather, or leaf. */
static enum aodv_rpl_mode aodv_rpl_mode_state = AODV_RPL_MODE_MESH;

/**
 * Simple local instance-ID allocator.
 * Starts at AODV_RPL_INSTANCE_ID_BASE and increments monotonically.
 * Each call to aodv_rpl_discover_route() consumes one ID.
 */
static uint8_t next_instance_id = AODV_RPL_INSTANCE_ID_BASE;

/*---------------------------------------------------------------------------*/
/**
 * @brief Get this node's global (non-link-local) IPv6 address.
 * @param addr [out] Buffer to store the global address.
 * @return 1 if a global address was found, 0 otherwise.
 * @note Used to determine DAG-ID (= our address) for RREQ-Instance creation.
 */
static int
get_global_addr(uip_ipaddr_t *addr)
{
  int i;
  int state;

  for(i = 0; i < UIP_DS6_ADDR_NB; i++) {
    state = uip_ds6_if.addr_list[i].state;
    if(uip_ds6_if.addr_list[i].isused &&
       (state == ADDR_TENTATIVE || state == ADDR_PREFERRED)) {
      if(!uip_is_addr_linklocal(&uip_ds6_if.addr_list[i].ipaddr)) {
        memcpy(addr, &uip_ds6_if.addr_list[i].ipaddr, sizeof(uip_ipaddr_t));
        return 1;
      }
    }
  }
  return 0;
}
/**
 * @brief Get the current AODV-RPL operating mode.
 * @return Current mode (AODV_RPL_MODE_MESH, AODV_RPL_MODE_FEATHER, or AODV_RPL_MODE_LEAF).
 */
enum aodv_rpl_mode
aodv_rpl_get_mode(void)
{
  return aodv_rpl_mode_state;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Set the AODV-RPL operating mode.
 * @param m New mode to set.
 * @return Previous mode before the change.
 */
enum aodv_rpl_mode
aodv_rpl_set_mode(enum aodv_rpl_mode m)
{
  enum aodv_rpl_mode oldmode = aodv_rpl_mode_state;
  aodv_rpl_mode_state = m;
  return oldmode;
}
/**
 * @brief Get the default AODV-RPL instance.
 * @return Pointer to the default instance, or NULL if none set.
 * @see aodv_rpl_set_root() which sets the default instance.
 */
aodv_rpl_instance_t *
aodv_rpl_get_default_instance(void)
{
  return aodv_rpl_default_instance;
}

/*---------------------------------------------------------------------------*/
/* Instance management (useful now; dag/icmp6/timers will rely on these) */
/**
 * @brief Look up an AODV-RPL instance by its ID.
 *
 * Scans the instance table for an active entry matching @p instance_id.
 *
 * @param instance_id The RPLInstanceID to search for.
 * @return Pointer to the matching instance, or NULL if not found.
 * @see RFC 9854 Section 6.3.3 — RPLInstanceID pairing.
 */
aodv_rpl_instance_t *
aodv_rpl_get_instance(uint8_t instance_id)
{
  aodv_rpl_instance_t *instance, *end;

  for(instance = &aodv_rpl_instance_table[0],
      end = instance + AODV_RPL_MAX_INSTANCES;
      instance < end; ++instance) {
    if(instance->used && instance->instance_id == instance_id) {
      return instance;
    }
  }
  return NULL;
}
/**
 * @brief Allocate a new AODV-RPL instance from the instance table.
 *
 * Finds an unused slot, initializes it with MOP=4 (P2P Route Discovery),
 * the selected Objective Function, default Trickle parameters, and
 * route lifetime defaults.
 *
 * @param instance_id The RPLInstanceID to assign.
 * @return Pointer to the newly allocated instance, or NULL if table is full.
 * @see RFC 9854 Section 6.1 — OrigNode creates a local RPL Instance.
 */
aodv_rpl_instance_t *
aodv_rpl_alloc_instance(uint8_t instance_id)
{
  aodv_rpl_instance_t *instance, *end;

  for(instance = &aodv_rpl_instance_table[0],
      end = instance + AODV_RPL_MAX_INSTANCES;
      instance < end; ++instance) {

    if(instance->used == 0) {
      memset(instance, 0, sizeof(*instance));
      instance->used = 1;
      instance->instance_id = instance_id;

      /* RFC 9854: AODV-RPL uses MOP=4 (P2P Route Discovery) */
      instance->mop = AODV_RPL_MOP;

      /* Trickle defaults from aodv-rpl-conf.h */
      instance->dio_intmin = AODV_RPL_DIO_INTERVAL_MIN;
      instance->dio_intdoubl = AODV_RPL_DIO_INTERVAL_DOUBLINGS;
      instance->dio_redundancy = AODV_RPL_DIO_REDUNDANCY;

      /* Lifetime defaults (route lifetime, independent from L-field) */
      instance->default_lifetime = AODV_RPL_DEFAULT_LIFETIME;
      instance->lifetime_unit = AODV_RPL_DEFAULT_LIFETIME_UNIT;

      /* Objective Function */
      instance->of = aodv_rpl_find_of(AODV_RPL_OF_OCP);
      if(instance->of == NULL) {
        PRINTF("AODV-RPL: ERR - OF not found for OCP %u\n", AODV_RPL_OF_OCP);
      }

      /* Default route pointer */
      instance->def_route = NULL;

#if AODV_RPL_WITH_PROBING
      aodv_rpl_schedule_probing(instance);
#endif

      return instance;
    }
  }

  PRINTF("AODV-RPL: ERR - No space to alloc instance %u\n", instance_id);
  return NULL;
}
/**
 * @brief Free an AODV-RPL instance and all its associated DAGs.
 *
 * Clears DAGs, stops timers, removes routes associated with this instance,
 * and marks the table entry as available.
 *
 * @param instance Pointer to the instance to free.
 * @note Called when L-field lifetime expires or route discovery completes.
 * @see RFC 9854 Section 6.1 — OrigNode MUST leave DODAG when L expires.
 */
void
aodv_rpl_free_instance(aodv_rpl_instance_t *instance)
{
  int i;

  if(instance == NULL || instance->used == 0) {
    return;
  }

  PRINTF("AODV-RPL: Freeing instance %u\n", instance->instance_id);

  /* Free DAGs in this instance (actual freeing logic in aodv-rpl-dag.c) */
  for(i = 0; i < AODV_RPL_MAX_DAG_PER_INSTANCE; i++) {
    if(instance->dag_table[i].used) {
      aodv_rpl_free_dag(&instance->dag_table[i]);
    }
  }

  /* Stop timers (safe even if not started yet) */
  ctimer_stop(&instance->dio_timer);
  ctimer_stop(&instance->dao_timer);
  ctimer_stop(&instance->dao_lifetime_timer);
  ctimer_stop(&instance->unicast_dio_timer);
#if AODV_RPL_WITH_DAO_ACK
  ctimer_stop(&instance->dao_retransmit_timer);
#endif

  /* If some module schedules DAO, cancel it (no-op if you later remove DAO) */
  aodv_rpl_cancel_dao(instance);

  if(instance == aodv_rpl_default_instance) {
    aodv_rpl_default_instance = NULL;
  }

  memset(instance, 0, sizeof(*instance));
}

/*---------------------------------------------------------------------------*/
/* Minimal helpers already declared in aodv-rpl.h */
/**
 * @brief Get any active DAG from the instance table.
 *
 * Returns the first joined DAG found by scanning all instances.
 * Useful for code paths that just need "a DAG" (e.g., rank checks).
 *
 * @return Pointer to the first found joined DAG, or NULL.
 */
aodv_rpl_dag_t *
aodv_rpl_get_any_dag(void)
{
  int i, j;

  for(i = 0; i < AODV_RPL_MAX_INSTANCES; i++) {
    if(aodv_rpl_instance_table[i].used) {
      for(j = 0; j < AODV_RPL_MAX_DAG_PER_INSTANCE; j++) {
        if(aodv_rpl_instance_table[i].dag_table[j].used) {
          return &aodv_rpl_instance_table[i].dag_table[j];
        }
      }
    }
  }
  return NULL;
}

/*---------------------------------------------------------------------------*/
/* Route table helpers */
/**
 * @brief Check if a P2P or DAG route exists to the given destination.
 * @param dest The destination IPv6 address.
 * @return 1 if a route exists, 0 otherwise.
 */
int
aodv_rpl_has_route_to(const uip_ipaddr_t *dest)
{
  return (dest != NULL) && (uip_ds6_route_lookup((uip_ipaddr_t *)dest) != NULL);
}
/**
 * @brief Look up the next hop for a destination address (simple DAG-only).
 *
 * Checks the uip-ds6 DAG route table only. For combined P2P + DAG
 * lookups, use aodv_rpl_route_get_nexthop() from aodv-rpl-route.h.
 *
 * @param dest    The destination IPv6 address.
 * @param nexthop [out] Buffer to store the next-hop address.
 * @return 1 if a next hop was found, 0 otherwise.
 *
 * @note Renamed from aodv_rpl_route_lookup() to avoid a symbol
 *       conflict with the 1-param DAG-lookup function in aodv-rpl-route.c.
 */
#if 0 /* TODO: wire into P2P forwarding path */
static int
aodv_rpl_resolve_nexthop(const uip_ipaddr_t *dest, uip_ipaddr_t *nexthop)
{
  uip_ds6_route_t *r;

  if(dest == NULL || nexthop == NULL) {
    return 0;
  }

  r = uip_ds6_route_lookup((uip_ipaddr_t *)dest);
  if(r == NULL) {
    return 0;
  }

  uip_ipaddr_copy(nexthop, uip_ds6_route_nexthop(r));
  return 1;
}
#endif /* 0 */
/*---------------------------------------------------------------------------*/
/**
 * @brief Route discovery entrypoint - RFC 9854 Section 6.1
 *
 * The OrigNode initiates P2P route discovery by:
 * 1. Allocating a new RPL instance (RREQ-Instance) with a unique ID
 * 2. Creating a temporary DAG rooted at this node (DAG-ID = our address)
 * 3. Sending the first RREQ-DIO via multicast
 * 4. Starting the Trickle timer for retransmission
 *
 * The Trickle timer will continue re-sending RREQ-DIO until either:
 * - An RREP is received (rreq_instance is cleared)
 * - The maximum interval is reached and the timer is suppressed
 *
 * @param target The IPv6 address of the TargNode
 * @return 1 on success, 0 on failure
 */
int
aodv_rpl_discover_route(const uip_ipaddr_t *target)
{
  aodv_rpl_instance_t *instance;
  aodv_rpl_dag_t *dag;
  uip_ipaddr_t myaddr;
  uint8_t instance_id;

  if(target == NULL) {
    PRINTF("AODV-RPL: discover_route error: NULL target\n");
    return 0;
  }

  /* Check if we already have a route to the target */
  if(aodv_rpl_has_route_to(target)) {
    PRINTF("AODV-RPL: Route to target already exists\n");
    return 1;
  }

  /* Get our global address (we become the DODAG root) */
  if(!get_global_addr(&myaddr)) {
    PRINTF("AODV-RPL: No global address - cannot initiate discovery\n");
    return 0;
  }

  /* Allocate a new instance ID for this route discovery */
  instance_id = next_instance_id++;
  PRINTF("AODV-RPL: Starting P2P route discovery, instance_id=%u, target=",
         instance_id);
  PRINT6ADDR(target);
  PRINTF("\n");

  /* Allocate the RREQ-Instance */
  instance = aodv_rpl_alloc_instance(instance_id);
  if(instance == NULL) {
    PRINTF("AODV-RPL: Cannot allocate instance for route discovery\n");
    return 0;
  }

  /* Mark as RREQ-Instance (we are the OrigNode) */
  instance->is_rreq_instance = 1;
  instance->mop = AODV_RPL_MOP_P2P_ROUTE_DISCOVERY;

  /* Store the target for Trickle-driven retransmissions */
  uip_ipaddr_copy(&instance->rreq_target, target);
  instance->rreq_target_seqno = 0;

  /* Create a temporary DAG with ourselves as root (DAG-ID = our address) */
  dag = aodv_rpl_alloc_dag(instance, &myaddr);
  if(dag == NULL) {
    PRINTF("AODV-RPL: Cannot allocate DAG for route discovery\n");
    instance->used = 0;  /* Free the instance */
    return 0;
  }

  /* Set ourselves as root with rank AODV_RPL_ROOT_RANK */
  memcpy(&dag->dag_id, &myaddr, sizeof(myaddr));
  dag->rank = AODV_RPL_ROOT_RANK(instance);
  dag->grounded = 1;
  dag->joined = 1;
  instance->current_dag = dag;

  /* Send the first RREQ-DIO immediately */
  aodv_rpl_rreq_dio_output(instance, target, 0);

  /*
   * RFC 9854: RREQ-DIO transmission is governed by the Trickle algorithm.
   * Reset the Trickle timer to Imin so it starts retransmitting.
   * The handle_dio_timer callback will check rreq_instance and call
   * rreq_dio_output instead of dio_output.
   */
  instance->dio_intcurrent = instance->dio_intmin;
  aodv_rpl_reset_dio_timer(instance);

  PRINTF("AODV-RPL: Route discovery initiated, Trickle started\n");
  return 1;
}

/*---------------------------------------------------------------------------*/
/* Route management functions are in aodv-rpl-route.c */
/**
 * @brief Add a route entry via the uip-ds6 routing table.
 *
 * Creates or updates a routing table entry for the given prefix.
 * Tags the route state with the owning DAG and learned-from flag.
 *
 * @param dag        The DAG owning this route.
 * @param prefix     Destination prefix.
 * @param prefix_len Prefix length in bits (e.g., 128 for host route).
 * @param next_hop   The next-hop address.
 * @return Pointer to the created route, or NULL on failure.
 */
uip_ds6_route_t *
aodv_rpl_add_route(aodv_rpl_dag_t *dag, uip_ipaddr_t *prefix, int prefix_len,
                   uip_ipaddr_t *next_hop)
{
  uip_ds6_route_t *rep;

  if((rep = uip_ds6_route_add(prefix, prefix_len, next_hop)) == NULL) {
    PRINTF("AODV-RPL: No space for more route entries\n");
    return NULL;
  }

  rep->state.dag = (struct rpl_dag *)dag;
  rep->state.lifetime = AODV_RPL_LIFETIME(dag->instance, dag->instance->default_lifetime);

  PRINTF("AODV-RPL: Added a route to ");
  PRINT6ADDR(prefix);
  PRINTF("/%d via ", prefix_len);
  PRINT6ADDR(next_hop);
  PRINTF("\n");

  return rep;
}

/*---------------------------------------------------------------------------*/
/* Neighbor callbacks are in aodv-rpl-route.c */

/**
 * @brief Purge unused or expired DAGs.
 *
 * Iterates all instances and frees DAGs that are no longer joined
 * or have no valid preferred parent.
 */
void
aodv_rpl_purge_dags(void)
{
  aodv_rpl_instance_t *instance;
  aodv_rpl_instance_t *end;
  int i;

  for(instance = &aodv_rpl_instance_table[0],
      end = instance + AODV_RPL_MAX_INSTANCES;
      instance < end; ++instance) {

    if(instance->used) {
      for(i = 0; i < AODV_RPL_MAX_DAG_PER_INSTANCE; i++) {
        if(instance->dag_table[i].used) {
          if(instance->dag_table[i].lifetime == 0) {
            if(!instance->dag_table[i].joined) {
              PRINTF("AODV-RPL: Removing dag ");
              PRINT6ADDR(&instance->dag_table[i].dag_id);
              PRINTF("\n");
              aodv_rpl_free_dag(&instance->dag_table[i]);
            }
          } else {
            instance->dag_table[i].lifetime--;
          }
        }
      }
    }
  }
}

/**
 * @brief Initialize the AODV-RPL subsystem.
 *
 * Must be called once at startup (e.g., from PROCESS_THREAD or main).
 * Sets up the instance table, DAG module, periodic timers, ICMPv6
 * handlers, and joins the all-RPL-nodes multicast group (ff02::1a).
 *
 * @see RFC 9854 Section 6 — Protocol Operation.
 * @see RFC 6550 Section 8 — DIO, DIS, and DAO message handling.
 */
void
aodv_rpl_init(void)
{
  uip_ipaddr_t maddr;

  PRINTF("AODV-RPL: Started (MOP=%u)\n", AODV_RPL_MOP);

  memset(aodv_rpl_instance_table, 0, sizeof(aodv_rpl_instance_table));
  aodv_rpl_default_instance = NULL;

  aodv_rpl_dag_init();
  aodv_rpl_reset_periodic_timer();
  aodv_rpl_icmp6_register_handlers();

  /* Join all-RPL-nodes multicast group (ff02::1a) to receive DIO/DIS */
  uip_create_linklocal_rplnodes_mcast(&maddr);
  uip_ds6_maddr_add(&maddr);

#if AODV_RPL_WITH_NON_STORING
  aodv_rpl_ns_init();
#endif
}

/**
 * @brief Process incoming AODV-RPL packets.
 *
 * Entry point from the uIP stack for received RPL ICMPv6 messages.
 * Dispatches to the appropriate handler based on the ICMPv6 code.
 *
 * @note The actual dispatching is done by UIP_ICMP6_HANDLER registrations
 *       in aodv_rpl_icmp6_register_handlers().
 */
void
uip_aodv_rpl_input(void)
{
#if AODV_RPL_H_MODE == 0
  (void)aodv_rpl_process_srh_header();
#endif
}
