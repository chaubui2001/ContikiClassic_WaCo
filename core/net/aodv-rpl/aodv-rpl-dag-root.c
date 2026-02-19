/**
 * @file aodv-rpl-dag-root.c
 * @brief DAG root (Originator) management for AODV-RPL (RFC 9854).
 *
 * In AODV-RPL the DAG root is the **Originator** — the node that
 * initiates P2P route discovery by creating an RREQ-Instance DODAG
 * and flooding DIO+RREQ messages.  This module handles:
 *
 * - Delayed root creation (grace period to discover existing networks)
 * - Immediate root promotion (for explicitly configured roots)
 * - IPv6 address auto-configuration (RFC 4193 ULA)
 * - Global repair via DODAG version increment
 * - Custom instance-ID and prefix configuration
 *
 * Based on ContikiRPL's rpl-dag-root.c.
 *
 * @see RFC 9854 Section 6.1 — Route Discovery Initiation (OrigNode)
 * @see RFC 6550 Section 8.2 — DAG Root operation
 *
 * @author AODV-RPL Project
 * @date   2026-02-17
 */

#include "contiki.h"
#include "contiki-net.h"

#include "net/aodv-rpl/aodv-rpl.h"
#include "net/aodv-rpl/aodv-rpl-private.h"
#include "net/aodv-rpl/aodv-rpl-dag-root.h"

#include <string.h>

#define DEBUG DEBUG_NONE
#include "net/ip/uip-debug.h"

/*---------------------------------------------------------------------------*/
/** Grace period (in ticks) before autonomously becoming DAG root.
 *  Allows the node to discover an existing DODAG first. */
#define AODV_RPL_DAG_GRACE_PERIOD (CLOCK_SECOND * 20)

/*---------------------------------------------------------------------------*/
/** @name Module state */
/** @{ */
#if (UIP_CONF_MAX_ROUTES != 0)
static struct uip_ds6_notification n;   /**< Default-route notification. */
#endif
static uint8_t to_become_root;          /**< 1 if grace-period root creation pending. */
static struct ctimer c;                 /**< Timer for grace-period callback. */

static uint8_t custom_instance_id = AODV_RPL_DEFAULT_INSTANCE;  /**< Configurable Instance ID. */
static uip_ipaddr_t custom_prefix;      /**< Optional user-supplied prefix. */
static uint8_t custom_prefix_len = 64;  /**< Length of custom_prefix. */
static uint8_t use_custom_prefix = 0;   /**< Non-zero if custom_prefix is set. */
/** @} */

/*---------------------------------------------------------------------------*/
/**
 * @brief Return the DAG-ID (root address) of any joined DAG.
 * @return Pointer to the DAG-ID, or NULL if not joined.
 */
static const uip_ipaddr_t *
dag_root(void)
{
  aodv_rpl_dag_t *dag;

  dag = aodv_rpl_get_any_dag();
  if(dag != NULL) {
    return &dag->dag_id;
  }
  return NULL;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Get this node's preferred global (non-link-local) IPv6 address.
 * @return Pointer to the address, or NULL if none is configured.
 */
static const uip_ipaddr_t *
get_global_address(void)
{
  int i;
  uint8_t state;
  uip_ipaddr_t *ipaddr = NULL;

  for(i = 0; i < UIP_DS6_ADDR_NB; i++) {
    state = uip_ds6_if.addr_list[i].state;
    if(uip_ds6_if.addr_list[i].isused &&
       state == ADDR_PREFERRED &&
       !uip_is_addr_linklocal(&uip_ds6_if.addr_list[i].ipaddr)) {
      ipaddr = &uip_ds6_if.addr_list[i].ipaddr;
    }
  }
  return ipaddr;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Timer callback: attempt to become DAG root.
 * @param ptr  Unused.
 *
 * If no existing network was found (or we are already the root of
 * the only known DODAG), create a DODAG immediately.  If an alien
 * network with valid rank exists, retry after another grace period.
 */
static void
create_dag_callback(void *ptr)
{
  const uip_ipaddr_t *root, *ipaddr;

  root = dag_root();
  ipaddr = get_global_address();

  if(root == NULL || uip_ipaddr_cmp(root, ipaddr)) {
    /* No network found, or we created the existing one - become root */
    if(to_become_root) {
      aodv_rpl_dag_root_init_dag_immediately();
      to_become_root = 0;
    }
  } else {
    aodv_rpl_dag_t *dag;

    dag = aodv_rpl_get_any_dag();

    PRINTF("AODV-RPL: Found a network we did not create\n");
    PRINTF("AODV-RPL: version %d grounded %d preference %d rank %d\n",
           dag->version, dag->grounded,
           dag->preference, dag->rank);

    /* If the network has infinite rank, assume it's broken - become root */
    if(dag->rank == 0xFFFF) {
      if(to_become_root) {
        aodv_rpl_dag_root_init_dag_immediately();
        to_become_root = 0;
      }
    }

    /* Try again after the grace period */
    ctimer_set(&c, AODV_RPL_DAG_GRACE_PERIOD, create_dag_callback, NULL);
  }
}
/*---------------------------------------------------------------------------*/
#if (UIP_CONF_MAX_ROUTES != 0)
/**
 * @brief Notification callback for default-route changes.
 * @param event     UIP_DS6_NOTIFICATION_* event type.
 * @param route     Route address (may be NULL).
 * @param ipaddr    Next-hop address (may be NULL).
 * @param numroutes Current number of routes.
 *
 * When a new default route appears, immediately try the root-creation
 * callback so that this node can become root without waiting for the
 * full grace period.
 */
static void
route_callback(int event, uip_ipaddr_t *route, uip_ipaddr_t *ipaddr,
               int numroutes)
{
  if(event == UIP_DS6_NOTIFICATION_DEFRT_ADD) {
    if(route != NULL && ipaddr != NULL &&
       !uip_is_addr_unspecified(route) &&
       !uip_is_addr_unspecified(ipaddr)) {
      if(to_become_root) {
        ctimer_set(&c, 0, create_dag_callback, NULL);
      }
    }
  }
}
#endif /* (UIP_CONF_MAX_ROUTES != 0) */
/*---------------------------------------------------------------------------*/
/**
 * @brief Configure a global IPv6 address from the link-layer address.
 * @return Pointer to the newly configured address.
 *
 * Uses the default RFC 4193 ULA prefix (UIP_DS6_DEFAULT_PREFIX) and
 * derives the IID from the link-layer address.
 */
static uip_ipaddr_t *
set_global_address(void)
{
  static uip_ipaddr_t ipaddr;
  int i;
  uint8_t state;

  /* Assign a unique local address (RFC4193) */
  uip_ip6addr(&ipaddr, UIP_DS6_DEFAULT_PREFIX, 0, 0, 0, 0, 0, 0, 0);
  uip_ds6_set_addr_iid(&ipaddr, &uip_lladdr);
  uip_ds6_addr_add(&ipaddr, 0, ADDR_AUTOCONF);

  printf("AODV-RPL: IPv6 addresses: ");
  for(i = 0; i < UIP_DS6_ADDR_NB; i++) {
    state = uip_ds6_if.addr_list[i].state;
    if(uip_ds6_if.addr_list[i].isused &&
       (state == ADDR_TENTATIVE || state == ADDR_PREFERRED)) {
      uip_debug_ipaddr_print(&uip_ds6_if.addr_list[i].ipaddr);
      printf("\n");
    }
  }

  return &ipaddr;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief One-time initialisation of the DAG-root module.
 *
 * Configures a global IPv6 address and registers a default-route
 * notification callback.  Safe to call multiple times (idempotent).
 */
void
aodv_rpl_dag_root_init(void)
{
  static uint8_t initialized = 0;

  if(!initialized) {
    to_become_root = 0;
    set_global_address();
#if (UIP_CONF_MAX_ROUTES != 0)
    uip_ds6_notification_add(&n, route_callback);
#endif
    initialized = 1;
    PRINTF("AODV-RPL: DAG root module initialized\n");
  }
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Create a DODAG immediately and become root.
 * @return 0 on success, -1 if DAG creation failed, -2 if no address.
 *
 * Creates an AODV-RPL DODAG with MOP=4 (P2P Route Discovery) using
 * the configured (or default) Instance ID and prefix.  Any existing
 * routes and default route are removed before the new DODAG is set up.
 *
 * @see RFC 9854 Section 6.1
 */
int
aodv_rpl_dag_root_init_dag_immediately(void)
{
  struct uip_ds6_addr *root_if;
  int i;
  uint8_t state;
  uip_ipaddr_t *ipaddr = NULL;

  aodv_rpl_dag_root_init();

  /* Find a preferred global address */
  for(i = 0; i < UIP_DS6_ADDR_NB; i++) {
    state = uip_ds6_if.addr_list[i].state;
    if(uip_ds6_if.addr_list[i].isused &&
       state == ADDR_PREFERRED &&
       !uip_is_addr_linklocal(&uip_ds6_if.addr_list[i].ipaddr)) {
      ipaddr = &uip_ds6_if.addr_list[i].ipaddr;
    }
  }

  if(ipaddr != NULL) {
    root_if = uip_ds6_addr_lookup(ipaddr);
    if(root_if != NULL) {
      aodv_rpl_dag_t *dag;
      uip_ipaddr_t prefix;

      /* Create the AODV-RPL DODAG with MOP=4 (P2P Route Discovery) */
      dag = aodv_rpl_set_root(custom_instance_id, ipaddr);
      
      if(dag == NULL) {
        PRINTF("AODV-RPL: Failed to create DAG\n");
        return -1;
      }

      /* Remove any old routes */
      aodv_rpl_remove_routes(dag);
      
      if(dag->instance != NULL && dag->instance->def_route != NULL) {
        uip_ds6_defrt_rm(dag->instance->def_route);
        dag->instance->def_route = NULL;
      }

      /* Set the prefix */
      if(use_custom_prefix) {
        aodv_rpl_set_prefix(dag, &custom_prefix, custom_prefix_len);
      } else {
        uip_ip6addr(&prefix, UIP_DS6_DEFAULT_PREFIX, 0, 0, 0, 0, 0, 0, 0);
        aodv_rpl_set_prefix(dag, &prefix, 64);
      }

      PRINTF("AODV-RPL: Created new DODAG as root (Originator)\n");
      PRINTF("AODV-RPL: Instance ID: %u, DAG ID: ", custom_instance_id);
      PRINT6ADDR(ipaddr);
      PRINTF("\n");

      return 0;
    } else {
      PRINTF("AODV-RPL: Failed to create DAG - address not found\n");
      return -1;
    }
  } else {
    PRINTF("AODV-RPL: Failed to create DAG - no preferred IP address\n");
    return -2;
  }
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Start the graceful root-creation process.
 *
 * Sends a DIS to discover existing DODAGs, then waits
 * AODV_RPL_DAG_GRACE_PERIOD before calling create_dag_callback().
 * If a DODAG is discovered in time, root creation is suppressed.
 */
void
aodv_rpl_dag_root_init_dag(void)
{
  aodv_rpl_dag_root_init();

  /* Set timer to become root after grace period */
  ctimer_set(&c, AODV_RPL_DAG_GRACE_PERIOD, create_dag_callback, NULL);
  to_become_root = 1;

  /* Send a DIS to discover existing networks */
  aodv_rpl_dis_output(NULL);
  
  PRINTF("AODV-RPL: Initiated DAG root process (grace period %lu sec)\n",
         AODV_RPL_DAG_GRACE_PERIOD / CLOCK_SECOND);
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Check whether this node is the DODAG root.
 * @return 1 if root, 0 otherwise.
 */
int
aodv_rpl_dag_root_is_root(void)
{
  aodv_rpl_instance_t *instance;

  instance = aodv_rpl_get_default_instance();

  if(instance == NULL) {
    return 0;
  }

  if(instance->current_dag &&
     instance->current_dag->rank == AODV_RPL_ROOT_RANK(instance)) {
    return 1;
  }

  return 0;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Return the IPv6 address of the DODAG root.
 * @return Pointer to the DAG-ID address, or NULL if not joined.
 */
const uip_ipaddr_t *
aodv_rpl_dag_root_get_root_ipaddr(void)
{
  aodv_rpl_dag_t *dag;

  dag = aodv_rpl_get_any_dag();
  if(dag != NULL) {
    return &dag->dag_id;
  }
  return NULL;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Trigger a global repair at the DAG root.
 * @return 1 if successful, 0 if this node is not the root.
 *
 * Increments the DODAG Version and DTSN, then resets the Trickle
 * timer so that the updated DIO is flooded immediately.
 *
 * @see RFC 6550 Section 8.2.2.3 — Global repair
 */
int
aodv_rpl_dag_root_repair(void)
{
  aodv_rpl_instance_t *instance;

  instance = aodv_rpl_get_default_instance();

  if(instance == NULL ||
     instance->current_dag == NULL ||
     instance->current_dag->rank != AODV_RPL_ROOT_RANK(instance)) {
    PRINTF("AODV-RPL: repair triggered but not root\n");
    return 0;
  }

  /* Increment version number to trigger global repair */
  AODV_RPL_LOLLIPOP_INCREMENT(instance->current_dag->version);
  AODV_RPL_LOLLIPOP_INCREMENT(instance->dtsn_out);
  
  PRINTF("AODV-RPL: Initiating global repair (version=%d)\n",
         instance->current_dag->version);
  
  aodv_rpl_reset_dio_timer(instance);
  
  return 1;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Set a custom RPL Instance ID for root creation.
 * @param instance_id  The Instance ID to use (0–255).
 *
 * Must be called before aodv_rpl_dag_root_init_dag() or
 * aodv_rpl_dag_root_init_dag_immediately().
 */
void
aodv_rpl_dag_root_set_instance_id(uint8_t instance_id)
{
  custom_instance_id = instance_id;
  PRINTF("AODV-RPL: Custom instance ID set to %u\n", instance_id);
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Set a custom IPv6 prefix for the DODAG.
 * @param prefix      Pointer to the prefix address (not NULL).
 * @param prefix_len  Prefix length in bits (1–128).
 *
 * Must be called before root creation.
 */
void
aodv_rpl_dag_root_set_prefix(uip_ipaddr_t *prefix, uint8_t prefix_len)
{
  if(prefix != NULL && prefix_len > 0 && prefix_len <= 128) {
    memcpy(&custom_prefix, prefix, sizeof(uip_ipaddr_t));
    custom_prefix_len = prefix_len;
    use_custom_prefix = 1;
    PRINTF("AODV-RPL: Custom prefix set, length %u\n", prefix_len);
  }
}
/*---------------------------------------------------------------------------*/
