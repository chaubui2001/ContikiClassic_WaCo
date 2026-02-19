/**
 * @file aodv-rpl-dag-root.h
 * @brief DAG root (Originator) management API for AODV-RPL (RFC 9854).
 *
 * The Originator (DAG root) initiates P2P route discovery by
 * creating an RREQ-Instance DODAG and flooding DIO+RREQ.  API:
 *
 * - `aodv_rpl_dag_root_init()` — one-time bootstrap
 * - `aodv_rpl_dag_root_init_dag()` — grace-period root creation
 * - `aodv_rpl_dag_root_init_dag_immediately()` — instant root
 * - `aodv_rpl_dag_root_is_root()` / `get_root_ipaddr()` — queries
 * - `aodv_rpl_dag_root_repair()` — DODAG global repair
 * - `set_instance_id()` / `set_prefix()` — custom configuration
 *
 * Based on ContikiRPL's `rpl-dag-root.h`.
 *
 * @see RFC 9854 Section 6.1 — Route Discovery Initiation
 * @see aodv-rpl-dag-root.c
 *
 * @author AODV-RPL Project
 * @date   2026-02-17
 */

#ifndef AODV_RPL_DAG_ROOT_H_
#define AODV_RPL_DAG_ROOT_H_

#include "net/ip/uip.h"

/*---------------------------------------------------------------------------*/
/**
 * @brief Initialize the DAG root module
 *
 * This function sets up the node's global IPv6 address and registers
 * route notification callbacks. Should be called once at system startup.
 */
void aodv_rpl_dag_root_init(void);

/**
 * @brief Start the process to become DAG root after a grace period
 *
 * This function sends a DIS to discover existing networks, then becomes
 * root after a grace period if no suitable network is found.
 */
void aodv_rpl_dag_root_init_dag(void);

/**
 * @brief Immediately become the DAG root
 *
 * This function creates a new AODV-RPL DODAG immediately with this node
 * as the root (Originator). Uses MOP=4 for P2P Route Discovery.
 *
 * @return 0 on success, negative value on failure
 */
int aodv_rpl_dag_root_init_dag_immediately(void);

/**
 * @brief Check if this node is the DAG root
 *
 * @return 1 if this node is the DAG root (Originator), 0 otherwise
 */
int aodv_rpl_dag_root_is_root(void);

/**
 * @brief Get the DAG root's IPv6 address
 *
 * @return Pointer to the root's IPv6 address, or NULL if not in a DAG
 */
const uip_ipaddr_t *aodv_rpl_dag_root_get_root_ipaddr(void);

/**
 * @brief Trigger a global repair from the root
 *
 * Increments the version number and resets the Trickle timer to
 * propagate the new DODAG version. Only effective if this node is root.
 *
 * @return 1 on success, 0 if not root
 */
int aodv_rpl_dag_root_repair(void);

/**
 * @brief Set a custom instance ID for the AODV-RPL DODAG
 *
 * Must be called before aodv_rpl_dag_root_init_dag().
 *
 * @param instance_id The RPL instance ID to use
 */
void aodv_rpl_dag_root_set_instance_id(uint8_t instance_id);

/**
 * @brief Set a custom prefix for the AODV-RPL DODAG
 *
 * Must be called before aodv_rpl_dag_root_init_dag().
 *
 * @param prefix The IPv6 prefix
 * @param prefix_len The prefix length in bits
 */
void aodv_rpl_dag_root_set_prefix(uip_ipaddr_t *prefix, uint8_t prefix_len);

#endif /* AODV_RPL_DAG_ROOT_H_ */
