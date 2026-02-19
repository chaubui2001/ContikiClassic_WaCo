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
 *         Configuration for the ORPL (Opportunistic RPL) module.
 *
 * @author
 *         Simon Duquennoy <simonduq@sics.se>
 *         (standalone module adaptation)
 */

#ifndef ORPL_CONF_H
#define ORPL_CONF_H

#include "contiki-conf.h"

/*---------------------------------------------------------------------------*/
/* Enable/disable statistics (DIO counters, debug metrics) */
#ifndef ORPL_CONF_STATS
#define ORPL_CONF_STATS  0
#endif

/*---------------------------------------------------------------------------*/
/* Max RPL instances and DAGs per instance.
 * ORPL assumes a single instance with a single DAG. */
#ifdef ORPL_CONF_MAX_INSTANCES
#define ORPL_MAX_INSTANCES   ORPL_CONF_MAX_INSTANCES
#else
#define ORPL_MAX_INSTANCES   1
#endif

#ifdef ORPL_CONF_MAX_DAG_PER_INSTANCE
#define ORPL_MAX_DAG_PER_INSTANCE  ORPL_CONF_MAX_DAG_PER_INSTANCE
#else
#define ORPL_MAX_DAG_PER_INSTANCE  1
#endif

/*---------------------------------------------------------------------------*/
/* Trickle timer parameters */

/* Represents 2^n ms.  Default 12 => ~4 s */
#ifdef ORPL_CONF_DIO_INTERVAL_MIN
#define ORPL_DIO_INTERVAL_MIN   ORPL_CONF_DIO_INTERVAL_MIN
#else
#define ORPL_DIO_INTERVAL_MIN   12
#endif

/* Maximum amount of timer doublings. */
#ifdef ORPL_CONF_DIO_INTERVAL_DOUBLINGS
#define ORPL_DIO_INTERVAL_DOUBLINGS  ORPL_CONF_DIO_INTERVAL_DOUBLINGS
#else
#define ORPL_DIO_INTERVAL_DOUBLINGS  8
#endif

/* DIO redundancy constant.
 * ORPL sets this high (200) to effectively disable DIO suppression. */
#ifdef ORPL_CONF_DIO_REDUNDANCY
#define ORPL_DIO_REDUNDANCY   ORPL_CONF_DIO_REDUNDANCY
#else
#define ORPL_DIO_REDUNDANCY   200
#endif

/*---------------------------------------------------------------------------*/
/* Rank parameters */

/* ORPL does not use the standard min hop rank increase concept. */
#ifdef ORPL_CONF_MIN_HOPRANKINC
#define ORPL_MIN_HOPRANKINC   ORPL_CONF_MIN_HOPRANKINC
#else
#define ORPL_MIN_HOPRANKINC   0
#endif

#define ORPL_MAX_RANKINC      (7 * ORPL_MIN_HOPRANKINC)

/*---------------------------------------------------------------------------*/
/* ORPL Mode of Operation: always NO_DOWNWARD_ROUTES (0)
 * because ORPL uses routing sets instead of traditional downward routes. */
#ifdef ORPL_CONF_MOP
#define ORPL_MOP_DEFAULT      ORPL_CONF_MOP
#else
#define ORPL_MOP_DEFAULT      0  /* MOP_NO_DOWNWARD_ROUTES */
#endif

/*---------------------------------------------------------------------------*/
/* Objective Function: EDC (Expected Duty Cycles) */
/* This is the OCP for the ORPL objective function. */
#ifndef ORPL_CONF_OF_OCP
#define ORPL_CONF_OF_OCP      0  /* OCP 0, but uses EDC metric */
#endif

/*---------------------------------------------------------------------------*/
/* ORPL-specific parameters */

/* Weight parameter for EDC calculation */
#ifdef ORPL_CONF_EDC_W
#define ORPL_EDC_W   ORPL_CONF_EDC_W
#else
#define ORPL_EDC_W   64
#endif

/* Enable false-positive recovery for routing set Bloom filters */
#ifdef ORPL_CONF_WITH_FP_RECOVERY
#define ORPL_WITH_FP_RECOVERY   ORPL_CONF_WITH_FP_RECOVERY
#else
#define ORPL_WITH_FP_RECOVERY   1
#endif

/* EDC divisor for fixed-point EDC value representation */
#ifdef ORPL_CONF_EDC_DIVISOR
#define ORPL_EDC_DIVISOR   ORPL_CONF_EDC_DIVISOR
#else
#define ORPL_EDC_DIVISOR   256
#endif

/* Routing set broadcast UDP port */
#ifdef ORPL_CONF_ROUTING_SET_PORT
#define ORPL_ROUTING_SET_PORT   ORPL_CONF_ROUTING_SET_PORT
#else
#define ORPL_ROUTING_SET_PORT   4242
#endif

/* Include all neighbors in routing set (not just children) */
#ifdef ORPL_CONF_ALL_NEIGHBORS_IN_ROUTING_SET
#define ORPL_ALL_NEIGHBORS_IN_ROUTING_SET   ORPL_CONF_ALL_NEIGHBORS_IN_ROUTING_SET
#else
#define ORPL_ALL_NEIGHBORS_IN_ROUTING_SET   0
#endif

/* Freeze topology: stop updating routing sets and EDC after initial convergence */
#ifdef ORPL_CONF_FREEZE_TOPOLOGY
#define ORPL_FREEZE_TOPOLOGY   ORPL_CONF_FREEZE_TOPOLOGY
#else
#define ORPL_FREEZE_TOPOLOGY   1
#endif

/* Time to freeze topology (in minutes) */
#ifdef ORPL_CONF_FREEZE_TOPOLOGY_TIME
#define ORPL_FREEZE_TOPOLOGY_TIME   ORPL_CONF_FREEZE_TOPOLOGY_TIME
#else
#define ORPL_FREEZE_TOPOLOGY_TIME   20
#endif

/* Neighbor PRR threshold (percentage, 0-100) for link estimation */
#ifdef ORPL_CONF_NEIGHBOR_PRR_THRESHOLD
#define ORPL_NEIGHBOR_PRR_THRESHOLD   ORPL_CONF_NEIGHBOR_PRR_THRESHOLD
#else
#define ORPL_NEIGHBOR_PRR_THRESHOLD   30
#endif

/* Warm-up time (in number of DIO trickle callbacks) before activating
 * routing set operations */
#ifdef ORPL_CONF_WARM_UP_TRAFFIC
#define ORPL_WARM_UP_TRAFFIC   ORPL_CONF_WARM_UP_TRAFFIC
#else
#define ORPL_WARM_UP_TRAFFIC   8
#endif

/* Number of broadcasts used for link estimation */
#ifdef ORPL_CONF_BROADCAST_COUNT
#define ORPL_BROADCAST_COUNT   ORPL_CONF_BROADCAST_COUNT
#else
#define ORPL_BROADCAST_COUNT   100
#endif

/* Max concurrent sequence numbers tracked for avoiding duplicate packets */
#ifdef ORPL_CONF_MAX_SEQNOS
#define ORPL_MAX_SEQNOS   ORPL_CONF_MAX_SEQNOS
#else
#define ORPL_MAX_SEQNOS   8
#endif

/* Blacklist size for anycast */
#ifdef ORPL_CONF_BLACKLIST_SIZE
#define ORPL_BLACKLIST_SIZE   ORPL_CONF_BLACKLIST_SIZE
#else
#define ORPL_BLACKLIST_SIZE   4
#endif

/* Acked-down list size */
#ifdef ORPL_CONF_ACKED_DOWN_SIZE
#define ORPL_ACKED_DOWN_SIZE   ORPL_CONF_ACKED_DOWN_SIZE
#else
#define ORPL_ACKED_DOWN_SIZE   4
#endif

/*---------------------------------------------------------------------------*/
/* Routing Set configuration */

/* Routing set type: bloom filter vs bitmap */
#define ORPL_RS_TYPE_BITMAP       0
#define ORPL_RS_TYPE_BLOOM_SAX    1

#ifdef ORPL_CONF_RS_TYPE
#define ORPL_RS_TYPE   ORPL_CONF_RS_TYPE
#else
#define ORPL_RS_TYPE   ORPL_RS_TYPE_BLOOM_SAX
#endif

/* Routing set size in bits */
#ifdef ORPL_CONF_ROUTING_SET_M
#define ORPL_ROUTING_SET_M   ORPL_CONF_ROUTING_SET_M
#else
#define ORPL_ROUTING_SET_M   512
#endif

/* Number of hash functions (for Bloom filter) */
#ifdef ORPL_CONF_ROUTING_SET_K
#define ORPL_ROUTING_SET_K   ORPL_CONF_ROUTING_SET_K
#else
#define ORPL_ROUTING_SET_K   4
#endif

/*---------------------------------------------------------------------------*/
/* DIS parameters */
#ifdef ORPL_CONF_DIS_INTERVAL
#define ORPL_DIS_INTERVAL   ORPL_CONF_DIS_INTERVAL
#else
#define ORPL_DIS_INTERVAL   60
#endif

#define ORPL_DIS_START_DELAY   5

/*---------------------------------------------------------------------------*/
/* RPL lifetime parameters (needed for instance/DAG lifetime management) */
#ifdef ORPL_CONF_DEFAULT_LIFETIME
#define ORPL_DEFAULT_LIFETIME   ORPL_CONF_DEFAULT_LIFETIME
#else
#define ORPL_DEFAULT_LIFETIME   0xff
#endif

#ifdef ORPL_CONF_DEFAULT_LIFETIME_UNIT
#define ORPL_DEFAULT_LIFETIME_UNIT   ORPL_CONF_DEFAULT_LIFETIME_UNIT
#else
#define ORPL_DEFAULT_LIFETIME_UNIT   0xffff
#endif

/*---------------------------------------------------------------------------*/
/* Leaf-only mode: if set, this node will not route packets for others */
#ifdef ORPL_CONF_LEAF_ONLY
#define ORPL_LEAF_ONLY   ORPL_CONF_LEAF_ONLY
#else
#define ORPL_LEAF_ONLY   0
#endif

/*---------------------------------------------------------------------------*/
/* RPL grounded flag */
#ifdef ORPL_CONF_GROUNDED
#define ORPL_GROUNDED   ORPL_CONF_GROUNDED
#else
#define ORPL_GROUNDED   0
#endif

/*---------------------------------------------------------------------------*/
/* Initial link metric (ETX-based, in RPL_DAG_MC_ETX_DIVISOR units) */
#ifdef ORPL_CONF_INIT_LINK_METRIC
#define ORPL_INIT_LINK_METRIC   ORPL_CONF_INIT_LINK_METRIC
#else
#define ORPL_INIT_LINK_METRIC   5
#endif

/* Metric container ETX divisor */
#define ORPL_DAG_MC_ETX_DIVISOR   128

/* Metric container types (redefine locally to avoid RPL dependency) */
#define ORPL_DAG_MC_NONE      0
#define ORPL_DAG_MC_NSA       1
#define ORPL_DAG_MC_ENERGY    2
#define ORPL_DAG_MC_HOPCOUNT  3
#define ORPL_DAG_MC_THROUGHPUT 4
#define ORPL_DAG_MC_LATENCY   5
#define ORPL_DAG_MC_LQL       6
#define ORPL_DAG_MC_ETX       7
#define ORPL_DAG_MC_LC        8

#ifdef ORPL_CONF_DAG_MC
#define ORPL_DAG_MC   ORPL_CONF_DAG_MC
#else
#define ORPL_DAG_MC   ORPL_DAG_MC_NONE
#endif

/*---------------------------------------------------------------------------*/
/* Logging */

/* Derive the last byte of a link-local IPv6 address as a node ID */
#define ORPL_LOG_NODEID_FROM_IPADDR(addr)  ((addr)->u8[sizeof(uip_ipaddr_t) - 1])
#define ORPL_LOG_NODEID_FROM_LINKADDR(addr) ((addr)->u8[LINKADDR_SIZE - 1])

/* Printf-based logging macros (can be overridden by project-conf.h) */
#ifdef ORPL_CONF_LOG_ENABLED
#define ORPL_LOG_ENABLED   ORPL_CONF_LOG_ENABLED
#else
#define ORPL_LOG_ENABLED   0
#endif

#if ORPL_LOG_ENABLED
#include <stdio.h>
#define ORPL_LOG(...)   printf(__VA_ARGS__)
#define ORPL_LOG_IPADDR(addr)   uip_debug_ipaddr_print(addr)
#define ORPL_LOG_LLADDR(addr)   uip_debug_lladdr_print(addr)
#define ORPL_LOG_PRINT_NEIGHBOR_LIST()   orpl_print_neighbor_list()
#else
#define ORPL_LOG(...)
#define ORPL_LOG_IPADDR(addr)
#define ORPL_LOG_LLADDR(addr)
#define ORPL_LOG_PRINT_NEIGHBOR_LIST()
#endif

/*---------------------------------------------------------------------------*/
/* ORPL-specific Contiki netstack overrides.
 * These should typically be set in project-conf.h rather than here.
 * We provide the definitions for completeness.
 *
 * NETSTACK_CONF_RDC = contikimac_orpl_driver (platform-specific)
 * NETSTACK_CONF_RADIO = cc2420_softack_driver (platform-specific)
 * NETSTACK_CONF_MAC = csma_driver
 * NETSTACK_CONF_FRAMER = framer_802154
 *
 * CONTIKIMAC_CONF_WITH_PHASE_OPTIMIZATION = 0
 * CONTIKIMAC_CONF_CCA_COUNT_MAX_TX = 2
 * UIP_CONF_ND6_SEND_NA = 0
 * UIP_CONF_MAX_ROUTES = 0
 * SICSLOWPAN_CONF_COMPRESSION_THRESHOLD = 0
 * CONTIKIMAC_CONF_WITH_CONTIKIMAC_HEADER = 1
 * DCOSYNCH_CONF_ENABLED = 0
 * CC2420_CONF_SFD_TIMESTAMPS = 1
 */

#endif /* ORPL_CONF_H */
