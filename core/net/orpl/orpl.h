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
 *         Public API declarations for ORPL (Opportunistic RPL).
 *
 * @author
 *         Simon Duquennoy <simonduq@sics.se>
 *         (standalone module adaptation)
 */

#ifndef ORPL_H
#define ORPL_H

#include "orpl-conf.h"

#include "lib/list.h"
#include "net/uip.h"
#include "net/uip-ds6.h"
#include "sys/ctimer.h"

/*---------------------------------------------------------------------------*/
/* Neighbor table for ORPL parents */
NBR_TABLE_DECLARE(orpl_parents);

/*---------------------------------------------------------------------------*/
/* Type definitions (cloned from RPL with orpl_ prefix) */
typedef uint16_t orpl_rank_t;
typedef uint16_t orpl_ocp_t;

/*---------------------------------------------------------------------------*/
/* DAG Metric Container flags */
#define ORPL_DAG_MC_FLAG_P      0x8
#define ORPL_DAG_MC_FLAG_C      0x4
#define ORPL_DAG_MC_FLAG_O      0x2
#define ORPL_DAG_MC_FLAG_R      0x1

/* DAG Metric Container aggregation mode */
#define ORPL_DAG_MC_AGGR_ADDITIVE       0
#define ORPL_DAG_MC_AGGR_MAXIMUM        1
#define ORPL_DAG_MC_AGGR_MINIMUM        2
#define ORPL_DAG_MC_AGGR_MULTIPLICATIVE 3

/* Energy metric bit indices */
#define ORPL_DAG_MC_ENERGY_INCLUDED     3
#define ORPL_DAG_MC_ENERGY_TYPE         1
#define ORPL_DAG_MC_ENERGY_ESTIMATION   0

#define ORPL_DAG_MC_ENERGY_TYPE_MAINS       0
#define ORPL_DAG_MC_ENERGY_TYPE_BATTERY     1
#define ORPL_DAG_MC_ENERGY_TYPE_SCAVENGING  2

struct orpl_metric_object_energy {
  uint8_t flags;
  uint8_t energy_est;
};

/* Logical representation of a DAG Metric Container. */
struct orpl_metric_container {
  uint8_t type;
  uint8_t flags;
  uint8_t aggr;
  uint8_t prec;
  uint8_t length;
  union orpl_metric_object {
    struct orpl_metric_object_energy energy;
    uint16_t etx;
  } obj;
};
typedef struct orpl_metric_container orpl_metric_container_t;

/*---------------------------------------------------------------------------*/
/* Forward declarations */
struct orpl_instance;
struct orpl_dag;

/*---------------------------------------------------------------------------*/
/* Parent structure */
struct orpl_parent {
  struct orpl_parent *next;
  struct orpl_dag *dag;
#if ORPL_DAG_MC != ORPL_DAG_MC_NONE
  orpl_metric_container_t mc;
#endif
  orpl_rank_t rank;
  uint16_t bc_ackcount;  /* Broadcast ack count used for ORPL link estimation */
  uint16_t link_metric;
  uint8_t dtsn;
  uint8_t updated;
};
typedef struct orpl_parent orpl_parent_t;

/*---------------------------------------------------------------------------*/
/* Prefix information */
struct orpl_prefix {
  uip_ipaddr_t prefix;
  uint32_t lifetime;
  uint8_t length;
  uint8_t flags;
};
typedef struct orpl_prefix orpl_prefix_t;

/*---------------------------------------------------------------------------*/
/* DAG (Directed Acyclic Graph) */
struct orpl_dag {
  uip_ipaddr_t dag_id;
  orpl_rank_t min_rank;
  uint8_t version;
  uint8_t grounded;
  uint8_t preference;
  uint8_t used;
  uint8_t joined;
  orpl_parent_t *preferred_parent;
  orpl_rank_t rank;
  struct orpl_instance *instance;
  LIST_STRUCT(parents);
  orpl_prefix_t prefix_info;
};
typedef struct orpl_dag orpl_dag_t;
typedef struct orpl_instance orpl_instance_t;

/*---------------------------------------------------------------------------*/
/*
 * Objective Function interface for ORPL.
 *
 * reset(dag)       - Reset OF state for a specific DAG (used on global repair).
 * neighbor_link_callback(parent, known, etx) - Receives link-layer info.
 * best_parent(p1, p2) - Compares two parents, returns the best one.
 * best_dag(dag1, dag2) - Compares two DAGs, returns the best one.
 * calculate_rank(parent, base_rank) - Calculates rank using parent info.
 * update_metric_container(instance) - Updates metric container for DIOs.
 */
struct orpl_of {
  void (*reset)(struct orpl_dag *);
  void (*neighbor_link_callback)(orpl_parent_t *, int, int);
  orpl_parent_t *(*best_parent)(orpl_parent_t *, orpl_parent_t *);
  orpl_dag_t *(*best_dag)(orpl_dag_t *, orpl_dag_t *);
  orpl_rank_t (*calculate_rank)(orpl_parent_t *, orpl_rank_t);
  void (*update_metric_container)(orpl_instance_t *);
  orpl_ocp_t ocp;
};
typedef struct orpl_of orpl_of_t;

/*---------------------------------------------------------------------------*/
/* Instance */
struct orpl_instance {
  /* DAG configuration */
  orpl_metric_container_t mc;
  orpl_of_t *of;
  orpl_dag_t *current_dag;
  orpl_dag_t dag_table[ORPL_MAX_DAG_PER_INSTANCE];
  /* The current default router */
  uip_ds6_defrt_t *def_route;
  uint8_t instance_id;
  uint8_t used;
  uint8_t dtsn_out;
  uint8_t mop;
  uint8_t dio_intdoubl;
  uint8_t dio_intmin;
  uint8_t dio_redundancy;
  uint8_t default_lifetime;
  uint8_t dio_intcurrent;
  uint8_t dio_send;
  uint8_t dio_counter;
  orpl_rank_t max_rankinc;
  orpl_rank_t min_hoprankinc;
  uint16_t lifetime_unit;
#if ORPL_CONF_STATS
  uint16_t dio_totint;
  uint16_t dio_totsend;
  uint16_t dio_totrecv;
#endif
  clock_time_t dio_next_delay;
  struct ctimer dio_timer;
  /* Note: no dao_timer — ORPL uses MOP_NO_DOWNWARD_ROUTES */
};

/*---------------------------------------------------------------------------*/
/* ORPL EDC macros */
#define EDC_DIVISOR          ORPL_EDC_DIVISOR
#define EDC_W                ORPL_EDC_W

/* Convert RTIMER ticks to EDC metric value */
#define EDC_TICKS_TO_METRIC(edc)  ((uint16_t)((edc) / (RTIMER_ARCH_SECOND / EDC_DIVISOR)))

/*---------------------------------------------------------------------------*/
/* Public ORPL API — standard RPL-like functions (all orpl_ prefixed) */

/* Initialize the ORPL DAG module */
void orpl_dag_init(void);

/* Set this node as DAG root */
orpl_dag_t *orpl_set_root(uint8_t instance_id, uip_ipaddr_t *dag_id);

/* Set prefix for a DAG */
int orpl_set_prefix(orpl_dag_t *dag, uip_ipaddr_t *prefix, unsigned len);

/* Repair root: trigger global repair */
int orpl_repair_root(uint8_t instance_id);

/* Set default route for an instance */
int orpl_set_default_route(orpl_instance_t *instance, uip_ipaddr_t *from);

/* Get any joined DAG */
orpl_dag_t *orpl_get_any_dag(void);

/* Get instance by ID */
orpl_instance_t *orpl_get_instance(uint8_t instance_id);

/* Extension header functions */
void orpl_update_header_empty(void);
int orpl_update_header_final(uip_ipaddr_t *addr);
int orpl_verify_header(int);
void orpl_insert_header(void);
void orpl_remove_header(void);
uint8_t orpl_invert_header(void);

/* Parent management */
uip_ipaddr_t *orpl_get_parent_ipaddr(orpl_parent_t *nbr);
orpl_rank_t orpl_get_parent_rank(uip_lladdr_t *addr);
uint16_t orpl_get_parent_link_metric(uip_lladdr_t *addr);
orpl_parent_t *orpl_get_parent(const uip_lladdr_t *addr);
void orpl_set_parent_rank(const uip_lladdr_t *addr, orpl_rank_t rank);

/* Rank recalculation */
void orpl_recalculate_ranks(void);

/* ICMPv6 input handler */
void uip_orpl_input(void);

/* Global address helper */
int orpl_get_global_addr(uip_ipaddr_t *addr);

/* Neighbor list printing (for debug/logging) */
void orpl_print_neighbor_list(void);

/*---------------------------------------------------------------------------*/
/* Public ORPL API — ORPL-specific functions */

/**
 * @brief Initialize the ORPL module.
 * @param is_root  Non-zero if this node is the DAG root.
 * @param up_only  Non-zero for upward-only traffic mode.
 */
void orpl_init(int is_root, int up_only);

/** @brief Check if this node is the ORPL root. */
int orpl_is_root(void);

/** @brief Get the current node's EDC metric. */
uint16_t orpl_current_edc(void);

/** @brief Update the current node's EDC metric. */
void orpl_update_edc(uint16_t edc);

/** @brief Calculate the EDC based on neighbor information. */
void orpl_calculate_edc(void);

/** @brief Get a new (incremented) sequence number. */
uint32_t orpl_get_new_seqno(void);

/** @brief Set a sequence number in the packetbuf attributes. */
void orpl_packetbuf_set_seqno(uint32_t seqno);

/** @brief Read the sequence number from packetbuf attributes. */
uint32_t orpl_packetbuf_seqno(void);

/*--- Blacklist management ---*/
/** @brief Insert a link-layer address into the anycast blacklist. */
void orpl_blacklist_insert(const linkaddr_t *addr);

/** @brief Check if a link-layer address is in the blacklist. */
int orpl_blacklist_contains(const linkaddr_t *addr);

/** @brief Clear the entire blacklist (called between broadcast attempts). */
void orpl_blacklist_clear(void);

/** @brief Check if a (sender, seqno) pair has been seen before.
 *  @return Non-zero if duplicate (packet should be dropped). */
int orpl_seqno_is_duplicate(const linkaddr_t *sender, uint32_t seqno);

/*--- Acked-down history ---*/
/** @brief Record that a node was successfully acked (downward traffic). */
void orpl_acked_down_insert(const linkaddr_t *addr);

/** @brief Check if a node was recently acked (downward traffic). */
int orpl_acked_down_contains(const linkaddr_t *addr);

/*--- Routing set state ---*/
/** @brief Check if routing sets are currently active. */
int orpl_are_routing_set_active(void);

/** @brief Mark that a routing set was sent (used for scheduling). */
void orpl_routing_set_sent(void);

/** @brief Callback invoked after each DIO trickle timer event. */
void orpl_trickle_callback(orpl_instance_t *instance);

/** @brief Callback when a broadcast frame is acknowledged. */
void orpl_broadcast_acked(void);

/** @brief Callback when a broadcast attempt is complete. */
void orpl_broadcast_done(void);

/*--- Reachability checks ---*/
/** @brief Check if a given IP address is a reachable neighbor (based on EDC). */
int orpl_is_reachable_neighbor(const uip_ipaddr_t *ipaddr);

/** @brief Check if a given IP address is a reachable child. */
int orpl_is_reachable_child(const uip_ipaddr_t *ipaddr);

/*--- Softack callbacks (declared here, implemented in platform-specific files) ---*/
/** @brief Called when a frame has been soft-acknowledged. */
void orpl_softack_acked_callback(const linkaddr_t *addr);

/** @brief Called when a frame is received via soft-ack input path. */
void orpl_softack_input_callback(const linkaddr_t *addr);

/*---------------------------------------------------------------------------*/
#endif /* ORPL_H */
