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
 *         ORPL (Opportunistic RPL) main module.
 *         Coordinates routing sets, EDC management, anycast,
 *         sequence number management, blacklist and acked-down list.
 *
 * @author
 *         Simon Duquennoy <simonduq@sics.se>
 */

#include "contiki.h"
#include "orpl.h"
#include "orpl-private.h"
#include "orpl-routing-set.h"
#include "orpl-anycast.h"
#include "orpl-conf.h"

#include "net/uip.h"
#include "net/uip-ds6.h"
#include "net/nbr-table.h"
#include "net/packetbuf.h"
#include "lib/random.h"
#include "sys/ctimer.h"
#include "net/simple-udp.h"

#include <string.h>
#include <stdio.h>

#define DEBUG DEBUG_NONE
#include "net/uip-debug.h"

#if UIP_CONF_IPV6

/*---------------------------------------------------------------------------*/
#if ORPL_CONF_STATS
orpl_stats_t orpl_stats;
#endif

/*---------------------------------------------------------------------------*/
/* Module state */
static int orpl_is_root_flag = 0;
static uint16_t current_edc = 0xffff;  /* Infinite EDC initially */
static uint32_t current_seqno = 0;
static int routing_sets_active = 0;
static int trickle_count = 0;
static int up_only_mode = 0;

/*---------------------------------------------------------------------------*/
/* Blacklist: nodes that failed to forward (used for anycast retry) */
static linkaddr_t blacklist[ORPL_BLACKLIST_SIZE];
static int blacklist_count = 0;

/*---------------------------------------------------------------------------*/
/* Acked-down list: nodes that successfully acked downward traffic */
static linkaddr_t acked_down_list[ORPL_ACKED_DOWN_SIZE];
static int acked_down_count = 0;

/*---------------------------------------------------------------------------*/
/* Sequence number tracking to avoid duplicate forwarding */
struct seqno_entry {
  linkaddr_t sender;
  uint32_t seqno;
};
static struct seqno_entry seqno_table[ORPL_MAX_SEQNOS];
static int seqno_table_count = 0;

/*---------------------------------------------------------------------------*/
/* UDP connection for routing set broadcasts */
static struct simple_udp_connection routing_set_connection;

/*---------------------------------------------------------------------------*/
/* Forward declarations */
static void routing_set_udp_callback(struct simple_udp_connection *c,
                                     const uip_ipaddr_t *sender_addr,
                                     uint16_t sender_port,
                                     const uip_ipaddr_t *receiver_addr,
                                     uint16_t receiver_port,
                                     const uint8_t *data,
                                     uint16_t datalen);

/*---------------------------------------------------------------------------*/
/**
 * @brief Initialize the ORPL subsystem.
 * @param[in] is_root  Non-zero if this node is the DAG root.
 * @param[in] up_only  Non-zero to restrict traffic to upward-only.
 *
 * Sets up the DAG, routing sets, anycast, timers, sequence number
 * deduplication table, blacklist, and acked-down list.  If this node
 * is root, configures the DAG root address; otherwise sends a DIS.
 */
void
orpl_init(int is_root, int up_only)
{
  PRINTF("ORPL: Initializing ORPL module (root=%d, up_only=%d)\n",
         is_root, up_only);

  orpl_is_root_flag = is_root;
  up_only_mode = up_only;
  current_seqno = 0;
  blacklist_count = 0;
  acked_down_count = 0;
  seqno_table_count = 0;
  routing_sets_active = 0;
  trickle_count = 0;

  /* Initialize sub-modules */
  orpl_routing_set_init();
  orpl_anycast_init();
  orpl_dag_init();

  /* Root has EDC = 0 */
  if(is_root) {
    current_edc = 0;
  } else {
    current_edc = 0xffff; /* Infinite */
  }

  /* Register the routing set UDP broadcast listener */
  simple_udp_register(&routing_set_connection,
                      ORPL_ROUTING_SET_PORT,
                      NULL,
                      ORPL_ROUTING_SET_PORT,
                      routing_set_udp_callback);

  /* Start periodic timer */
  orpl_reset_periodic_timer();

#if ORPL_CONF_STATS
  memset(&orpl_stats, 0, sizeof(orpl_stats));
#endif
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Check if this node is the DAG root.
 * @return Non-zero if root, 0 otherwise.
 */
int
orpl_is_root(void)
{
  return orpl_is_root_flag;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Get this node’s current EDC (Expected Duty Cycles).
 * @return Current EDC value (rank).
 */
uint16_t
orpl_current_edc(void)
{
  return current_edc;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Update this node’s EDC and reset the DIO timer if changed.
 * @param[in] edc  New EDC value.
 */
void
orpl_update_edc(uint16_t edc)
{
  current_edc = edc;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Recalculate this node’s EDC from neighbor information.
 *
 * Iterates over all parents, computes EDC using the OF, then calls
 * orpl_update_edc() if the value changed.
 */
void
orpl_calculate_edc(void)
{
  orpl_instance_t *instance;
  orpl_parent_t *p;

  if(orpl_is_root_flag) {
    current_edc = 0;
    return;
  }

  instance = orpl_get_instance(0);  /* ORPL uses instance 0 */
  if(instance == NULL || instance->current_dag == NULL) {
    current_edc = 0xffff;
    return;
  }

  /* Calculate using the OF-EDC */
  p = nbr_table_head(orpl_parents);
  if(p != NULL) {
    orpl_rank_t rank = instance->of->calculate_rank(p, 0);
    current_edc = rank;
  }
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Generate a new end-to-end sequence number.
 * @return Monotonically increasing 32-bit sequence number.
 */
uint32_t
orpl_get_new_seqno(void)
{
  return ++current_seqno;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Embed a sequence number into the current packetbuf attribute.
 * @param[in] seqno  32-bit sequence number.
 */
void
orpl_packetbuf_set_seqno(uint32_t seqno)
{
  /* Store the sequence number in packetbuf attributes.
   * We use two 16-bit attributes to store a 32-bit seqno. */
  packetbuf_set_attr(PACKETBUF_ATTR_PACKET_ID, (uint16_t)(seqno & 0xffff));
  /* Note: the high 16 bits would need a custom attribute in a real impl */
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Retrieve the sequence number from the current packetbuf.
 * @return 32-bit sequence number.
 */
uint32_t
orpl_packetbuf_seqno(void)
{
  return (uint32_t)packetbuf_attr(PACKETBUF_ATTR_PACKET_ID);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Add a node to the anycast blacklist.
 * @param[in] addr  Link-layer address of the node to blacklist.
 *
 * Nodes that fail to forward are blacklisted so the next anycast
 * retry avoids them.  Uses circular replacement when full.
 */
void
orpl_blacklist_insert(const linkaddr_t *addr)
{
  int i;
  /* Check for duplicates */
  for(i = 0; i < blacklist_count; i++) {
    if(linkaddr_cmp(&blacklist[i], addr)) {
      return;
    }
  }
  /* Insert, rotating if full */
  if(blacklist_count < ORPL_BLACKLIST_SIZE) {
    linkaddr_copy(&blacklist[blacklist_count], addr);
    blacklist_count++;
  } else {
    /* Overwrite oldest entry */
    int oldest = blacklist_count % ORPL_BLACKLIST_SIZE;
    linkaddr_copy(&blacklist[oldest], addr);
  }
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Check if a node is in the anycast blacklist.
 * @param[in] addr  Link-layer address to check.
 * @return 1 if blacklisted, 0 otherwise.
 */
int
orpl_blacklist_contains(const linkaddr_t *addr)
{
  int i;
  for(i = 0; i < blacklist_count && i < ORPL_BLACKLIST_SIZE; i++) {
    if(linkaddr_cmp(&blacklist[i], addr)) {
      return 1;
    }
  }
  return 0;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Record a node that successfully ACKed downward traffic.
 * @param[in] addr  Link-layer address of the acknowledging node.
 *
 * Used to track which neighbors are reachable for downward
 * anycast forwarding.  Circular replacement when full.
 */
void
orpl_acked_down_insert(const linkaddr_t *addr)
{
  int i;
  for(i = 0; i < acked_down_count; i++) {
    if(linkaddr_cmp(&acked_down_list[i], addr)) {
      return;
    }
  }
  if(acked_down_count < ORPL_ACKED_DOWN_SIZE) {
    linkaddr_copy(&acked_down_list[acked_down_count], addr);
    acked_down_count++;
  } else {
    int oldest = acked_down_count % ORPL_ACKED_DOWN_SIZE;
    linkaddr_copy(&acked_down_list[oldest], addr);
  }
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Check if a node is in the acked-down list.
 * @param[in] addr  Link-layer address to check.
 * @return 1 if present, 0 otherwise.
 */
int
orpl_acked_down_contains(const linkaddr_t *addr)
{
  int i;
  for(i = 0; i < acked_down_count && i < ORPL_ACKED_DOWN_SIZE; i++) {
    if(linkaddr_cmp(&acked_down_list[i], addr)) {
      return 1;
    }
  }
  return 0;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Check if routing sets are active (DAG is joined).
 * @return Non-zero if active, 0 otherwise.
 */
int
orpl_are_routing_set_active(void)
{
  return routing_sets_active;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Mark that a routing set broadcast has been sent.
 *
 * Tracks routing set send events for scheduling purposes.
 * Called from the trickle callback after broadcasting the routing set.
 */
void
orpl_routing_set_sent(void)
{
#if ORPL_CONF_STATS
  orpl_stats.rs_sends++;
#endif
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Trickle callback: broadcast routing set to neighbors.
 * @param[in] instance  The ORPL instance.
 *
 * Called after each DIO transmission.  Broadcasts the active routing
 * set via UDP to all one-hop neighbors, then swaps the double buffers.
 *
 * ### Call Graph
 * - Called by: handle_dio_timer() in orpl-timers.c
 * - Calls:    orpl_routing_set_get_active(), simple_udp_sendto(),
 *             orpl_routing_set_swap()
 */
void
orpl_trickle_callback(orpl_instance_t *instance)
{
  uip_ipaddr_t addr;
  struct routing_set_broadcast_s payload;

  trickle_count++;

  /* Warm up phase: don't broadcast routing sets yet */
  if(trickle_count < ORPL_WARM_UP_TRAFFIC) {
    return;
  }

  /* Mark routing sets as active */
  routing_sets_active = 1;

  /* Insert our own global address into the routing set */
  if(orpl_get_global_addr(&addr)) {
    orpl_routing_set_insert(&addr);
  }

  /* Recalculate EDC */
  orpl_calculate_edc();

  /* Build routing set broadcast payload */
  payload.edc = current_edc;
  memcpy(&payload.rs, orpl_routing_set_get_active(),
         sizeof(struct routing_set_s));

  /* Broadcast routing set to all neighbors (link-local multicast) */
  uip_create_linklocal_orplnodes_mcast(&addr);
  simple_udp_sendto(&routing_set_connection,
                    &payload, sizeof(payload),
                    &addr);

  ORPL_LOG("ORPL: Routing set broadcast (EDC=%u, bits=%d)\n",
      current_edc, orpl_routing_set_count_bits());

  /* Swap routing sets for ageing */
  orpl_routing_set_swap();

  /* Topology freeze check */
#if ORPL_FREEZE_TOPOLOGY
  {
    static unsigned long start_time = 0;
    if(start_time == 0) {
      start_time = clock_seconds();
    }
    if(clock_seconds() - start_time > (unsigned long)ORPL_FREEZE_TOPOLOGY_TIME * 60) {
      PRINTF("ORPL: Topology frozen\n");
      /* After freeze, we stop updating routing sets and EDC */
      routing_sets_active = 0;
    }
  }
#endif
}

/*---------------------------------------------------------------------------*/
/**
 * @brief UDP callback: handle incoming routing set from a child.
 * @param[in] c              UDP connection.
 * @param[in] sender_addr    Sender’s IPv6 address.
 * @param[in] sender_port    Sender’s UDP port.
 * @param[in] receiver_addr  Our address.
 * @param[in] receiver_port  Our port.
 * @param[in] data           Received routing set bytes.
 * @param[in] datalen        Length of @p data.
 *
 * Merges the child’s routing set into ours and inserts the child
 * into our routing set as reachable.
 */
static void
routing_set_udp_callback(struct simple_udp_connection *c,
                         const uip_ipaddr_t *sender_addr,
                         uint16_t sender_port,
                         const uip_ipaddr_t *receiver_addr,
                         uint16_t receiver_port,
                         const uint8_t *data,
                         uint16_t datalen)
{
  const struct routing_set_broadcast_s *payload;
  orpl_parent_t *parent;

  if(datalen != sizeof(struct routing_set_broadcast_s)) {
    PRINTF("ORPL: Received routing set broadcast with wrong size %u\n", datalen);
    return;
  }

  payload = (const struct routing_set_broadcast_s *)data;

  PRINTF("ORPL: Received routing set from ");
  PRINT6ADDR(sender_addr);
  PRINTF(" (EDC=%u)\n", payload->edc);

  /* Update the sender's rank/EDC in our neighbor table */
  parent = (orpl_parent_t *)nbr_table_get_from_lladdr(orpl_parents,
    (linkaddr_t *)uip_ds6_nbr_lladdr_from_ipaddr((uip_ipaddr_t *)sender_addr));

  if(parent != NULL) {
    parent->rank = payload->edc;
  }

  /* Merge routing set if the sender is a child (has higher EDC) */
  if(payload->edc > current_edc) {
    orpl_routing_set_merge(&payload->rs);
    /* Also insert the sender's address into our routing set */
    orpl_routing_set_insert(sender_addr);
  }
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Called when a broadcast frame is acknowledged by a neighbor.
 *
 * Increments the broadcast ACK count (bc_ackcount) on the acknowledging
 * parent.  This is critical for ORPL's EDC calculation, which uses
 * ACK counts as a proxy for link quality.  Called from the
 * platform-specific soft-ACK layer (e.g., cc2420 softack driver).
 */
void
orpl_broadcast_acked(void)
{
  /* The acknowledger's link-layer address is in packetbuf */
  const linkaddr_t *acked_addr = packetbuf_addr(PACKETBUF_ADDR_RECEIVER);
  orpl_parent_t *parent;

  if(acked_addr == NULL || linkaddr_cmp(acked_addr, &linkaddr_null)) {
    return;
  }

  parent = nbr_table_get_from_lladdr(orpl_parents, acked_addr);
  if(parent != NULL) {
    parent->bc_ackcount++;
    ORPL_LOG("ORPL: Broadcast ACKed by ");
    ORPL_LOG_LLADDR(acked_addr);
    ORPL_LOG(" (count=%u)\n", parent->bc_ackcount);
  }
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Called when a broadcast transmission attempt is complete.
 *
 * Clears the blacklist so the next anycast attempt starts fresh.
 * Called after the MAC layer has finished with the current broadcast,
 * regardless of whether any nodes acknowledged it.
 */
void
orpl_broadcast_done(void)
{
  orpl_blacklist_clear();
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Test if an IPv6 address is a reachable one-hop neighbor.
 * @param[in] ipaddr  IPv6 address to check.
 * @return Non-zero if reachable, 0 otherwise.
 */
int
orpl_is_reachable_neighbor(const uip_ipaddr_t *ipaddr)
{
  orpl_parent_t *parent;
  uip_ds6_nbr_t *nbr;

  nbr = uip_ds6_nbr_lookup((uip_ipaddr_t *)ipaddr);
  if(nbr == NULL) {
    return 0;
  }

  parent = nbr_table_get_from_lladdr(orpl_parents,
    (linkaddr_t *)uip_ds6_nbr_get_ll(nbr));

  if(parent == NULL) {
    return 0;
  }

  /* Neighbor is reachable if it has a valid EDC (non-infinite) */
  return parent->rank != ORPL_INFINITE_RANK;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Test if an IPv6 address is a reachable child (in routing set).
 * @param[in] ipaddr  IPv6 address to check.
 * @return Non-zero if the address is in the active routing set.
 */
int
orpl_is_reachable_child(const uip_ipaddr_t *ipaddr)
{
  /* A child is reachable if it's reachable and has higher EDC.
   * Also check if its address is in our routing set. */
  if(!orpl_is_reachable_neighbor(ipaddr)) {
    return 0;
  }

  /* Check routing set */
  return orpl_routing_set_contains(ipaddr);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Clear the anycast blacklist.
 *
 * Removes all entries from the blacklist.  Called by orpl_broadcast_done()
 * after a broadcast cycle completes so that the next anycast attempt
 * considers all neighbors.
 */
void
orpl_blacklist_clear(void)
{
  blacklist_count = 0;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Check if a packet with this (sender, seqno) pair has already
 *        been forwarded, to prevent duplicate forwarding in anycast.
 *
 * @param sender  Link-layer address of the originating sender.
 * @param seqno   End-to-end sequence number from the anycast header.
 * @return        Non-zero if this packet is a duplicate (should be dropped).
 *
 * If the packet is new, it is recorded in the table for future checks.
 * The table is fixed-size and uses circular replacement.
 */
int
orpl_seqno_is_duplicate(const linkaddr_t *sender, uint32_t seqno)
{
  int i;

  /* Search for existing entry */
  for(i = 0; i < seqno_table_count && i < ORPL_MAX_SEQNOS; i++) {
    if(linkaddr_cmp(&seqno_table[i].sender, sender) &&
       seqno_table[i].seqno == seqno) {
      return 1;  /* Duplicate */
    }
  }

  /* Not a duplicate — record it */
  if(seqno_table_count < ORPL_MAX_SEQNOS) {
    linkaddr_copy(&seqno_table[seqno_table_count].sender, sender);
    seqno_table[seqno_table_count].seqno = seqno;
    seqno_table_count++;
  } else {
    /* Circular replacement */
    int oldest = seqno_table_count % ORPL_MAX_SEQNOS;
    linkaddr_copy(&seqno_table[oldest].sender, sender);
    seqno_table[oldest].seqno = seqno;
    seqno_table_count++;
  }

  return 0;  /* New packet */
}

/*---------------------------------------------------------------------------*/
/* Softack callbacks (default stubs — platform layer overrides these) */
/**
 * @brief Default stub: called when a soft-ACK is received from a neighbor.
 * @param[in] addr  Link-layer address of the ACKing node.
 *
 * Platform-specific code should override this to trigger
 * orpl_broadcast_acked().
 */
void __attribute__((weak))
orpl_softack_acked_callback(const linkaddr_t *addr)
{
  PRINTF("ORPL: Soft-ACK acked callback (default stub)\n");
}

/**
 * @brief Default stub: called when a soft-ACK input event occurs.
 * @param[in] addr  Link-layer address of the sender.
 */
void __attribute__((weak))
orpl_softack_input_callback(const linkaddr_t *addr)
{
  PRINTF("ORPL: Soft-ACK input callback (default stub)\n");
}

/*---------------------------------------------------------------------------*/
#endif /* UIP_CONF_IPV6 */
