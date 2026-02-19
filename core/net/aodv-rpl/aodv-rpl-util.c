/**
 * @file aodv-rpl-util.c
 * @brief Utility functions for AODV-RPL (RFC 9854).
 *
 * Provides reusable helpers grouped into several categories:
 *
 * | Category          | Functions                              |
 * |-------------------|----------------------------------------|
 * | Sequence numbers  | compare, is_newer, increment           |
 * | Lollipop counters | greater_than, increment (RFC 6550 §7)  |
 * | Address helpers   | is_in_dodag, is_root, get_global_addr, |
 * |                   | global_to_linklocal, same_prefix       |
 * | Metric helpers    | calc_path_metric, rank_to_etx,         |
 * |                   | metric_is_acceptable                   |
 * | Timer helpers     | lifetime_to_seconds, get_jitter,       |
 * |                   | calc_trickle_interval                  |
 * | Statistics        | stats_reset, stats_print               |
 * | DAG queries       | is_root, get_rank, is_grounded,        |
 * |                   | get_version, get_instance_id           |
 * | Debug / print     | print_ipaddr, print_lladdr,            |
 * |                   | print_routes, print_neighbors          |
 *
 * @see RFC 9854
 * @see RFC 6550 Section 7.2 — Lollipop counter semantics
 *
 * @author AODV-RPL Project
 * @date   2026-02-17
 */

#include "net/aodv-rpl/aodv-rpl.h"
#include "net/aodv-rpl/aodv-rpl-private.h"
#include "net/aodv-rpl/aodv-rpl-util.h"
#include "net/aodv-rpl/aodv-rpl-route.h"
#include "net/ipv6/uip-ds6.h"
#include "net/link-stats.h"
#include "lib/random.h"

#define DEBUG DEBUG_NONE
#include "net/ip/uip-debug.h"

#include <string.h>

/*---------------------------------------------------------------------------*/
#if AODV_RPL_CONF_STATS
/** Global protocol statistics counters. */
aodv_rpl_stats_t aodv_rpl_stats;
#endif

/*---------------------------------------------------------------------------*/
/** @name Sequence Number Utilities */
/** @{ */
/*---------------------------------------------------------------------------*/
/**
 * @brief Compare two 16-bit sequence numbers with wrap-around.
 * @param seqno1  First sequence number.
 * @param seqno2  Second sequence number.
 * @return Positive if seqno1 > seqno2, negative if less, 0 if equal.
 */
int
aodv_rpl_seqno_compare(uint16_t seqno1, uint16_t seqno2)
{
  /* Use signed difference for circular comparison */
  int16_t diff = (int16_t)(seqno1 - seqno2);
  return diff;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Check if seqno1 is strictly newer than seqno2.
 * @param seqno1  Candidate newer sequence number.
 * @param seqno2  Reference sequence number.
 * @return Non-zero if seqno1 is newer.
 */
int
aodv_rpl_seqno_is_newer(uint16_t seqno1, uint16_t seqno2)
{
  return aodv_rpl_seqno_compare(seqno1, seqno2) > 0;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Increment a 16-bit sequence number in place.
 * @param[in,out] seqno  Pointer to the sequence number (not NULL).
 */
void
aodv_rpl_seqno_increment(uint16_t *seqno)
{
  if(seqno != NULL) {
    (*seqno)++;
    /* Handle wrap-around (0 is valid) */
  }
}
/** @} */

/*---------------------------------------------------------------------------*/
/** @name Lollipop Sequence Counter Utilities (RFC 6550 Section 7.2) */
/** @{ */
/*---------------------------------------------------------------------------*/
/**
 * @brief Lollipop comparison — is @p a greater than @p b?
 * @param a  First counter value.
 * @param b  Second counter value.
 * @return Non-zero if @p a is greater.
 *
 * The lollipop counter has two regions:
 * - **Linear** (0–127): increases monotonically after initialisation.
 * - **Circular** (128–255): wraps using modular arithmetic.
 * A value in the circular region is always considered newer than one
 * in the linear region.
 */
int
aodv_rpl_lollipop_greater_than(uint8_t a, uint8_t b)
{
  /* Both in circular region */
  if(a >= AODV_RPL_LOLLIPOP_CIRCULAR_REGION &&
     b >= AODV_RPL_LOLLIPOP_CIRCULAR_REGION) {
    int diff = (int8_t)(a - b);
    return diff > 0;
  }
  
  /* Both in linear region */
  if(a < AODV_RPL_LOLLIPOP_CIRCULAR_REGION &&
     b < AODV_RPL_LOLLIPOP_CIRCULAR_REGION) {
    return a > b;
  }
  
  /* One in each region - circular is always newer than linear */
  if(a >= AODV_RPL_LOLLIPOP_CIRCULAR_REGION) {
    return 1;
  }
  
  return 0;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Increment a lollipop counter, handling region transitions.
 * @param[in,out] counter  Pointer to the counter (not NULL).
 *
 * In the circular region (≥ 128), wraps from 0xFF back to 128.
 * In the linear region (< 128), transitions to circular at 128.
 */
void
aodv_rpl_lollipop_increment(uint8_t *counter)
{
  if(counter == NULL) {
    return;
  }
  
  if(*counter >= AODV_RPL_LOLLIPOP_CIRCULAR_REGION) {
    /* In circular region - wrap around */
    if(*counter == 0xFF) {
      *counter = AODV_RPL_LOLLIPOP_CIRCULAR_REGION;
    } else {
      (*counter)++;
    }
  } else {
    /* In linear region */
    (*counter)++;
    if(*counter == AODV_RPL_LOLLIPOP_CIRCULAR_REGION) {
      /* Transition to circular region complete */
    }
  }
}
/** @} */

/*---------------------------------------------------------------------------*/
/** @name Address Utilities */
/** @{ */
/*---------------------------------------------------------------------------*/
/**
 * @brief Check if an address belongs to this node's DODAG.
 * @param addr  IPv6 address to check.
 * @return Non-zero if the address shares the DAG prefix.
 */
int
aodv_rpl_addr_is_in_dodag(const uip_ipaddr_t *addr)
{
  aodv_rpl_dag_t *dag;
  
  if(addr == NULL) {
    return 0;
  }
  
  dag = aodv_rpl_get_any_dag();
  if(dag == NULL) {
    return 0;
  }
  
  /* Check if address shares prefix with DAG ID */
  return aodv_rpl_addr_same_prefix(addr, &dag->dag_id, dag->prefix_info.length);
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Check if an address matches the DODAG root (DAG-ID).
 * @param addr  IPv6 address to check.
 * @return Non-zero if the address equals the DAG-ID.
 */
int
aodv_rpl_addr_is_root(const uip_ipaddr_t *addr)
{
  aodv_rpl_dag_t *dag;
  
  if(addr == NULL) {
    return 0;
  }
  
  dag = aodv_rpl_get_any_dag();
  if(dag == NULL) {
    return 0;
  }
  
  return uip_ipaddr_cmp(addr, &dag->dag_id);
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Get this node's preferred global (non-link-local) IPv6 address.
 * @param[out] addr  Buffer to receive the address.
 * @return 1 if found, 0 otherwise.
 */
int
aodv_rpl_get_global_addr(uip_ipaddr_t *addr)
{
  int i;
  uint8_t state;
  
  if(addr == NULL) {
    return 0;
  }
  
  for(i = 0; i < UIP_DS6_ADDR_NB; i++) {
    state = uip_ds6_if.addr_list[i].state;
    if(uip_ds6_if.addr_list[i].isused &&
       state == ADDR_PREFERRED &&
       !uip_is_addr_linklocal(&uip_ds6_if.addr_list[i].ipaddr)) {
      uip_ipaddr_copy(addr, &uip_ds6_if.addr_list[i].ipaddr);
      return 1;
    }
  }
  return 0;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Convert a global IPv6 address to its link-local equivalent.
 * @param[out] ll_addr      Buffer for the link-local address.
 * @param      global_addr  Source global address.
 *
 * Copies the address and replaces the prefix with fe80::/10.
 */
void
aodv_rpl_global_to_linklocal(uip_ipaddr_t *ll_addr,
                              const uip_ipaddr_t *global_addr)
{
  if(ll_addr == NULL || global_addr == NULL) {
    return;
  }
  
  /* Copy address and set link-local prefix */
  uip_ipaddr_copy(ll_addr, global_addr);
  uip_create_linklocal_prefix(ll_addr);
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Compare two IPv6 addresses on a given prefix length.
 * @param addr1      First address.
 * @param addr2      Second address.
 * @param prefix_len Number of bits to compare (1–128).
 * @return Non-zero if the prefixes match.
 */
int
aodv_rpl_addr_same_prefix(const uip_ipaddr_t *addr1,
                           const uip_ipaddr_t *addr2,
                           int prefix_len)
{
  int full_bytes;
  int remaining_bits;
  uint8_t mask;
  
  if(addr1 == NULL || addr2 == NULL || prefix_len <= 0) {
    return 0;
  }
  
  if(prefix_len > 128) {
    prefix_len = 128;
  }
  
  full_bytes = prefix_len / 8;
  remaining_bits = prefix_len % 8;
  
  /* Compare full bytes */
  if(full_bytes > 0 && memcmp(addr1, addr2, full_bytes) != 0) {
    return 0;
  }
  
  /* Compare remaining bits */
  if(remaining_bits > 0) {
    mask = 0xFF << (8 - remaining_bits);
    if((((uint8_t *)addr1)[full_bytes] & mask) !=
       (((uint8_t *)addr2)[full_bytes] & mask)) {
      return 0;
    }
  }
  
  return 1;
}
/** @} */

/*---------------------------------------------------------------------------*/
/** @name Metric Utilities */
/** @{ */
/*---------------------------------------------------------------------------*/
/**
 * @brief Add two path metrics with saturation at 0xFFFF.
 * @param etx1  First ETX value.
 * @param etx2  Second ETX value.
 * @return Clamped sum.
 */
uint16_t
aodv_rpl_calc_path_metric(uint16_t etx1, uint16_t etx2)
{
  uint32_t sum = (uint32_t)etx1 + (uint32_t)etx2;
  return (sum > 0xFFFF) ? 0xFFFF : (uint16_t)sum;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Convert a DAG rank to an ETX value.
 * @param rank            The rank to convert.
 * @param min_hoprankinc  MinHopRankIncrease of the instance.
 * @return Approximate ETX in fixed-point (× LINK_STATS_ETX_DIVISOR).
 */
uint16_t
aodv_rpl_rank_to_etx(aodv_rpl_rank_t rank, uint16_t min_hoprankinc)
{
  if(min_hoprankinc == 0) {
    return rank;
  }
  return rank / min_hoprankinc * LINK_STATS_ETX_DIVISOR;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Check if a metric value is within the acceptable range.
 * @param metric      Current metric value.
 * @param max_metric  Maximum acceptable value.
 * @return Non-zero if acceptable.
 */
int
aodv_rpl_metric_is_acceptable(uint16_t metric, uint16_t max_metric)
{
  return metric <= max_metric;
}
/** @} */

/*---------------------------------------------------------------------------*/
/** @name Timer Utilities */
/** @{ */
/*---------------------------------------------------------------------------*/
/**
 * @brief Convert an RPL lifetime value to seconds.
 * @param lifetime       Lifetime field value.
 * @param lifetime_unit  Lifetime unit in seconds.
 * @return Lifetime in seconds (lifetime × lifetime_unit).
 */
uint32_t
aodv_rpl_lifetime_to_seconds(uint8_t lifetime, uint16_t lifetime_unit)
{
  return (uint32_t)lifetime * (uint32_t)lifetime_unit;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Return a random jitter value in [0, max_delay).
 * @param max_delay  Upper bound for the jitter (in clock ticks).
 * @return Random jitter value, or 0 if max_delay is 0.
 */
clock_time_t
aodv_rpl_get_jitter(clock_time_t max_delay)
{
  if(max_delay == 0) {
    return 0;
  }
  return random_rand() % max_delay;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Compute a Trickle timer interval in clock ticks.
 * @param imin       Trickle I_min exponent (interval = 2^imin ms).
 * @param idoubling  Maximum number of doublings.
 * @param icurrent   Current doubling count.
 * @return Interval in clock ticks.
 *
 * Caps the exponent at 20 to prevent 32-bit overflow.
 */
clock_time_t
aodv_rpl_calc_trickle_interval(uint8_t imin, uint8_t idoubling, uint8_t icurrent)
{
  clock_time_t interval;
  
  /* Base interval: 2^imin milliseconds */
  interval = (1UL << imin);
  
  /* Current interval: base * 2^icurrent */
  if(icurrent > 0) {
    if(icurrent > 20) {
      icurrent = 20; /* Prevent overflow */
    }
    interval = interval << icurrent;
  }
  
  /* Convert to clock ticks */
  return (interval * CLOCK_SECOND) / 1000;
}
/** @} */

/*---------------------------------------------------------------------------*/
/** @name Debug and Statistics */
/** @{ */
/*---------------------------------------------------------------------------*/
/**
 * @brief Reset all protocol statistics counters to zero.
 *
 * Only effective when AODV_RPL_CONF_STATS is enabled.
 */
void
aodv_rpl_stats_reset(void)
{
#if AODV_RPL_CONF_STATS
  memset(&aodv_rpl_stats, 0, sizeof(aodv_rpl_stats));
  PRINTF("AODV-RPL Util: Stats reset\n");
#endif
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Print all protocol statistics to stdout.
 *
 * Outputs DIO/DAO/DIS/RREQ/RREP send/receive counts, route
 * additions/removals, parent switches, loop detections, and
 * forwarding errors.  Only effective when AODV_RPL_CONF_STATS is
 * enabled.
 */
void
aodv_rpl_stats_print(void)
{
#if AODV_RPL_CONF_STATS
  printf("AODV-RPL Statistics:\n");
  printf("  DIO sent/recv: %u/%u\n", aodv_rpl_stats.dio_sent, 
         aodv_rpl_stats.dio_recv);
  printf("  DAO sent/recv: %u/%u\n", aodv_rpl_stats.dao_sent, 
         aodv_rpl_stats.dao_recv);
  printf("  DIS sent/recv: %u/%u\n", aodv_rpl_stats.dis_sent, 
         aodv_rpl_stats.dis_recv);
  printf("  RREQ sent/recv: %u/%u\n", aodv_rpl_stats.rreq_sent, 
         aodv_rpl_stats.rreq_recv);
  printf("  RREP sent/recv: %u/%u\n", aodv_rpl_stats.rrep_sent, 
         aodv_rpl_stats.rrep_recv);
  printf("  Routes added/removed: %u/%u\n", aodv_rpl_stats.routes_added,
         aodv_rpl_stats.routes_removed);
  printf("  Parent switches: %u\n", aodv_rpl_stats.parent_switches);
  printf("  Loops detected: %u\n", aodv_rpl_stats.loop_detected);
  printf("  Forward errors: %u\n", aodv_rpl_stats.forward_errors);
#endif
}
/** @} */

/*---------------------------------------------------------------------------*/
/** @name DAG / Instance Convenience Queries */
/** @{ */
/*---------------------------------------------------------------------------*/
/**
 * @brief Check if this node is the DODAG root of the default instance.
 * @return Non-zero if root.
 */
int
aodv_rpl_is_root(void)
{
  aodv_rpl_instance_t *instance;
  
  instance = aodv_rpl_get_default_instance();
  if(instance == NULL || instance->current_dag == NULL) {
    return 0;
  }
  
  return instance->current_dag->rank == AODV_RPL_ROOT_RANK(instance);
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Return this node's current DAG rank.
 * @return Rank, or 0xFFFF (INFINITE_RANK) if not joined.
 */
aodv_rpl_rank_t
aodv_rpl_get_rank(void)
{
  aodv_rpl_instance_t *instance;
  
  instance = aodv_rpl_get_default_instance();
  if(instance == NULL || instance->current_dag == NULL) {
    return 0xFFFF; /* INFINITE_RANK */
  }
  
  return instance->current_dag->rank;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Check if the current DODAG is grounded.
 * @return Non-zero if grounded.
 */
int
aodv_rpl_is_grounded(void)
{
  aodv_rpl_instance_t *instance;
  
  instance = aodv_rpl_get_default_instance();
  if(instance == NULL || instance->current_dag == NULL) {
    return 0;
  }
  
  return instance->current_dag->grounded;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Get the current DODAG version number.
 * @return Version, or 0 if not joined.
 */
uint8_t
aodv_rpl_get_version(void)
{
  aodv_rpl_instance_t *instance;
  
  instance = aodv_rpl_get_default_instance();
  if(instance == NULL || instance->current_dag == NULL) {
    return 0;
  }
  
  return instance->current_dag->version;
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Get the default RPL Instance ID.
 * @return Instance ID, or 0 if not joined.
 */
uint8_t
aodv_rpl_get_instance_id(void)
{
  aodv_rpl_instance_t *instance;
  
  instance = aodv_rpl_get_default_instance();
  if(instance == NULL) {
    return 0;
  }
  
  return instance->instance_id;
}
/** @} */

/*---------------------------------------------------------------------------*/
/** @name Print / Debug Utilities */
/** @{ */
/*---------------------------------------------------------------------------*/
/**
 * @brief Print an IPv6 address to stdout in expanded hex notation.
 * @param addr  Address to print (may be NULL → prints "(null)").
 */
void
aodv_rpl_print_ipaddr(const uip_ipaddr_t *addr)
{
  if(addr == NULL) {
    printf("(null)");
    return;
  }
  
  printf("%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x",
         addr->u8[0], addr->u8[1], addr->u8[2], addr->u8[3],
         addr->u8[4], addr->u8[5], addr->u8[6], addr->u8[7],
         addr->u8[8], addr->u8[9], addr->u8[10], addr->u8[11],
         addr->u8[12], addr->u8[13], addr->u8[14], addr->u8[15]);
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Print a link-layer address to stdout.
 * @param lladdr  Address to print (may be NULL → prints "(null)").
 */
void
aodv_rpl_print_lladdr(const uip_lladdr_t *lladdr)
{
  int i;
  
  if(lladdr == NULL) {
    printf("(null)");
    return;
  }
  
  for(i = 0; i < UIP_LLADDR_LEN; i++) {
    printf("%02x", lladdr->addr[i]);
    if(i < UIP_LLADDR_LEN - 1) {
      printf(":");
    }
  }
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Dump all DAG and P2P routes to stdout.
 *
 * Enumerates uip-ds6 routes (DAG) followed by the AODV-RPL P2P
 * route pool, printing destination, next-hop, hop count, sequence
 * number, and remaining lifetime for each entry.
 */
void
aodv_rpl_print_routes(void)
{
  uip_ds6_route_t *route;
  aodv_rpl_p2p_route_t *p2p_route;
  
  printf("AODV-RPL Routing Table:\n");
  
  /* DAG routes */
  printf("  DAG Routes:\n");
  route = uip_ds6_route_head();
  while(route != NULL) {
    printf("    ");
    aodv_rpl_print_ipaddr(&route->ipaddr);
    printf(" -> ");
    aodv_rpl_print_ipaddr(uip_ds6_route_nexthop(route));
    printf(" (lifetime=%lu)\n", (unsigned long)route->state.lifetime);
    route = uip_ds6_route_next(route);
  }
  
  /* P2P routes */
  printf("  P2P Routes:\n");
  p2p_route = aodv_rpl_p2p_route_head();
  while(p2p_route != NULL) {
    printf("    ");
    aodv_rpl_print_ipaddr(&p2p_route->dest);
    printf(" -> ");
    aodv_rpl_print_ipaddr(&p2p_route->next_hop);
    printf(" (hops=%u, seqno=%u, lifetime=%lu)\n",
           p2p_route->hop_count, p2p_route->seqno,
           (unsigned long)p2p_route->lifetime);
    p2p_route = aodv_rpl_p2p_route_next(p2p_route);
  }
}
/*---------------------------------------------------------------------------*/
/**
 * @brief Dump all RPL parent neighbors to stdout.
 *
 * Lists each parent's IPv6 address and rank, marking the preferred
 * parent with "[PREFERRED]".
 */
void
aodv_rpl_print_neighbors(void)
{
  aodv_rpl_parent_t *parent;
  aodv_rpl_instance_t *instance;
  
  instance = aodv_rpl_get_default_instance();
  if(instance == NULL || instance->current_dag == NULL) {
    printf("AODV-RPL: No instance\n");
    return;
  }
  
  printf("AODV-RPL Neighbors (DAG rank=%u):\n", instance->current_dag->rank);
  
  parent = nbr_table_head(aodv_rpl_parents);
  while(parent != NULL) {
    const uip_ipaddr_t *addr = aodv_rpl_get_parent_ipaddr(parent);
    printf("  ");
    if(addr != NULL) {
      aodv_rpl_print_ipaddr(addr);
    }
    printf(" rank=%u", parent->rank);
    if(parent == instance->current_dag->preferred_parent) {
      printf(" [PREFERRED]");
    }
    printf("\n");
    parent = nbr_table_next(aodv_rpl_parents, parent);
  }
}
/** @} */
/*---------------------------------------------------------------------------*/
