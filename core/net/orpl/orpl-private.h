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
 *         Private declarations for the ORPL module.
 *
 * @author
 *         Simon Duquennoy <simonduq@sics.se>
 *         (standalone module adaptation from RPL)
 */

#ifndef ORPL_PRIVATE_H
#define ORPL_PRIVATE_H

#include "orpl.h"

#include "lib/list.h"
#include "net/uip.h"
#include "sys/clock.h"
#include "sys/ctimer.h"
#include "net/uip-ds6.h"

/*---------------------------------------------------------------------------*/
/** @brief Is IPv6 address addr the link-local, all-RPL-nodes
    multicast address? */
#define uip_is_addr_linklocal_orplnodes_mcast(addr)         \
  ((addr)->u8[0] == 0xff) &&                                \
  ((addr)->u8[1] == 0x02) &&                                \
  ((addr)->u16[1] == 0) &&                                  \
  ((addr)->u16[2] == 0) &&                                  \
  ((addr)->u16[3] == 0) &&                                  \
  ((addr)->u16[4] == 0) &&                                  \
  ((addr)->u16[5] == 0) &&                                  \
  ((addr)->u16[6] == 0) &&                                  \
  ((addr)->u8[14] == 0) &&                                  \
  ((addr)->u8[15] == 0x1a))

/** @brief Set IP address addr to the link-local, all-rpl-nodes
    multicast address. */
#define uip_create_linklocal_orplnodes_mcast(addr)  \
  uip_ip6addr((addr), 0xff02, 0, 0, 0, 0, 0, 0, 0x001a)
/*---------------------------------------------------------------------------*/
/* ORPL/RPL ICMPv6 message types (RPL control messages use ICMP type 155) */
#define ORPL_CODE_DIS                   0x00   /* DAG Information Solicitation */
#define ORPL_CODE_DIO                   0x01   /* DAG Information Option */
/* Note: no DAO/DAO-ACK — ORPL uses MOP_NO_DOWNWARD_ROUTES */
#define ORPL_CODE_SEC_DIS               0x80   /* Secure DIS */
#define ORPL_CODE_SEC_DIO               0x81   /* Secure DIO */

/* ORPL/RPL control message option types */
#define ORPL_OPTION_PAD1                  0
#define ORPL_OPTION_PADN                  1
#define ORPL_OPTION_DAG_METRIC_CONTAINER  2
#define ORPL_OPTION_ROUTE_INFO            3
#define ORPL_OPTION_DAG_CONF              4
#define ORPL_OPTION_TARGET                5
#define ORPL_OPTION_TRANSIT               6
#define ORPL_OPTION_SOLICITED_INFO        7
#define ORPL_OPTION_PREFIX_INFO           8
#define ORPL_OPTION_TARGET_DESC           9

/*---------------------------------------------------------------------------*/
/* RPL IPv6 extension header option. */
#define ORPL_HDR_OPT_LEN           4
#define ORPL_HOP_BY_HOP_LEN       (ORPL_HDR_OPT_LEN + 2 + 2)
#define ORPL_HDR_OPT_DOWN         0x80
#define ORPL_HDR_OPT_DOWN_SHIFT   7
#define ORPL_HDR_OPT_RANK_ERR     0x40
#define ORPL_HDR_OPT_RANK_ERR_SHIFT 6
#define ORPL_HDR_OPT_FWD_ERR      0x20
#define ORPL_HDR_OPT_FWD_ERR_SHIFT 5
/*---------------------------------------------------------------------------*/
/* DAO-related constants (kept for completeness, though ORPL does not use DAO) */
#define ORPL_DAO_LATENCY          (CLOCK_SECOND * 4)
#define ORPL_ZERO_LIFETIME        0

#define ORPL_LIFETIME(instance, lifetime)  \
  ((unsigned long)(instance)->lifetime_unit * (lifetime))
/*---------------------------------------------------------------------------*/
/* Rank definitions */
#define ORPL_DAG_RANK(fixpt_rank, instance) \
  ((fixpt_rank) / (instance)->min_hoprankinc)

/* Rank of a virtual root node that coordinates DAG root nodes. */
#define ORPL_BASE_RANK            0

/* Rank of a root node. */
#define ORPL_ROOT_RANK(instance)  (instance)->min_hoprankinc

#define ORPL_INFINITE_RANK        0xffff

/*---------------------------------------------------------------------------*/
/* Instance flags */
#define ORPL_INSTANCE_LOCAL_FLAG  0x80
#define ORPL_INSTANCE_D_FLAG     0x40

/* Values that tell where a route came from. */
#define ORPL_ROUTE_FROM_INTERNAL       0
#define ORPL_ROUTE_FROM_UNICAST_DAO    1
#define ORPL_ROUTE_FROM_MULTICAST_DAO  2
#define ORPL_ROUTE_FROM_DIO            3

/* DAG Mode of Operation */
#define ORPL_MOP_NO_DOWNWARD_ROUTES     0
#define ORPL_MOP_NON_STORING            1
#define ORPL_MOP_STORING_NO_MULTICAST   2
#define ORPL_MOP_STORING_MULTICAST      3

/*---------------------------------------------------------------------------*/
/* Lollipop counters */
#define ORPL_LOLLIPOP_MAX_VALUE           255
#define ORPL_LOLLIPOP_CIRCULAR_REGION     127
#define ORPL_LOLLIPOP_SEQUENCE_WINDOWS    16
#define ORPL_LOLLIPOP_INIT                \
  (ORPL_LOLLIPOP_MAX_VALUE - ORPL_LOLLIPOP_SEQUENCE_WINDOWS + 1)

#define ORPL_LOLLIPOP_INCREMENT(counter)                                \
  do {                                                                  \
    if((counter) > ORPL_LOLLIPOP_CIRCULAR_REGION) {                     \
      (counter) = ((counter) + 1) & ORPL_LOLLIPOP_MAX_VALUE;           \
    } else {                                                            \
      (counter) = ((counter) + 1) & ORPL_LOLLIPOP_CIRCULAR_REGION;     \
    }                                                                   \
  } while(0)

#define ORPL_LOLLIPOP_IS_INIT(counter) \
  ((counter) > ORPL_LOLLIPOP_CIRCULAR_REGION)
/*---------------------------------------------------------------------------*/
/* Logical representation of a DAG Information Object (DIO). */
struct orpl_dio {
  uip_ipaddr_t dag_id;
  orpl_ocp_t ocp;
  orpl_rank_t rank;
  uint8_t grounded;
  uint8_t mop;
  uint8_t preference;
  uint8_t version;
  uint8_t instance_id;
  uint8_t dtsn;
  uint8_t dag_intdoubl;
  uint8_t dag_intmin;
  uint8_t dag_redund;
  uint8_t default_lifetime;
  uint16_t lifetime_unit;
  orpl_rank_t dag_max_rankinc;
  orpl_rank_t dag_min_hoprankinc;
  orpl_prefix_t destination_prefix;
  orpl_prefix_t prefix_info;
  struct orpl_metric_container mc;
};
typedef struct orpl_dio orpl_dio_t;

/*---------------------------------------------------------------------------*/
#if ORPL_CONF_STATS
/* Statistics for fault management. */
struct orpl_stats {
  uint16_t mem_overflows;
  uint16_t local_repairs;
  uint16_t global_repairs;
  uint16_t malformed_msgs;
  uint16_t resets;
  uint16_t parent_switch;
  uint16_t rs_sends;       /* Routing set broadcast count */
};
typedef struct orpl_stats orpl_stats_t;

extern orpl_stats_t orpl_stats;
#endif /* ORPL_CONF_STATS */

/*---------------------------------------------------------------------------*/
/* ORPL macros */
#if ORPL_CONF_STATS
#define ORPL_STAT(code)  (code)
#else
#define ORPL_STAT(code)
#endif /* ORPL_CONF_STATS */

/*---------------------------------------------------------------------------*/
/* Instances */
extern orpl_instance_t orpl_instance_table[];
extern orpl_instance_t *orpl_default_instance;

/*---------------------------------------------------------------------------*/
/* ICMPv6 functions for ORPL. */
void orpl_dis_output(uip_ipaddr_t *addr);
void orpl_dio_output(orpl_instance_t *, uip_ipaddr_t *uc_addr);

/* ORPL internal logic functions. */
void orpl_join_dag(uip_ipaddr_t *from, orpl_dio_t *dio);
void orpl_join_instance(uip_ipaddr_t *from, orpl_dio_t *dio);
void orpl_local_repair(orpl_instance_t *instance);
void orpl_process_dio(uip_ipaddr_t *, orpl_dio_t *);
int orpl_process_parent_event(orpl_instance_t *, orpl_parent_t *);

/* DAG object management. */
orpl_dag_t *orpl_alloc_dag(uint8_t, uip_ipaddr_t *);
orpl_instance_t *orpl_alloc_instance(uint8_t);
void orpl_free_dag(orpl_dag_t *);
void orpl_free_instance(orpl_instance_t *);

/* DAG parent management. */
orpl_parent_t *orpl_add_parent(orpl_dag_t *, orpl_dio_t *dio, uip_ipaddr_t *);
orpl_parent_t *orpl_find_parent(orpl_dag_t *, uip_ipaddr_t *);
orpl_parent_t *orpl_find_parent_any_dag(orpl_instance_t *instance, uip_ipaddr_t *addr);
void orpl_nullify_parent(orpl_parent_t *);
void orpl_remove_parent(orpl_parent_t *);
void orpl_move_parent(orpl_dag_t *dag_src, orpl_dag_t *dag_dst, orpl_parent_t *parent);
orpl_parent_t *orpl_select_parent(orpl_dag_t *dag);
orpl_dag_t *orpl_select_dag(orpl_instance_t *instance, orpl_parent_t *parent);

/* Routing table functions (stubs — ORPL doesn't use traditional routes). */
void orpl_remove_routes(orpl_dag_t *dag);
void orpl_remove_routes_by_nexthop(uip_ipaddr_t *nexthop, orpl_dag_t *dag);
void orpl_purge_routes(void);

/* Objective function. */
orpl_of_t *orpl_find_of(orpl_ocp_t);

/* Timer functions. */
void orpl_reset_dio_timer(orpl_instance_t *);
void orpl_reset_periodic_timer(void);

/*---------------------------------------------------------------------------*/
#endif /* ORPL_PRIVATE_H */
