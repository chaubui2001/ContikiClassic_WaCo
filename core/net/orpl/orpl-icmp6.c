/**
 * @addtogroup uip6
 * @{
 */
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
 *         ICMP6 I/O for ORPL control messages (DIO and DIS only).
 *
 * @author Joakim Eriksson <joakime@sics.se>, Nicolas Tsiftes <nvt@sics.se>
 *         (ORPL adaptation)
 */

#include "net/tcpip.h"
#include "net/uip.h"
#include "net/uip-ds6.h"
#include "net/uip-nd6.h"
#include "net/uip-icmp6.h"
#include "orpl-private.h"
#include "orpl.h"
#include "net/packetbuf.h"

#include <limits.h>
#include <string.h>

#define DEBUG DEBUG_NONE
#include "net/uip-debug.h"

#if UIP_CONF_IPV6
/*---------------------------------------------------------------------------*/
#define ORPL_DIO_GROUNDED                 0x80
#define ORPL_DIO_MOP_SHIFT                3
#define ORPL_DIO_MOP_MASK                 0x3c
#define ORPL_DIO_PREFERENCE_MASK          0x07

#define UIP_IP_BUF       ((struct uip_ip_hdr *)&uip_buf[UIP_LLH_LEN])
#define UIP_ICMP_BUF     ((struct uip_icmp_hdr *)&uip_buf[uip_l2_l3_hdr_len])
#define UIP_ICMP_PAYLOAD ((unsigned char *)&uip_buf[uip_l2_l3_icmp_hdr_len])

/*---------------------------------------------------------------------------*/
static void dis_input(void);
static void dio_input(void);

extern orpl_of_t orpl_of_edc;
#define ORPL_OF orpl_of_edc

/*---------------------------------------------------------------------------*/
/**
 * @brief Get this node’s global IPv6 address (first match).
 * @param[out] addr  Filled with the global address on success.
 * @return 1 if found, 0 if no global address is configured.
 */
int
orpl_get_global_addr(uip_ipaddr_t *addr)
{
  int i;
  int state;

  for(i = 0; i < UIP_DS6_ADDR_NB; i++) {
    state = uip_ds6_if.addr_list[i].state;
    if(uip_ds6_if.addr_list[i].isused &&
       (state == ADDR_TENTATIVE || state == ADDR_PREFERRED)) {
      if(!uip_is_addr_link_local(&uip_ds6_if.addr_list[i].ipaddr)) {
        memcpy(addr, &uip_ds6_if.addr_list[i].ipaddr, sizeof(uip_ipaddr_t));
        return 1;
      }
    }
  }
  return 0;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Read a 32-bit big-endian value from a buffer.
 * @param[in] buffer  Source buffer.
 * @param[in] pos     Byte offset.
 * @return The decoded 32-bit integer.
 */
static uint32_t
get32(uint8_t *buffer, int pos)
{
  return (uint32_t)buffer[pos] << 24 | (uint32_t)buffer[pos + 1] << 16 |
         (uint32_t)buffer[pos + 2] << 8 | buffer[pos + 3];
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Write a 16-bit value in big-endian to a buffer.
 * @param[out] buffer  Destination buffer.
 * @param[in]  pos     Byte offset.
 * @param[in]  value   Value to write.
 */
static void
set16(uint8_t *buffer, int pos, uint16_t value)
{
  buffer[pos++] = value >> 8;
  buffer[pos++] = value & 0xff;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Read a 16-bit big-endian value from a buffer.
 * @param[in] buffer  Source buffer.
 * @param[in] pos     Byte offset.
 * @return The decoded 16-bit integer.
 */
static uint16_t
get16(uint8_t *buffer, int pos)
{
  return (uint16_t)buffer[pos] << 8 | buffer[pos + 1];
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Write a 32-bit value in big-endian to a buffer.
 * @param[out] buffer  Destination buffer.
 * @param[in]  pos     Byte offset.
 * @param[in]  value   Value to write.
 */
static void
set32(uint8_t *buffer, int pos, uint32_t value)
{
  buffer[pos++] = value >> 24;
  buffer[pos++] = (value >> 16) & 0xff;
  buffer[pos++] = (value >> 8) & 0xff;
  buffer[pos++] = value & 0xff;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Handle an incoming DIS (DODAG Information Solicitation).
 *
 * When a DIS is received from a multicast address, the node
 * resets its Trickle timer to send a DIO sooner.  Currently
 * ORPL does not process solicited information options.
 *
 * ### Call Graph
 * - Called by: uip_orpl_input()
 * - Calls:    orpl_reset_dio_timer()
 */
static void
dis_input(void)
{
  orpl_instance_t *instance;
  orpl_instance_t *end;

  PRINTF("ORPL: Received a DIS from ");
  PRINT6ADDR(&UIP_IP_BUF->srcipaddr);
  PRINTF("\n");

  for(instance = &orpl_instance_table[0], end = instance + ORPL_MAX_INSTANCES;
      instance < end; ++instance) {
    if(instance->used == 1) {
      if(uip_is_addr_mcast(&UIP_IP_BUF->destipaddr)) {
        PRINTF("ORPL: Multicast DIS => reset DIO timer\n");
        orpl_reset_dio_timer(instance);
      } else {
        PRINTF("ORPL: Unicast DIS, reply to sender\n");
        orpl_dio_output(instance, &UIP_IP_BUF->srcipaddr);
      }
    }
  }
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Send a DIS message (multicast or unicast).
 * @param[in] addr  Destination address, or NULL for multicast.
 *
 * ### Call Graph
 * - Called by: orpl_init() (initial network discovery)
 * - Calls:    uip_icmp6_send()
 */
void
orpl_dis_output(uip_ipaddr_t *addr)
{
  unsigned char *buffer;
  uip_ipaddr_t tmpaddr;

  buffer = UIP_ICMP_PAYLOAD;
  buffer[0] = buffer[1] = 0;

  if(addr == NULL) {
    uip_create_linklocal_orplnodes_mcast(&tmpaddr);
    addr = &tmpaddr;
  }

  PRINTF("ORPL: Sending a DIS to ");
  PRINT6ADDR(addr);
  PRINTF("\n");

  uip_icmp6_send(addr, ICMP6_RPL, ORPL_CODE_DIS, 2);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Parse and process an incoming DIO message.
 *
 * Extracts all DIO fields and sub-options (prefix, configuration,
 * metric container) from the ICMPv6 payload into an orpl_dio_t
 * structure, then passes it to orpl_process_dio().
 *
 * ### Call Graph
 * - Called by: uip_orpl_input()
 * - Calls:    orpl_process_dio(), get16(), get32()
 */
static void
dio_input(void)
{
  unsigned char *buffer;
  uint8_t buffer_length;
  orpl_dio_t dio;
  uint8_t subopt_type;
  int i;
  int len;
  uip_ipaddr_t from;
  uip_ds6_nbr_t *nbr;

  memset(&dio, 0, sizeof(dio));

  /* Set default values */
  dio.dag_intdoubl = ORPL_DIO_INTERVAL_DOUBLINGS;
  dio.dag_intmin = ORPL_DIO_INTERVAL_MIN;
  dio.dag_redund = ORPL_DIO_REDUNDANCY;
  dio.dag_min_hoprankinc = ORPL_MIN_HOPRANKINC;
  dio.dag_max_rankinc = ORPL_MAX_RANKINC;
  dio.ocp = ORPL_OF.ocp;
  dio.default_lifetime = ORPL_DEFAULT_LIFETIME;
  dio.lifetime_unit = ORPL_DEFAULT_LIFETIME_UNIT;

  uip_ipaddr_copy(&from, &UIP_IP_BUF->srcipaddr);

  PRINTF("ORPL: Received a DIO from ");
  PRINT6ADDR(&from);
  PRINTF("\n");

  if((nbr = uip_ds6_nbr_lookup(&from)) == NULL) {
    if((nbr = uip_ds6_nbr_add(&from, (uip_lladdr_t *)
                              packetbuf_addr(PACKETBUF_ADDR_SENDER),
                              0, NBR_REACHABLE)) != NULL) {
      stimer_set(&nbr->reachable, UIP_ND6_REACHABLE_TIME / 1000);
      PRINTF("ORPL: Neighbor added to neighbor cache ");
      PRINT6ADDR(&from);
      PRINTF("\n");
    } else {
      PRINTF("ORPL: Out of Memory, dropping DIO from ");
      PRINT6ADDR(&from);
      PRINTF("\n");
      return;
    }
  }

  buffer_length = uip_len - uip_l3_icmp_hdr_len;

  /* Process the DIO base option. */
  i = 0;
  buffer = UIP_ICMP_PAYLOAD;

  dio.instance_id = buffer[i++];
  dio.version = buffer[i++];
  dio.rank = get16(buffer, i);
  i += 2;

  PRINTF("ORPL: Incoming DIO (id, ver, rank) = (%u,%u,%u)\n",
         (unsigned)dio.instance_id,
         (unsigned)dio.version,
         (unsigned)dio.rank);

  dio.grounded = buffer[i] & ORPL_DIO_GROUNDED;
  dio.mop = (buffer[i] & ORPL_DIO_MOP_MASK) >> ORPL_DIO_MOP_SHIFT;
  dio.preference = buffer[i++] & ORPL_DIO_PREFERENCE_MASK;

  dio.dtsn = buffer[i++];
  /* two reserved bytes */
  i += 2;

  memcpy(&dio.dag_id, buffer + i, sizeof(dio.dag_id));
  i += sizeof(dio.dag_id);

  PRINTF("ORPL: Incoming DIO (dag_id, pref) = (");
  PRINT6ADDR(&dio.dag_id);
  PRINTF(", %u)\n", dio.preference);

  /* Check if there are any DIO suboptions. */
  for(; i < buffer_length; i += len) {
    subopt_type = buffer[i];
    if(subopt_type == ORPL_OPTION_PAD1) {
      len = 1;
    } else {
      len = 2 + buffer[i + 1];
    }

    if(len + i > buffer_length) {
      PRINTF("ORPL: Invalid DIO packet\n");
      ORPL_STAT(orpl_stats.malformed_msgs++);
      return;
    }

    PRINTF("ORPL: DIO option %u, length: %u\n", subopt_type, len - 2);

    switch(subopt_type) {
    case ORPL_OPTION_DAG_METRIC_CONTAINER:
      if(len < 6) {
        PRINTF("ORPL: Invalid DAG MC, len = %d\n", len);
        ORPL_STAT(orpl_stats.malformed_msgs++);
        return;
      }
      dio.mc.type = buffer[i + 2];
      dio.mc.flags = buffer[i + 3] << 1;
      dio.mc.flags |= buffer[i + 4] >> 7;
      dio.mc.aggr = (buffer[i + 4] >> 4) & 0x3;
      dio.mc.prec = buffer[i + 4] & 0xf;
      dio.mc.length = buffer[i + 5];

      if(dio.mc.type == ORPL_DAG_MC_ETX) {
        dio.mc.obj.etx = get16(buffer, i + 6);
      } else if(dio.mc.type == ORPL_DAG_MC_ENERGY) {
        dio.mc.obj.energy.flags = buffer[i + 6];
        dio.mc.obj.energy.energy_est = buffer[i + 7];
      }
      break;
    case ORPL_OPTION_ROUTE_INFO:
      if(len < 9) {
        ORPL_STAT(orpl_stats.malformed_msgs++);
        return;
      }
      dio.destination_prefix.length = buffer[i + 2];
      dio.destination_prefix.flags = buffer[i + 3];
      dio.destination_prefix.lifetime = get32(buffer, i + 4);
      if(((dio.destination_prefix.length + 7) / 8) + 8 <= len &&
         dio.destination_prefix.length <= 128) {
        memcpy(&dio.destination_prefix.prefix, &buffer[i + 8],
               (dio.destination_prefix.length + 7) / 8);
      }
      break;
    case ORPL_OPTION_DAG_CONF:
      if(len != 16) {
        ORPL_STAT(orpl_stats.malformed_msgs++);
        return;
      }
      dio.dag_intdoubl = buffer[i + 3];
      dio.dag_intmin = buffer[i + 4];
      dio.dag_redund = buffer[i + 5];
      dio.dag_max_rankinc = get16(buffer, i + 6);
      dio.dag_min_hoprankinc = get16(buffer, i + 8);
      dio.ocp = get16(buffer, i + 10);
      dio.default_lifetime = buffer[i + 13];
      dio.lifetime_unit = get16(buffer, i + 14);
      break;
    case ORPL_OPTION_PREFIX_INFO:
      if(len != 32) {
        ORPL_STAT(orpl_stats.malformed_msgs++);
        return;
      }
      dio.prefix_info.length = buffer[i + 2];
      dio.prefix_info.flags = buffer[i + 3];
      dio.prefix_info.lifetime = get32(buffer, i + 8);
      memcpy(&dio.prefix_info.prefix, &buffer[i + 16], 16);
      break;
    default:
      PRINTF("ORPL: Unsupported suboption type in DIO: %u\n",
             (unsigned)subopt_type);
    }
  }

  orpl_process_dio(&from, &dio);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Build and send a DIO message.
 * @param[in] instance  The ORPL instance advertising its DAG.
 * @param[in] uc_addr   Unicast destination (NULL for multicast all-RPL-nodes).
 *
 * Constructs the DIO base, DAG Configuration Option, and Prefix
 * Information Option in the uIP buffer, then sends via ICMPv6.
 *
 * ### Call Graph
 * - Called by: handle_dio_timer() in orpl-timers.c
 * - Calls:    set16(), set32(), uip_icmp6_send()
 */
void
orpl_dio_output(orpl_instance_t *instance, uip_ipaddr_t *uc_addr)
{
  unsigned char *buffer;
  int pos;
  orpl_dag_t *dag = instance->current_dag;
#if !ORPL_LEAF_ONLY
  uip_ipaddr_t addr;
#endif

#if ORPL_LEAF_ONLY
  if(uc_addr == NULL) {
    PRINTF("ORPL: LEAF ONLY have multicast addr: skip dio_output\n");
    return;
  }
#endif

  pos = 0;

  buffer = UIP_ICMP_PAYLOAD;
  buffer[pos++] = instance->instance_id;
  buffer[pos++] = dag->version;

#if ORPL_LEAF_ONLY
  set16(buffer, pos, ORPL_INFINITE_RANK);
#else
  set16(buffer, pos, dag->rank);
#endif
  pos += 2;

  buffer[pos] = 0;
  if(dag->grounded) {
    buffer[pos] |= ORPL_DIO_GROUNDED;
  }

  buffer[pos] |= instance->mop << ORPL_DIO_MOP_SHIFT;
  buffer[pos] |= dag->preference & ORPL_DIO_PREFERENCE_MASK;
  pos++;

  buffer[pos++] = instance->dtsn_out;

  ORPL_LOLLIPOP_INCREMENT(instance->dtsn_out);

  /* reserved 2 bytes */
  buffer[pos++] = 0;
  buffer[pos++] = 0;

  memcpy(buffer + pos, &dag->dag_id, sizeof(dag->dag_id));
  pos += 16;

#if !ORPL_LEAF_ONLY
  if(instance->mc.type != ORPL_DAG_MC_NONE) {
    instance->of->update_metric_container(instance);

    buffer[pos++] = ORPL_OPTION_DAG_METRIC_CONTAINER;
    buffer[pos++] = 6;
    buffer[pos++] = instance->mc.type;
    buffer[pos++] = instance->mc.flags >> 1;
    buffer[pos] = (instance->mc.flags & 1) << 7;
    buffer[pos++] |= (instance->mc.aggr << 4) | instance->mc.prec;
    if(instance->mc.type == ORPL_DAG_MC_ETX) {
      buffer[pos++] = 2;
      set16(buffer, pos, instance->mc.obj.etx);
      pos += 2;
    } else if(instance->mc.type == ORPL_DAG_MC_ENERGY) {
      buffer[pos++] = 2;
      buffer[pos++] = instance->mc.obj.energy.flags;
      buffer[pos++] = instance->mc.obj.energy.energy_est;
    } else {
      PRINTF("ORPL: Unable to send DIO due to unhandled DAG MC type %u\n",
             (unsigned)instance->mc.type);
      return;
    }
  }
#endif

  /* Always add a DAG configuration option. */
  buffer[pos++] = ORPL_OPTION_DAG_CONF;
  buffer[pos++] = 14;
  buffer[pos++] = 0; /* No Auth, PCS = 0 */
  buffer[pos++] = instance->dio_intdoubl;
  buffer[pos++] = instance->dio_intmin;
  buffer[pos++] = instance->dio_redundancy;
  set16(buffer, pos, instance->max_rankinc);
  pos += 2;
  set16(buffer, pos, instance->min_hoprankinc);
  pos += 2;
  set16(buffer, pos, instance->of->ocp);
  pos += 2;
  buffer[pos++] = 0; /* reserved */
  buffer[pos++] = instance->default_lifetime;
  set16(buffer, pos, instance->lifetime_unit);
  pos += 2;

  /* Check if we have a prefix to send also. */
  if(dag->prefix_info.length > 0) {
    buffer[pos++] = ORPL_OPTION_PREFIX_INFO;
    buffer[pos++] = 30;
    buffer[pos++] = dag->prefix_info.length;
    buffer[pos++] = dag->prefix_info.flags;
    set32(buffer, pos, dag->prefix_info.lifetime);
    pos += 4;
    set32(buffer, pos, dag->prefix_info.lifetime);
    pos += 4;
    memset(&buffer[pos], 0, 4);
    pos += 4;
    memcpy(&buffer[pos], &dag->prefix_info.prefix, 16);
    pos += 16;
    PRINTF("ORPL: Sending prefix info in DIO for ");
    PRINT6ADDR(&dag->prefix_info.prefix);
    PRINTF("\n");
  }

#if ORPL_LEAF_ONLY
  PRINTF("ORPL: Sending unicast-DIO with rank %u to ",
      (unsigned)dag->rank);
  PRINT6ADDR(uc_addr);
  PRINTF("\n");
  uip_icmp6_send(uc_addr, ICMP6_RPL, ORPL_CODE_DIO, pos);
#else
  if(uc_addr == NULL) {
    PRINTF("ORPL: Sending a multicast-DIO with rank %u\n",
        (unsigned)instance->current_dag->rank);
    uip_create_linklocal_orplnodes_mcast(&addr);
    uip_icmp6_send(&addr, ICMP6_RPL, ORPL_CODE_DIO, pos);
  } else {
    PRINTF("ORPL: Sending unicast-DIO with rank %u to ",
        (unsigned)instance->current_dag->rank);
    PRINT6ADDR(uc_addr);
    PRINTF("\n");
    uip_icmp6_send(uc_addr, ICMP6_RPL, ORPL_CODE_DIO, pos);
  }
#endif
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Main ICMPv6 input handler for ORPL control messages.
 *
 * Dispatches incoming RPL ICMPv6 messages to dis_input() or
 * dio_input() based on the code field.  ORPL does not use DAO
 * or DAO-ACK messages.
 *
 * ### Call Graph
 * - Called by: uIP ICMPv6 dispatcher (registered handler)
 * - Calls:    dis_input(), dio_input()
 */
void
uip_orpl_input(void)
{
  PRINTF("ORPL: Received an RPL control message\n");
  switch(UIP_ICMP_BUF->icode) {
  case ORPL_CODE_DIO:
    dio_input();
    break;
  case ORPL_CODE_DIS:
    dis_input();
    break;
  default:
    PRINTF("ORPL: Received an unknown ICMP6 code (%u)\n", UIP_ICMP_BUF->icode);
    break;
  }

  uip_len = 0;
}

/*---------------------------------------------------------------------------*/
#endif /* UIP_CONF_IPV6 */
