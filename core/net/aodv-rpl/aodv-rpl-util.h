/**
 * @file aodv-rpl-util.h
 * @brief Utility function declarations for AODV-RPL (RFC 9854).
 *
 * Groups of helpers:
 * - **Sequence numbers** — circular 16-bit compare / increment
 * - **Lollipop counters** — RFC 6550 §7.2 semantics
 * - **Address utilities** — DODAG membership, root check, prefix match
 * - **Metrics** — path cost, rank↔ETX conversion, acceptability
 * - **Timers** — lifetime conversion, jitter, Trickle interval
 * - **Statistics** — conditional `aodv_rpl_stats_t` counters
 * - **DAG queries** — is_root, get_rank, is_grounded, version, ID
 * - **Debug** — print helpers for IPv6, LL, routes, neighbors
 *
 * @see aodv-rpl-util.c for the implementation.
 *
 * @author AODV-RPL Project
 * @date   2026-02-17
 */

#ifndef AODV_RPL_UTIL_H
#define AODV_RPL_UTIL_H

#include "net/ip/uip.h"
#include "net/aodv-rpl/aodv-rpl.h"

/*---------------------------------------------------------------------------*/
/* Sequence Number Utilities (RFC 9854 style) */

/**
 * @brief Compare two sequence numbers using AODV circular sequence space
 * @param seqno1 First sequence number
 * @param seqno2 Second sequence number
 * @return Positive if seqno1 > seqno2, negative if seqno1 < seqno2, 0 if equal
 *
 * Uses signed comparison in 16-bit circular sequence space.
 */
int aodv_rpl_seqno_compare(uint16_t seqno1, uint16_t seqno2);

/**
 * @brief Check if seqno1 is newer than seqno2
 * @param seqno1 First sequence number
 * @param seqno2 Second sequence number
 * @return 1 if seqno1 is newer, 0 otherwise
 */
int aodv_rpl_seqno_is_newer(uint16_t seqno1, uint16_t seqno2);

/**
 * @brief Increment sequence number (handling wrap-around)
 * @param seqno Pointer to sequence number to increment
 */
void aodv_rpl_seqno_increment(uint16_t *seqno);

/*---------------------------------------------------------------------------*/
/* Lollipop Sequence Counter Utilities (RFC 6550) */

/**
 * @brief Compare two lollipop counters
 * @param a First lollipop value
 * @param b Second lollipop value
 * @return 1 if a > b, 0 otherwise
 */
int aodv_rpl_lollipop_greater_than(uint8_t a, uint8_t b);

/**
 * @brief Increment a lollipop counter
 * @param counter Pointer to counter to increment
 */
void aodv_rpl_lollipop_increment(uint8_t *counter);

/*---------------------------------------------------------------------------*/
/* Address Utilities */

/**
 * @brief Check if address is in our DODAG
 * @param addr Address to check
 * @return 1 if in DODAG, 0 otherwise
 */
int aodv_rpl_addr_is_in_dodag(const uip_ipaddr_t *addr);

/**
 * @brief Check if address is the root
 * @param addr Address to check
 * @return 1 if root, 0 otherwise
 */
int aodv_rpl_addr_is_root(const uip_ipaddr_t *addr);

/**
 * @brief Get our own global IPv6 address (DODAG prefix)
 * @param addr Output buffer for address
 * @return 1 if found, 0 otherwise
 */
int aodv_rpl_get_global_addr(uip_ipaddr_t *addr);

/**
 * @brief Create link-local address from global address
 * @param ll_addr Output link-local address
 * @param global_addr Input global address
 */
void aodv_rpl_global_to_linklocal(uip_ipaddr_t *ll_addr,
                                   const uip_ipaddr_t *global_addr);

/**
 * @brief Check if two addresses have the same prefix
 * @param addr1 First address
 * @param addr2 Second address
 * @param prefix_len Prefix length in bits
 * @return 1 if same prefix, 0 otherwise
 */
int aodv_rpl_addr_same_prefix(const uip_ipaddr_t *addr1,
                               const uip_ipaddr_t *addr2,
                               int prefix_len);

/*---------------------------------------------------------------------------*/
/* Metric Utilities */

/**
 * @brief Calculate path metric from ETX values
 * @param etx1 First ETX value
 * @param etx2 Second ETX value
 * @return Combined metric (capped at 0xFFFF)
 */
uint16_t aodv_rpl_calc_path_metric(uint16_t etx1, uint16_t etx2);

/**
 * @brief Convert rank to ETX metric
 * @param rank Rank value
 * @param min_hoprankinc Minimum hop rank increase
 * @return Estimated ETX
 */
uint16_t aodv_rpl_rank_to_etx(aodv_rpl_rank_t rank, uint16_t min_hoprankinc);

/**
 * @brief Check if path metric is acceptable
 * @param metric Path metric
 * @param max_metric Maximum acceptable metric
 * @return 1 if acceptable, 0 otherwise
 */
int aodv_rpl_metric_is_acceptable(uint16_t metric, uint16_t max_metric);

/*---------------------------------------------------------------------------*/
/* Timer Utilities */

/**
 * @brief Convert lifetime value to seconds
 * @param lifetime Lifetime value
 * @param lifetime_unit Lifetime unit in seconds
 * @return Lifetime in seconds
 */
uint32_t aodv_rpl_lifetime_to_seconds(uint8_t lifetime, uint16_t lifetime_unit);

/**
 * @brief Get random delay for transmission (jitter)
 * @param max_delay Maximum delay in clock ticks
 * @return Random delay value
 */
clock_time_t aodv_rpl_get_jitter(clock_time_t max_delay);

/**
 * @brief Calculate Trickle timer interval
 * @param imin Minimum interval (log2)
 * @param idoubling Number of doublings
 * @param icurrent Current interval index
 * @return Interval in clock ticks
 */
clock_time_t aodv_rpl_calc_trickle_interval(uint8_t imin, uint8_t idoubling,
                                             uint8_t icurrent);

/*---------------------------------------------------------------------------*/
/* Debug and Statistics */

#if AODV_RPL_CONF_STATS
/**
 * AODV-RPL Statistics structure
 */
typedef struct aodv_rpl_stats {
  uint16_t dio_sent;
  uint16_t dio_recv;
  uint16_t dao_sent;
  uint16_t dao_recv;
  uint16_t dis_sent;
  uint16_t dis_recv;
  uint16_t rreq_sent;
  uint16_t rreq_recv;
  uint16_t rrep_sent;
  uint16_t rrep_recv;
  uint16_t rerr_sent;
  uint16_t rerr_recv;
  uint16_t routes_added;
  uint16_t routes_removed;
  uint16_t parent_switches;
  uint16_t loop_detected;
  uint16_t forward_errors;
  uint16_t rank_errors;
} aodv_rpl_stats_t;

extern aodv_rpl_stats_t aodv_rpl_stats;

#define AODV_RPL_STAT(x) (x)
#else
#define AODV_RPL_STAT(x)
#endif /* AODV_RPL_CONF_STATS */

/**
 * @brief Reset statistics
 */
void aodv_rpl_stats_reset(void);

/**
 * @brief Print statistics (debug)
 */
void aodv_rpl_stats_print(void);

/*---------------------------------------------------------------------------*/
/* DAG/Instance Utilities */

/**
 * @brief Check if we are the DAG root
 * @return 1 if root, 0 otherwise
 */
int aodv_rpl_is_root(void);

/**
 * @brief Get current rank
 * @return Current rank, or INFINITE_RANK if not joined
 */
aodv_rpl_rank_t aodv_rpl_get_rank(void);

/**
 * @brief Check if DAG is grounded
 * @return 1 if grounded, 0 otherwise
 */
int aodv_rpl_is_grounded(void);

/**
 * @brief Get current DAG version
 * @return DAG version, or 0 if not joined
 */
uint8_t aodv_rpl_get_version(void);

/**
 * @brief Get current instance ID
 * @return Instance ID, or 0 if not joined
 */
uint8_t aodv_rpl_get_instance_id(void);

/*---------------------------------------------------------------------------*/
/* Print Utilities (Debug) */

/**
 * @brief Print IPv6 address to console
 * @param addr Address to print
 */
void aodv_rpl_print_ipaddr(const uip_ipaddr_t *addr);

/**
 * @brief Print link-layer address to console
 * @param lladdr Link-layer address to print
 */
void aodv_rpl_print_lladdr(const uip_lladdr_t *lladdr);

/**
 * @brief Print routing table
 */
void aodv_rpl_print_routes(void);

/**
 * @brief Print neighbor/parent information
 */
void aodv_rpl_print_neighbors(void);

#endif /* AODV_RPL_UTIL_H */
