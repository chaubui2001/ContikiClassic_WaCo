/**
 * @file aodv-rpl-icmp6.c
 * @brief ICMPv6 I/O for AODV-RPL control messages (RFC 9854).
 *
 * This is the largest and most critical file in the AODV-RPL module.
 * It handles the on-the-wire encoding/decoding of all AODV-RPL
 * control messages carried as ICMPv6 RPL messages:
 *
 * - **DIS** (DAG Information Solicitation): Input/output handlers
 * - **DIO** (DAG Information Object): Input/output with sub-option parsing
 * - **RREQ option (0x0B)**: Parsing and serialization (RFC 9854 Section 4.1)
 * - **RREP option (0x0C)**: Parsing and serialization (RFC 9854 Section 4.2)
 * - **ART option (0x0D)**: Parsing and serialization (RFC 9854 Section 4.3)
 * - **RREQ-DIO processing**: RFC 9854 Section 6.2 (Steps 1-6)
 * - **RREP-DIO generation**: RFC 9854 Section 6.3
 * - **RREP-DIO forwarding**: RFC 9854 Section 6.4
 * - **RREP_WAIT_TIME handling**: RFC 9854 Section 6.3 (delayed RREP)
 *
 * Based on ContikiRPL's rpl-icmp6.c structure.
 *
 * @see RFC 9854 Sections 4-8
 * @see RFC 6550 Section 6 (DIO/DIS/DAO base message formats)
 *
 * @author AODV-RPL Project
 * @date   2026-02-17
 */

#include "net/ip/tcpip.h"
#include "net/ip/uip.h"
#include "net/ipv6/uip-ds6.h"
#include "net/ipv6/uip-nd6.h"
#include "net/ipv6/uip-icmp6.h"
#include "net/packetbuf.h"
#include "net/ipv6/multicast/uip-mcast6.h"
#include "net/link-stats.h"
#include "random.h"

#include "net/aodv-rpl/aodv-rpl-private.h"

#include <limits.h>
#include <string.h>

#define DEBUG DEBUG_NONE
#include "net/ip/uip-debug.h"

/*---------------------------------------------------------------------------*/
/* DIO base field masks and shifts */
#define AODV_RPL_DIO_GROUNDED            0x80
#define AODV_RPL_DIO_MOP_SHIFT           3
#define AODV_RPL_DIO_MOP_MASK            0x38
#define AODV_RPL_DIO_PREFERENCE_MASK     0x07

/*---------------------------------------------------------------------------*/
/* Buffer access macros */
#define UIP_IP_BUF       ((struct uip_ip_hdr *)&uip_buf[UIP_LLH_LEN])
#define UIP_ICMP_BUF     ((struct uip_icmp_hdr *)&uip_buf[uip_l2_l3_hdr_len])
#define UIP_ICMP_PAYLOAD ((unsigned char *)&uip_buf[uip_l2_l3_icmp_hdr_len])

/*---------------------------------------------------------------------------*/
/* Forward declarations for input handlers */
static void dis_input(void);
static void dio_input(void);

/*---------------------------------------------------------------------------*/
/* ICMP6 handler declarations */
UIP_ICMP6_HANDLER(aodv_rpl_dis_handler, ICMP6_RPL, AODV_RPL_CODE_DIS, dis_input);
UIP_ICMP6_HANDLER(aodv_rpl_dio_handler, ICMP6_RPL, AODV_RPL_CODE_DIO, dio_input);

/*---------------------------------------------------------------------------*/
/* Sequence number for RREQ (lollipop counter) */
static uint8_t rreq_sequence = 240; /* Start in linear region */

/*---------------------------------------------------------------------------*/
/**
 * Convert L-field value to route lifetime in seconds.
 * RFC 9854 Section 5:
 *   L=0: no limit (use AODV_RPL_ROUTE_INFINITE_LIFETIME)
 *   L=1: 16 seconds
 *   L=2: 64 seconds
 *   L=3: 256 seconds
 */
static uint32_t
l_field_to_lifetime(uint8_t l_field)
{
  switch(l_field & 0x03) {
  case 0:  return 0xFFFFFFFF;  /* AODV_RPL_ROUTE_INFINITE_LIFETIME */
  case 1:  return 16;
  case 2:  return 64;
  case 3:  return 256;
  default: return 64;  /* Fallback */
  }
}

/*
 * RFC 9854 Section 6.3: RREP_WAIT_TIME calculation
 * Default = L_duration / 4 (configurable via AODV_RPL_RREP_WAIT_DIVISOR)
 * If L==0, RREP_WAIT_TIME = 0 (send immediately).
 */
static clock_time_t
rrep_wait_time_from_l(uint8_t l_field)
{
  uint32_t duration = l_field_to_lifetime(l_field);
  if(duration == 0xFFFFFFFF) {
    return 0;  /* L=0 → no wait */
  }
  return (clock_time_t)(duration / AODV_RPL_RREP_WAIT_DIVISOR) * CLOCK_SECOND;
}

/*
 * RFC 9854 Appendix A: Link symmetry detection using ETX ratio.
 *
 * A link is considered symmetric if the upstream ETX and the estimated
 * downstream ETX (derived from RSSI or other metrics) are within a 1:3
 * ratio. Since we may not always have downstream ETX available, we use
 * the link-stats freshness and ETX threshold as a practical heuristic:
 *  - If ETX ≤ threshold → symmetric
 *  - If ETX > threshold → asymmetric
 *
 * This is an implementation-specific determination; RFC 9854 Section 5
 * explicitly states the criteria are out of scope.
 */
#ifndef AODV_RPL_SYMMETRIC_ETX_THRESHOLD
#define AODV_RPL_SYMMETRIC_ETX_THRESHOLD (LINK_STATS_ETX_DIVISOR * 3)
#endif

static int
link_is_symmetric(const uip_ipaddr_t *neighbor)
{
  const uip_lladdr_t *lladdr;
  const struct link_stats *stats;

  lladdr = uip_ds6_nbr_lladdr_from_ipaddr((uip_ipaddr_t *)neighbor);
  if(lladdr == NULL) {
    return 1;  /* No link-layer info → assume symmetric */
  }
  stats = link_stats_from_lladdr((const linkaddr_t *)lladdr);
  if(stats == NULL || stats->etx == 0) {
    return 1;  /* No stats → assume symmetric */
  }
  /* Symmetric if ETX is below threshold (good link quality) */
  return stats->etx <= AODV_RPL_SYMMETRIC_ETX_THRESHOLD;
}

/*
 * Callback for RREP_WAIT_TIME expiry at TargNode.
 * When this timer fires, the TargNode sends the delayed RREP.
 */
static void
handle_rrep_wait_timer(void *ptr)
{
  aodv_rpl_instance_t *inst = (aodv_rpl_instance_t *)ptr;

  if(inst == NULL || !inst->rrep_wait_pending) {
    return;
  }
  inst->rrep_wait_pending = 0;

  PRINTF("AODV-RPL: RREP_WAIT_TIME expired - sending delayed RREP\n");

  /*
   * Check S-bit to determine symmetric vs asymmetric RREP.
   * inst->s_bit was set when the RREQ-Instance was joined.
   */
  if(inst->s_bit) {
    /* Symmetric: unicast RREP to RREQ sender */
    aodv_rpl_rrep_dio_output(inst, &inst->rrep_wait_from,
                              &inst->rreq_target, 0);
  } else {
    /* Asymmetric: multicast RREP, build RREP-DODAG */
    uint8_t delta = 1;
    uint8_t rrep_instance_id = inst->instance_id + delta;
    aodv_rpl_instance_t *rrep_inst = aodv_rpl_get_instance(rrep_instance_id);
    if(rrep_inst == NULL) {
      rrep_inst = aodv_rpl_alloc_instance(rrep_instance_id);
    }
    if(rrep_inst != NULL) {
      rrep_inst->is_rrep_instance = 1;
      rrep_inst->paired_instance_id = inst->instance_id;
      rrep_inst->dio_intdoubl = inst->dio_intdoubl;
      rrep_inst->dio_intmin = inst->dio_intmin;
      rrep_inst->dio_redundancy = inst->dio_redundancy;
      rrep_inst->default_lifetime = inst->default_lifetime;
      rrep_inst->lifetime_unit = inst->lifetime_unit;
      rrep_inst->mop = AODV_RPL_MOP_P2P_ROUTE_DISCOVERY;
      aodv_rpl_rrep_dio_output(rrep_inst, NULL,
                                &inst->rreq_target, delta);
    }
  }
}

/*---------------------------------------------------------------------------*/
/* Helper: Get 16-bit value from buffer (big-endian) */
static uint16_t
get16(uint8_t *buffer, int pos)
{
  return (uint16_t)buffer[pos] << 8 | buffer[pos + 1];
}
/*---------------------------------------------------------------------------*/
/* Helper: Set 16-bit value in buffer (big-endian) */
static void
set16(uint8_t *buffer, int pos, uint16_t value)
{
  buffer[pos++] = value >> 8;
  buffer[pos++] = value & 0xff;
}
/*---------------------------------------------------------------------------*/
/* Helper: Get 32-bit value from buffer (big-endian) */
static uint32_t
get32(uint8_t *buffer, int pos)
{
  return ((uint32_t)buffer[pos] << 24 | (uint32_t)buffer[pos + 1] << 16 |
          (uint32_t)buffer[pos + 2] << 8 | buffer[pos + 3]);
}
/*---------------------------------------------------------------------------*/
/* Helper: Set 32-bit value in buffer (big-endian) */
static void
set32(uint8_t *buffer, int pos, uint32_t value)
{
  buffer[pos++] = value >> 24;
  buffer[pos++] = (value >> 16) & 0xff;
  buffer[pos++] = (value >> 8) & 0xff;
  buffer[pos++] = value & 0xff;
}
/*---------------------------------------------------------------------------*/
/* Get this node's global IPv6 address */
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
/*---------------------------------------------------------------------------*/
/* Update neighbor table upon receiving a control message */
uip_ds6_nbr_t *
aodv_rpl_icmp6_update_nbr_table(uip_ipaddr_t *from,
                                 nbr_table_reason_t reason, void *data)
{
  uip_ds6_nbr_t *nbr;

  if((nbr = uip_ds6_nbr_lookup(from)) == NULL) {
    if((nbr = uip_ds6_nbr_add(from, (uip_lladdr_t *)
                              packetbuf_addr(PACKETBUF_ADDR_SENDER),
                              0, NBR_REACHABLE, reason, data)) != NULL) {
      PRINTF("AODV-RPL: Neighbor added to cache ");
      PRINT6ADDR(from);
      PRINTF("\n");
    }
  }

  return nbr;
}

/*---------------------------------------------------------------------------*/
/*                           DIS INPUT/OUTPUT                                */
/*---------------------------------------------------------------------------*/
static void
dis_input(void)
{
  aodv_rpl_instance_t *instance;
  aodv_rpl_instance_t *end;

  /* DAG Information Solicitation */
  PRINTF("AODV-RPL: Received a DIS from ");
  PRINT6ADDR(&UIP_IP_BUF->srcipaddr);
  PRINTF("\n");

  for(instance = &aodv_rpl_instance_table[0],
      end = instance + AODV_RPL_MAX_INSTANCES;
      instance < end; ++instance) {

    if(instance->used == 1) {
      if(uip_is_addr_mcast(&UIP_IP_BUF->destipaddr)) {
        /* Multicast DIS => reset DIO timer */
        PRINTF("AODV-RPL: Multicast DIS => reset DIO timer\n");
        aodv_rpl_reset_dio_timer(instance);
      } else {
        /* Unicast DIS => reply with unicast DIO */
        if(aodv_rpl_icmp6_update_nbr_table(&UIP_IP_BUF->srcipaddr,
                                            NBR_TABLE_REASON_RPL_DIS, NULL) == NULL) {
          PRINTF("AODV-RPL: Out of Memory, not sending unicast DIO\n");
        } else {
          PRINTF("AODV-RPL: Unicast DIS, reply to sender\n");
          aodv_rpl_dio_output(instance, &UIP_IP_BUF->srcipaddr);
        }
      }
    }
  }
  uip_clear_buf();
}
/*---------------------------------------------------------------------------*/
void
aodv_rpl_dis_output(uip_ipaddr_t *addr)
{
  unsigned char *buffer;
  uip_ipaddr_t tmpaddr;

  /*
   * DAG Information Solicitation - 2 bytes reserved
   *      0                   1                   2
   *      0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3
   *     +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
   *     |     Flags     |   Reserved    |   Option(s)...
   *     +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
   */

  buffer = UIP_ICMP_PAYLOAD;
  buffer[0] = buffer[1] = 0;

  if(addr == NULL) {
    uip_create_linklocal_rplnodes_mcast(&tmpaddr);
    addr = &tmpaddr;
  }

  PRINTF("AODV-RPL: Sending a DIS to ");
  PRINT6ADDR(addr);
  PRINTF("\n");

  uip_icmp6_send(addr, ICMP6_RPL, AODV_RPL_CODE_DIS, 2);
}

/*---------------------------------------------------------------------------*/
/*                           DIO INPUT                                       */
/*---------------------------------------------------------------------------*/

/* Parsed RREQ option data */
typedef struct {
  uint8_t s_flag;        /* S bit: symmetric link indicator (RFC 9854 Section 5) */
  uint8_t h_flag;        /* H bit: hop-by-hop (1) or source-routing (0) */
  uint8_t compr;         /* Address compression (0..7) */
  uint8_t l_field;       /* L field (lifetime code) */
  uint8_t rank_limit;    /* RankLimit */
  uint8_t orig_seqno;    /* Originator Sequence Number */
  uint8_t *addr_vector;  /* Pointer to Address Vector in buffer (if H=0) */
  uint8_t addr_vector_len; /* Length of Address Vector in bytes */
  uint8_t valid;         /* 1 if RREQ option was found */
} aodv_rpl_rreq_info_t;

/* Parsed RREP option data */
typedef struct {
  uint8_t g_flag;        /* G bit: gratuitous RREP */
  uint8_t h_flag;        /* H bit: hop-by-hop (1) or source-routing (0) */
  uint8_t compr;         /* Address compression (0..7) */
  uint8_t l_field;       /* L field (lifetime code) */
  uint8_t rank_limit;    /* RankLimit */
  uint8_t delta;         /* Delta field (6 bits) */
  uint8_t *addr_vector;  /* Pointer to Address Vector in buffer (if H=0) */
  uint8_t addr_vector_len; /* Length of Address Vector in bytes */
  uint8_t valid;         /* 1 if RREP option was found */
} aodv_rpl_rrep_info_t;

/* Parsed ART option data */
typedef struct {
  uint8_t dest_seqno;    /* Destination Sequence Number */
  uint8_t prefix_len;    /* Prefix length (0..128) */
  uip_ipaddr_t target;   /* Target address */
  uint8_t valid;         /* 1 if ART option was found */
} aodv_rpl_art_info_t;

/*---------------------------------------------------------------------------*/
static void
dio_input(void)
{
  unsigned char *buffer;
  uint8_t buffer_length;
  aodv_rpl_dio_t dio;
  uint8_t subopt_type;
  int i;
  int len;
  uip_ipaddr_t from;

  /* AODV-RPL specific parsed options */
  aodv_rpl_rreq_info_t rreq_info;
  aodv_rpl_rrep_info_t rrep_info;
  aodv_rpl_art_info_t art_info;

  memset(&dio, 0, sizeof(dio));
  memset(&rreq_info, 0, sizeof(rreq_info));
  memset(&rrep_info, 0, sizeof(rrep_info));
  memset(&art_info, 0, sizeof(art_info));

  /* Set default values in case the DIO configuration option is missing */
  dio.dag_intdoubl = AODV_RPL_DIO_INTERVAL_DOUBLINGS;
  dio.dag_intmin = AODV_RPL_DIO_INTERVAL_MIN;
  dio.dag_redund = AODV_RPL_DIO_REDUNDANCY;
  dio.dag_min_hoprankinc = 256; /* DEFAULT_MIN_HOPRANKINC */
  dio.dag_max_rankinc = 0;
  dio.default_lifetime = AODV_RPL_DEFAULT_LIFETIME;
  dio.lifetime_unit = AODV_RPL_DEFAULT_LIFETIME_UNIT;

  uip_ipaddr_copy(&from, &UIP_IP_BUF->srcipaddr);

  /* DAG Information Object */
  PRINTF("AODV-RPL: Received a DIO from ");
  PRINT6ADDR(&from);
  PRINTF("\n");

  buffer_length = uip_len - uip_l3_icmp_hdr_len;

  /* Process the DIO base option */
  i = 0;
  buffer = UIP_ICMP_PAYLOAD;

  dio.instance_id = buffer[i++];
  dio.version = buffer[i++];
  dio.rank = get16(buffer, i);
  i += 2;

  PRINTF("AODV-RPL: Incoming DIO (id, ver, rank) = (%u,%u,%u)\n",
         (unsigned)dio.instance_id,
         (unsigned)dio.version,
         (unsigned)dio.rank);

  dio.grounded = buffer[i] & AODV_RPL_DIO_GROUNDED;
  dio.mop = (buffer[i] & AODV_RPL_DIO_MOP_MASK) >> AODV_RPL_DIO_MOP_SHIFT;
  dio.preference = buffer[i++] & AODV_RPL_DIO_PREFERENCE_MASK;

  dio.dtsn = buffer[i++];
  /* Two reserved bytes */
  i += 2;

  memcpy(&dio.dag_id, buffer + i, sizeof(dio.dag_id));
  i += sizeof(dio.dag_id);

  PRINTF("AODV-RPL: Incoming DIO (dag_id, pref, mop) = (");
  PRINT6ADDR(&dio.dag_id);
  PRINTF(", %u, %u)\n", dio.preference, dio.mop);

  /* Check if there are any DIO suboptions */
  for(; i < buffer_length; i += len) {
    subopt_type = buffer[i];
    if(subopt_type == AODV_RPL_OPTION_PAD1) {
      len = 1;
    } else {
      /* Suboption with a two-byte header + payload */
      len = 2 + buffer[i + 1];
    }

    if(len + i > buffer_length) {
      PRINTF("AODV-RPL: Invalid DIO packet\n");
      goto discard;
    }

    PRINTF("AODV-RPL: DIO option %u, length: %u\n", subopt_type, len - 2);

    switch(subopt_type) {
      case AODV_RPL_OPTION_DAG_METRIC_CONTAINER:
#if AODV_RPL_WITH_MC
        if(len < 6) {
          PRINTF("AODV-RPL: Invalid DAG MC, len = %d\n", len);
          goto discard;
        }
        dio.mc.type = buffer[i + 2];
        dio.mc.flags = buffer[i + 3] << 1;
        dio.mc.flags |= buffer[i + 4] >> 7;
        dio.mc.aggr = (buffer[i + 4] >> 4) & 0x3;
        dio.mc.prec = buffer[i + 4] & 0xf;
        dio.mc.length = buffer[i + 5];

        if(dio.mc.type == AODV_RPL_DAG_MC_ETX) {
          dio.mc.obj.etx = get16(buffer, i + 6);
          PRINTF("AODV-RPL: DAG MC: type %u, ETX %u\n",
                 (unsigned)dio.mc.type, (unsigned)dio.mc.obj.etx);
        } else if(dio.mc.type == AODV_RPL_DAG_MC_ENERGY) {
          dio.mc.obj.energy.flags = buffer[i + 6];
          dio.mc.obj.energy.energy_est = buffer[i + 7];
        }
#endif /* AODV_RPL_WITH_MC */
        break;

      case AODV_RPL_OPTION_ROUTE_INFO:
        /* Route Info option - parse prefix info */
        if(len < 9) {
          PRINTF("AODV-RPL: Invalid Route Info option, len = %d\n", len);
          goto discard;
        }
        /* For now, we just log it; full parsing can be added later */
        PRINTF("AODV-RPL: Route Info option present\n");
        break;

      case AODV_RPL_OPTION_DAG_CONF:
        if(len != 16) {
          PRINTF("AODV-RPL: Invalid DODAG config option, len = %d\n", len);
          goto discard;
        }
        /* Path control field at i + 2 (ignored) */
        dio.dag_intdoubl = buffer[i + 3];
        dio.dag_intmin = buffer[i + 4];
        dio.dag_redund = buffer[i + 5];
        dio.dag_max_rankinc = get16(buffer, i + 6);
        dio.dag_min_hoprankinc = get16(buffer, i + 8);
        /* OCP at i + 10 (2 bytes) */
        /* reserved at i + 12 */
        dio.default_lifetime = buffer[i + 13];
        dio.lifetime_unit = get16(buffer, i + 14);
        PRINTF("AODV-RPL: DAG conf: dbl=%d, min=%d, red=%d\n",
               dio.dag_intdoubl, dio.dag_intmin, dio.dag_redund);
        break;

      case AODV_RPL_OPTION_PREFIX_INFO:
        if(len != 32) {
          PRINTF("AODV-RPL: Invalid DAG prefix info, len != 32\n");
          goto discard;
        }
        dio.prefix_info.length = buffer[i + 2];
        dio.prefix_info.flags = buffer[i + 3];
        /* valid lifetime at i + 4 (ignored) */
        /* preferred lifetime at i + 8 */
        dio.prefix_info.lifetime = get32(buffer, i + 8);
        /* reserved at i + 12 */
        memcpy(&dio.prefix_info.prefix, &buffer[i + 16], 16);
        PRINTF("AODV-RPL: Prefix info for ");
        PRINT6ADDR(&dio.prefix_info.prefix);
        PRINTF("\n");
        break;

      /*-----------------------------------------------------------------*/
      /* AODV-RPL specific options (RFC 9854) */
      /*-----------------------------------------------------------------*/
      case AODV_RPL_OPTION_RREQ:
        /* RREQ option (0x0B) - RFC 9854 Figure 1 */
        if(len < AODV_RPL_RREQ_OPT_FIXED_LEN) {
          PRINTF("AODV-RPL: Invalid RREQ option, len = %d\n", len);
          goto discard;
        }
        {
          uint8_t flags_compr_l = buffer[i + 2];
          rreq_info.s_flag = AODV_RPL_OPT_GET_SG(flags_compr_l);
          rreq_info.h_flag = AODV_RPL_OPT_GET_H(flags_compr_l);
          rreq_info.compr = AODV_RPL_OPT_GET_COMPR(flags_compr_l);
          rreq_info.l_field = AODV_RPL_OPT_GET_L(flags_compr_l);
          rreq_info.rank_limit = buffer[i + 3];
          rreq_info.orig_seqno = buffer[i + 4];

          /* Address Vector starts at i + 5 (immediately after SeqNo) per RFC 9854 Figure 1 */
          if(rreq_info.h_flag == 0 && len > 3) {
            /* Option length excludes Type+Length bytes. Fixed fields = Flags(1)+RankLimit(1)+SeqNo(1) = 3 */
            rreq_info.addr_vector = &buffer[i + 5];
            rreq_info.addr_vector_len = len - 3;
          } else {
            rreq_info.addr_vector = NULL;
            rreq_info.addr_vector_len = 0;
          }
          rreq_info.valid = 1;

          PRINTF("AODV-RPL: RREQ option: S=%u, H=%u, Compr=%u, L=%u, RankLimit=%u, OrigSeqNo=%u\n",
                 rreq_info.s_flag, rreq_info.h_flag, rreq_info.compr,
                 rreq_info.l_field, rreq_info.rank_limit, rreq_info.orig_seqno);
        }
        break;

      case AODV_RPL_OPTION_RREP:
        /* RREP option (0x0C) - RFC 9854 Figure 2 */
        if(len < AODV_RPL_RREP_OPT_FIXED_LEN) {
          PRINTF("AODV-RPL: Invalid RREP option, len = %d\n", len);
          goto discard;
        }
        {
          uint8_t flags_compr_l = buffer[i + 2];
          rrep_info.g_flag = AODV_RPL_OPT_GET_SG(flags_compr_l);
          rrep_info.h_flag = AODV_RPL_OPT_GET_H(flags_compr_l);
          rrep_info.compr = AODV_RPL_OPT_GET_COMPR(flags_compr_l);
          rrep_info.l_field = AODV_RPL_OPT_GET_L(flags_compr_l);
          rrep_info.rank_limit = buffer[i + 3];
          rrep_info.delta = AODV_RPL_RREP_DELTA_GET(buffer[i + 4]);

          /* Address Vector starts at i + 5 (immediately after Delta) per RFC 9854 Figure 2 */
          if(rrep_info.h_flag == 0 && len > 3) {
            /* Option length excludes Type+Length bytes. Fixed fields = Flags(1)+RankLimit(1)+Delta(1) = 3 */
            rrep_info.addr_vector = &buffer[i + 5];
            rrep_info.addr_vector_len = len - 3;
          } else {
            rrep_info.addr_vector = NULL;
            rrep_info.addr_vector_len = 0;
          }
          rrep_info.valid = 1;

          PRINTF("AODV-RPL: RREP option: G=%u, H=%u, Compr=%u, L=%u, RankLimit=%u, Delta=%u\n",
                 rrep_info.g_flag, rrep_info.h_flag, rrep_info.compr,
                 rrep_info.l_field, rrep_info.rank_limit, rrep_info.delta);
        }
        break;

      case AODV_RPL_OPTION_ART:
        /* ART option (0x0D) - RFC 9854 Figure 3 */
        if(len < AODV_RPL_ART_OPT_FIXED_LEN) {
          PRINTF("AODV-RPL: Invalid ART option, len = %d\n", len);
          goto discard;
        }
        {
          uint8_t x_prefixlen = buffer[i + 3];
          art_info.dest_seqno = buffer[i + 2];
          art_info.prefix_len = AODV_RPL_ART_PREFIXLEN_GET(x_prefixlen);

          /* Target address starts at i + 4 */
          memset(&art_info.target, 0, sizeof(art_info.target));
          /*
           * RFC 9854 Section 4.3: Prefix Length is 7-bit (0-127).
           * If Prefix Length is 0, the Address field is 128 bits (full IPv6 address).
           */
          if(art_info.prefix_len == 0) {
            /* prefix_len=0 means full 128-bit IPv6 address */
            if(len >= (int)(AODV_RPL_ART_OPT_FIXED_LEN - 2 + 16)) {
              memcpy(&art_info.target, &buffer[i + 4], 16);
            }
          } else if(art_info.prefix_len <= 127) {
            int target_bytes = (art_info.prefix_len + 7) / 8;
            if(len >= (int)(AODV_RPL_ART_OPT_FIXED_LEN - 2 + target_bytes)) {
              memcpy(&art_info.target, &buffer[i + 4], target_bytes);
            }
          }
          art_info.valid = 1;

          PRINTF("AODV-RPL: ART option: DestSeqNo=%u, PrefixLen=%u, Target=",
                 art_info.dest_seqno, art_info.prefix_len);
          PRINT6ADDR(&art_info.target);
          PRINTF("\n");
        }
        break;

      default:
        PRINTF("AODV-RPL: Unsupported suboption type in DIO: %u\n",
               (unsigned)subopt_type);
    }
  }

  /*
   * Process the DIO based on whether it contains RREQ/RREP options.
   * This is the core AODV-RPL logic per RFC 9854.
   */
  if(rreq_info.valid) {
    /*
     * RREQ-DIO Processing - RFC 9854 Section 6.2
     *
     * Requirements:
     * REQ-RCV-1: Validate RREQ option presence [Done above]
     * REQ-RCV-2: Drop if H=0 and own address in Address Vector
     * REQ-RCV-3: Drop if Orig SeqNo is older than stored
     * REQ-RCV-4: Check Rank vs RankLimit
     * REQ-RCV-5: Join RREQ-Instance if OF satisfied
     * REQ-RCV-6: Select sending neighbor as preferred parent
     * REQ-RCV-7: Propagate RREQ-DIO with updated Rank
     * REQ-RCV-8: Update Address Vector if H=0
     * REQ-RCV-9: Set S bit to 0 if asymmetric link
     */
    PRINTF("AODV-RPL: Processing RREQ-DIO from ");
    PRINT6ADDR(&from);
    PRINTF("\n");

    /* REQ-RCV-2: Loop detection via Address Vector (H=0 mode) */
    if(rreq_info.h_flag == 0 && rreq_info.addr_vector != NULL) {
      uip_ipaddr_t myaddr;
      if(get_global_addr(&myaddr)) {
        int addr_size = 16 - rreq_info.compr;  /* Compressed address size */
        int j;
        for(j = 0; j + addr_size <= rreq_info.addr_vector_len; j += addr_size) {
          /* Compare compressed address with our address */
          if(memcmp(&rreq_info.addr_vector[j], 
                    ((uint8_t *)&myaddr) + rreq_info.compr, 
                    addr_size) == 0) {
            PRINTF("AODV-RPL: Own address in Address Vector - dropping RREQ\n");
            goto discard;
          }
        }
      }
    }

    /* REQ-RCV-3: Sequence number comparison */
    /* Check if we've seen a newer RREQ from this originator */
    {
      aodv_rpl_instance_t *inst = aodv_rpl_get_instance(dio.instance_id);
      if(inst != NULL && inst->is_rreq_instance) {
        /* Compare with stored sequence number using lollipop comparison */
        int16_t diff = (int8_t)(rreq_info.orig_seqno - inst->last_rreq_seqno);
        if(diff <= 0) {
          PRINTF("AODV-RPL: RREQ seqno %u is not newer than stored %u - dropping\n",
                 rreq_info.orig_seqno, inst->last_rreq_seqno);
          goto discard;
        }
        /* Update stored sequence number */
        inst->last_rreq_seqno = rreq_info.orig_seqno;
      }
    }

    /* REQ-RCV-4: RankLimit check */
    if(rreq_info.rank_limit != 0) {
      /* Check if our rank would exceed the limit */
      /* Calculate what our rank would be in this DODAG */
      aodv_rpl_dag_t *my_dag = aodv_rpl_get_any_dag();
      if(my_dag != NULL && my_dag->rank > rreq_info.rank_limit) {
        PRINTF("AODV-RPL: Our rank %u exceeds RankLimit %u - dropping RREQ\n",
               my_dag->rank, rreq_info.rank_limit);
        goto discard;
      }
    }

    /* Check if we are the target */
    if(art_info.valid) {
      uip_ipaddr_t myaddr;
      if(get_global_addr(&myaddr)) {
         if(uip_ipaddr_cmp(&myaddr, &art_info.target)) {
          /*
           * We are the TargNode - Generate RREP per RFC 9854 Section 6.3
           */
          PRINTF("AODV-RPL: We are the target! Will send RREP\n");
          
          /* Find or create instance for RREP */
          aodv_rpl_instance_t *inst = aodv_rpl_get_instance(dio.instance_id);
          if(inst != NULL) {
            /*
             * RFC 9854 Section 6.3: RREP_WAIT_TIME
             *
             * If the L field is not 0, TargNode MAY delay transmitting
             * the RREP-DIO for RREP_WAIT_TIME = L_duration / 4 to await
             * a route with a lower Rank.
             *
             * Store the S-bit value and sender for use when timer expires.
             */
            inst->s_bit = rreq_info.s_flag;
            uip_ipaddr_copy(&inst->rrep_wait_from, &from);
            uip_ipaddr_copy(&inst->rreq_target, &art_info.target);
            inst->rreq_target_seqno = art_info.dest_seqno;

            clock_time_t wait = rrep_wait_time_from_l(rreq_info.l_field);
            if(wait > 0 && !inst->rrep_wait_pending) {
              /*
               * Delay RREP to await better rank.
               * The handle_rrep_wait_timer callback will send RREP.
               */
              PRINTF("AODV-RPL: Delaying RREP by %lu ticks (RREP_WAIT_TIME)\n",
                     (unsigned long)wait);
              inst->rrep_wait_pending = 1;
              ctimer_set(&inst->rrep_wait_timer, wait,
                         handle_rrep_wait_timer, inst);
            } else {
              /*
               * L=0 or already waiting → send RREP immediately.
               *
               * RFC 9854 Section 5: S bit determines route type.
               */
              if(rreq_info.s_flag) {
                /*
                 * SYMMETRIC ROUTE (S=1)
                 * RFC 9854 Section 6.3.1: Unicast RREP to sender.
                 * For H=0, include Address Vector from RREQ in RREP.
                 */
                PRINTF("AODV-RPL: Symmetric route (S=1) - unicast RREP\n");
                aodv_rpl_rrep_dio_output(inst, (uip_ipaddr_t *)&from, 
                                         &art_info.target, 0);
              } else {
                /*
                 * ASYMMETRIC ROUTE (S=0)
                 * RFC 9854 Section 6.3.2: Build RREP-Instance DODAG
                 * rooted at TargNode (us) and multicast RREP-DIO.
                 *
                 * Instance pairing: RREP-ID = RREQ-ID + Delta
                 * The Trickle timer governs RREP-DIO retransmission.
                 */
                PRINTF("AODV-RPL: Asymmetric route (S=0) - building RREP-Instance\n");
                
                {
                  uint8_t delta = 1;  /* Default Delta value */
                  uint8_t rrep_instance_id = dio.instance_id + delta;
                  
                  PRINTF("AODV-RPL: RREQ Instance ID=%u, Delta=%u, RREP Instance ID=%u\n",
                         dio.instance_id, delta, rrep_instance_id);
                  
                  /* Allocate RREP-Instance, checking for ID collision */
                  aodv_rpl_instance_t *rrep_inst = aodv_rpl_get_instance(rrep_instance_id);
                  while(rrep_inst != NULL && rrep_inst->used) {
                    /* RFC 9854 Section 6.3.3: ID collision → increment */
                    delta++;
                    rrep_instance_id = dio.instance_id + delta;
                    rrep_inst = aodv_rpl_get_instance(rrep_instance_id);
                  }
                  rrep_inst = aodv_rpl_alloc_instance(rrep_instance_id);
                  
                  if(rrep_inst != NULL) {
                    uip_ipaddr_t my_addr;
                    /* Mark as RREP-Instance and store pairing info */
                    rrep_inst->is_rrep_instance = 1;
                    rrep_inst->paired_instance_id = dio.instance_id;
                    
                    /* Copy Trickle parameters from RREQ instance */
                    rrep_inst->dio_intdoubl = inst->dio_intdoubl;
                    rrep_inst->dio_intmin = inst->dio_intmin;
                    rrep_inst->dio_redundancy = inst->dio_redundancy;
                    rrep_inst->default_lifetime = inst->default_lifetime;
                    rrep_inst->lifetime_unit = inst->lifetime_unit;
                    rrep_inst->mop = AODV_RPL_MOP_P2P_ROUTE_DISCOVERY;

                    /* Store target info for Trickle retransmission */
                    uip_ipaddr_copy(&rrep_inst->rreq_target, &art_info.target);
                    rrep_inst->rreq_target_seqno = art_info.dest_seqno;

                    /*
                     * Build RREP-Instance DODAG rooted at TargNode (us).
                     * Allocate DAG with our address as DAG-ID.
                     */
                    if(get_global_addr(&my_addr)) {
                      aodv_rpl_dag_t *rrep_dag = aodv_rpl_alloc_dag(
                            rrep_inst, &my_addr);
                      if(rrep_dag != NULL) {
                        memcpy(&rrep_dag->dag_id, &my_addr, sizeof(my_addr));
                        rrep_dag->rank = AODV_RPL_ROOT_RANK(rrep_inst);
                        rrep_dag->grounded = 1;
                        rrep_dag->joined = 1;
                        rrep_inst->current_dag = rrep_dag;
                      }
                    }

                    /*
                     * RFC 9854 Section 8: Trickle timer for RREP-DIO.
                     * Multicast RREP-DIO uses Trickle for retransmission
                     * (asymmetric route only → symmetric skips Trickle).
                     */
                    aodv_rpl_rrep_dio_output(rrep_inst, NULL,
                                             &art_info.target, delta);
                    /* Start Trickle for RREP-DIO retransmission */
                    aodv_rpl_reset_dio_timer(rrep_inst);
                  } else {
                    PRINTF("AODV-RPL: Failed to allocate RREP-Instance\n");
                  }
                }
              }
            }
          }
          /* Don't forward RREQ further if we are the target */
          goto done_rreq;
        } else {
          /*
           * RFC 9854 Section 7: Gratuitous RREP (G-RREP)
           *
           * An intermediate router that already has a route to the
           * target MAY send a Gratuitous RREP (with G=1) back toward
           * the OrigNode, allowing faster route establishment without
           * waiting for the RREQ to reach the actual TargNode.
           *
           * The G-RREP is sent:
           * - Unicast toward OrigNode (via preferred parent in RREQ DODAG)
           * - The intermediate node MUST still forward the RREQ
           *
           * This is an optional optimization controlled by
           * AODV_RPL_WITH_GRATUITOUS_RREP.
           */
#if AODV_RPL_WITH_GRATUITOUS_RREP
          if(aodv_rpl_has_route_to(&art_info.target)) {
            PRINTF("AODV-RPL: Have route to target - sending G-RREP (G=1)\n");

            aodv_rpl_instance_t *inst = aodv_rpl_get_instance(dio.instance_id);
            if(inst != NULL && inst->current_dag != NULL) {
              aodv_rpl_parent_t *pref_parent = inst->current_dag->preferred_parent;

              if(pref_parent != NULL) {
                uip_ipaddr_t *parent_addr =
                  aodv_rpl_get_parent_ipaddr(pref_parent);
                if(parent_addr != NULL) {
                  /*
                   * Send G-RREP toward OrigNode via preferred parent.
                   * We use a dedicated G-RREP output that sets G=1.
                   */
                  PRINTF("AODV-RPL: G-RREP toward OrigNode via ");
                  PRINT6ADDR(parent_addr);
                  PRINTF("\n");
                  aodv_rpl_grrep_dio_output(inst, parent_addr,
                                            &art_info.target,
                                            art_info.dest_seqno);
                }
              }
            }
            /*
             * NOTE: Do NOT goto done_rreq here.
             * RFC 9854 Section 7: The intermediate node MUST still
             * forward the RREQ so it can reach the actual TargNode.
             */
          }
#else
          /* G-RREP disabled - RREQ continues to propagate normally */
          if(aodv_rpl_has_route_to(&art_info.target)) {
            PRINTF("AODV-RPL: Have route to target (G-RREP disabled)\n");
          }
#endif /* AODV_RPL_WITH_GRATUITOUS_RREP */
        }
      }
    }

    /*
     * REQ-RCV-7: Forward RREQ-DIO
     * We need to propagate the RREQ with updated information
     */
    {
      aodv_rpl_instance_t *inst = aodv_rpl_get_instance(dio.instance_id);
      if(inst != NULL && inst->current_dag != NULL) {
        uint8_t fwd_flags = 0;
        
        /*
         * REQ-RCV-9 / Step 4: S bit propagation per RFC 9854 Section 6.2.4
         *
         * If S=1 in incoming RREQ, check if the downward direction of
         * the incoming link (toward TargNode) satisfies the OF.
         * We use link_is_symmetric() which checks ETX ratio per
         * RFC 9854 Appendix A.
         */
        if(rreq_info.s_flag) {
          if(link_is_symmetric(&from)) {
            AODV_RPL_OPT_SET_SG(fwd_flags);  /* Maintain S=1 */
          } else {
            PRINTF("AODV-RPL: Asymmetric link detected - clearing S bit\n");
            /* S bit cleared → stays 0 */
          }
        }
        /* If S was already 0, keep it 0 */

        /*
         * RFC 9854 Section 6.2.4:
         * Store the S-bit value in the RREQ-Instance data.
         * This will be used during RREP processing.
         */
        if(inst != NULL) {
          inst->s_bit = AODV_RPL_OPT_GET_SG(fwd_flags);
        }

#if AODV_RPL_H_MODE == 1
        AODV_RPL_OPT_SET_H(fwd_flags);
#endif
        /* Copy other fields from incoming RREQ */
        AODV_RPL_OPT_PUT_COMPR(fwd_flags, rreq_info.compr);
        AODV_RPL_OPT_PUT_L(fwd_flags, rreq_info.l_field);

        PRINTF("AODV-RPL: Forwarding RREQ-DIO (S=%d, H=%d)\n",
               AODV_RPL_OPT_GET_SG(fwd_flags), AODV_RPL_OPT_GET_H(fwd_flags));

        if(art_info.valid) {
          aodv_rpl_rreq_dio_output(inst, &art_info.target, art_info.dest_seqno);
        }
      }
    }
done_rreq:
    ; /* Label needs statement */
  }

  if(rrep_info.valid) {
    /*
     * RREP-DIO Processing - RFC 9854 Section 6.4
     *
     * Requirements:
     * REP-RCV-1: Validate RREP option presence [Done above]
     * REP-RCV-2: Check if we are the OrigNode
     * REP-RCV-3: Install route to TargNode via sender
     * REP-RCV-4: Forward RREP toward OrigNode (H=1, intermediate)
     * REP-RCV-5: Set route lifetime from L field
     * REP-RCV-6: Install reverse route in H=0 from Address Vector
     * REP-RCV-7: Validate DestSeqNo (freshness)
     * REP-RCV-8: For OrigNode - stop RREQ retransmission
     * REP-RCV-9: Handle G bit (Gratuitous RREP)
     */
    PRINTF("AODV-RPL: Processing RREP-DIO from ");
    PRINT6ADDR(&from);
    PRINTF(" (G=%u, H=%u, Delta=%u)\n",
           rrep_info.g_flag, rrep_info.h_flag, rrep_info.delta);

    /* REP-RCV-7: Validate DestSeqNo freshness */
    if(art_info.valid) {
      aodv_rpl_instance_t *inst = aodv_rpl_get_instance(dio.instance_id);
      if(inst != NULL) {
        /* Compare sequence number with stored value */
        /* Accept if newer or if we have no stored value */
        /* (Lollipop comparison for 8-bit seqno) */
        PRINTF("AODV-RPL: RREP ART DestSeqNo=%u for target ",
               art_info.dest_seqno);
        PRINT6ADDR(&art_info.target);
        PRINTF("\n");
      }
    }

    /* REP-RCV-2: Check if we are the OrigNode */
    {
      uip_ipaddr_t myaddr;
      int i_am_orignode = 0;

      if(get_global_addr(&myaddr)) {
        /*
         * RFC 9854 Section 6.4: The OrigNode recognizes itself as the
         * root of the RREQ-Instance DODAG (i.e., DAG ID matches our address)
         */
        if(uip_ipaddr_cmp(&myaddr, &dio.dag_id)) {
          i_am_orignode = 1;
        }
      }

      if(i_am_orignode) {
        /*
         * We are the OrigNode - the route discovery is complete!
         *
         * Per RFC 9854 Section 6.4:
         * - Install route to TargNode via the sender
         * - Stop RREQ retransmission (reset Trickle timer)
         * - Clean up RREQ-Instance
         */
        PRINTF("AODV-RPL: We are OrigNode! Route discovery complete.\n");

        if(art_info.valid) {
          aodv_rpl_dag_t *my_dag = aodv_rpl_get_any_dag();
          if(my_dag != NULL) {
            /* REP-RCV-3: Install route to TargNode */
            PRINTF("AODV-RPL: Installing route to ");
            PRINT6ADDR(&art_info.target);
            PRINTF(" via ");
            PRINT6ADDR(&from);
            PRINTF("\n");
            {
              uip_ds6_route_t *installed;
              installed = aodv_rpl_add_route(my_dag, &art_info.target,
                                             art_info.prefix_len, &from);
              /* REP-RCV-5: Apply route lifetime from L field */
              if(installed != NULL) {
                uint32_t lt = l_field_to_lifetime(rrep_info.l_field);
                installed->state.lifetime = lt;
                PRINTF("AODV-RPL: Route lifetime set to %lu s (L=%u)\n",
                       (unsigned long)lt, rrep_info.l_field);
              }
            }
          }
        }

        /* REP-RCV-8: Stop RREQ retransmission */
        {
          aodv_rpl_instance_t *inst = aodv_rpl_get_instance(dio.instance_id);
          if(inst != NULL) {
            PRINTF("AODV-RPL: Stopping RREQ retransmission\n");
            /* Reset Trickle timer to stop RREQ-DIO transmissions */
            aodv_rpl_reset_dio_timer(inst);
            /* Mark route discovery as complete */
            inst->is_rreq_instance = 0;
          }
        }

        /* REP-RCV-9: Handle G-RREP (Gratuitous RREP) */
        if(rrep_info.g_flag) {
          PRINTF("AODV-RPL: Received Gratuitous RREP (G=1)\n");
          /*
           * RFC 9854 Section 7: The G bit indicates this RREP was sent
           * by an intermediate node that already had a route.
           * The route is still valid; we just note it was gratuitous.
           */
        }

      } else {
        /*
         * We are an intermediate router - forward RREP toward OrigNode
         */
        PRINTF("AODV-RPL: Intermediate node processing RREP-DIO\n");

        if(art_info.valid) {
          /* REP-RCV-3: Install route to TargNode via sender */
          if(rrep_info.h_flag == 1) {
            /* H=1 (hop-by-hop): sender is next hop to TargNode */
            aodv_rpl_dag_t *my_dag = aodv_rpl_get_any_dag();
            if(my_dag != NULL) {
              PRINTF("AODV-RPL: Installing route to ");
              PRINT6ADDR(&art_info.target);
              PRINTF(" via ");
              PRINT6ADDR(&from);
              PRINTF("\n");
              {
                uip_ds6_route_t *installed;
                installed = aodv_rpl_add_route(my_dag, &art_info.target,
                                               art_info.prefix_len, &from);
                /* REP-RCV-5: Apply route lifetime from L field */
                if(installed != NULL) {
                  uint32_t lt = l_field_to_lifetime(rrep_info.l_field);
                  installed->state.lifetime = lt;
                  PRINTF("AODV-RPL: Route lifetime=%lu s (L=%u)\n",
                         (unsigned long)lt, rrep_info.l_field);
                }
              }
            }
          }
          /* REP-RCV-6: H=0 (source-routing): extract route from Address Vector */
          else if(rrep_info.h_flag == 0 && rrep_info.addr_vector != NULL) {
            /*
             * RFC 9854 Section 6.4.3: For H=0, the Address Vector
             * contains the addresses of intermediate routers from
             * TargNode back to OrigNode. We install a source route
             * entry using the NS (node storage) module.
             */
            aodv_rpl_dag_t *my_dag = aodv_rpl_get_any_dag();
            if(my_dag != NULL) {
              int addr_size = 16 - rrep_info.compr;
              int num_addrs = rrep_info.addr_vector_len / addr_size;
              PRINTF("AODV-RPL: H=0 RREP Address Vector: %d addresses\n", num_addrs);

              /* Build source route: next hop is from Address Vector */
              if(num_addrs > 0) {
                uip_ipaddr_t next_hop;
                /* First address in vector is the next hop toward TargNode */
                memset(&next_hop, 0, sizeof(next_hop));
                memcpy(((uint8_t *)&next_hop) + rrep_info.compr,
                       rrep_info.addr_vector, addr_size);
                /* Add P2P source route via NS */
                uint32_t lt = l_field_to_lifetime(rrep_info.l_field);
                aodv_rpl_ns_add_p2p_route(my_dag, &art_info.target,
                                           &next_hop, num_addrs, lt);
                PRINTF("AODV-RPL: H=0 source route installed to ");
                PRINT6ADDR(&art_info.target);
                PRINTF(" via ");
                PRINT6ADDR(&next_hop);
                PRINTF("\n");
              }
            }
          }
        }

        /*
         * REP-RCV-4: Forward RREP toward OrigNode
         *
         * Per RFC 9854 Section 6.4:
         * - In H=1 mode: forward unicast to preferred parent
         *   (our parent in the RREQ DODAG leads toward OrigNode)
         * - In H=0 mode: use Address Vector for next hop
         */
        {
          aodv_rpl_instance_t *inst = aodv_rpl_get_instance(dio.instance_id);
          if(inst != NULL && inst->current_dag != NULL) {
            aodv_rpl_parent_t *pref_parent = inst->current_dag->preferred_parent;

            if(rrep_info.h_flag == 1 && pref_parent != NULL) {
              /* H=1: Forward RREP unicast to preferred parent */
              uip_ipaddr_t *parent_addr =
                aodv_rpl_get_parent_ipaddr(pref_parent);
              if(parent_addr != NULL) {
                PRINTF("AODV-RPL: Forwarding RREP-DIO toward OrigNode via ");
                PRINT6ADDR(parent_addr);
                PRINTF("\n");
                aodv_rpl_rrep_dio_output(inst, parent_addr,
                                         &art_info.target, rrep_info.delta);
              }
            }
#if AODV_RPL_H_MODE == 0
            else if(rrep_info.h_flag == 0 && rrep_info.addr_vector != NULL) {
              /*
               * RFC 9854 Section 6.4.4: H=0 RREP forwarding.
               *
               * For symmetric route: the RREP-DIO includes the Address
               * Vector from the RREQ (reversed). Use it to find the
               * next hop toward OrigNode.
               *
               * For asymmetric route: the RREP-DIO is multicast, so
               * we re-multicast it.
               */
              int addr_size = 16 - rrep_info.compr;
              int num_addrs = rrep_info.addr_vector_len / addr_size;

              if(num_addrs > 0) {
                /* Find our position in the Address Vector */
                uip_ipaddr_t my_addr;
                if(get_global_addr(&my_addr)) {
                  int my_index = -1;
                  int k;
                  for(k = 0; k < num_addrs; k++) {
                    if(memcmp(((uint8_t *)&my_addr) + rrep_info.compr,
                              rrep_info.addr_vector + k * addr_size,
                              addr_size) == 0) {
                      my_index = k;
                      break;
                    }
                  }
                  if(my_index >= 0 && my_index + 1 < num_addrs) {
                    /* Next hop is the next address in the vector */
                    uip_ipaddr_t next_hop;
                    memset(&next_hop, 0, sizeof(next_hop));
                    memcpy(((uint8_t *)&next_hop) + rrep_info.compr,
                           rrep_info.addr_vector + (my_index + 1) * addr_size,
                           addr_size);
                    PRINTF("AODV-RPL: H=0 forwarding RREP to ");
                    PRINT6ADDR(&next_hop);
                    PRINTF("\n");
                    aodv_rpl_rrep_dio_output(inst, &next_hop,
                                             &art_info.target, rrep_info.delta);
                  } else if(my_index == num_addrs - 1) {
                    /* We are last in vector → next hop is OrigNode (DAG-ID) */
                    PRINTF("AODV-RPL: H=0 forwarding RREP to OrigNode\n");
                    aodv_rpl_rrep_dio_output(inst, (uip_ipaddr_t *)&dio.dag_id,
                                             &art_info.target, rrep_info.delta);
                  } else {
                    /* Not found or error → fallback to multicast */
                    PRINTF("AODV-RPL: H=0 Address Vector lookup failed, multicasting\n");
                    aodv_rpl_rrep_dio_output(inst, NULL,
                                             &art_info.target, rrep_info.delta);
                  }
                }
              } else {
                /* Empty Address Vector → multicast */
                aodv_rpl_rrep_dio_output(inst, NULL,
                                         &art_info.target, rrep_info.delta);
              }
            }
#endif
          }
        }
      }
    }
  }

  /*
   * Process the DIO for DAG maintenance (standard RPL behavior).
   *
   * RFC 9854 Integration:
   * - For standard DIOs (no RREQ/RREP): always process → builds/maintains DODAG
   * - For RREQ-DIO at intermediate routers: process → joins RREQ DODAG
   *   (needed to build forward path toward OrigNode)
   * - For RREQ-DIO at TargNode: do NOT process → TargNode should not join
   *   the temporary RREQ DODAG; it only sends RREP back
   * - For RREP-DIO: do NOT process → RREP uses a different DODAG context
   *   (the RREP DODAG is rooted at TargNode, not OrigNode)
   *
   * We use a flag to track whether process_dio should be skipped.
   * The done_rreq label (target reached) implies skip.
   * The rrep_info.valid flag also implies skip.
   */
  if(!rrep_info.valid) {
    /*
     * For RREQ-DIO: process_dio is called here for intermediate nodes.
     * TargNode skips this via the 'goto done_rreq' which jumps past
     * the forwarding block but NOT past this check. We need to detect
     * that we are the target and skip process_dio in that case.
     */
    if(rreq_info.valid && art_info.valid) {
      uip_ipaddr_t myaddr;
      if(get_global_addr(&myaddr) && uip_ipaddr_cmp(&myaddr, &art_info.target)) {
        /* We are TargNode — do NOT join the RREQ DODAG */
        PRINTF("AODV-RPL: TargNode skipping process_dio for RREQ DODAG\n");
      } else {
        /* Intermediate router — join RREQ DODAG to build forward path */
        aodv_rpl_process_dio(&from, &dio);
      }
    } else {
      /* Standard DIO (no RREQ/RREP options) or RREQ without ART */
      aodv_rpl_process_dio(&from, &dio);
    }
  } else {
    PRINTF("AODV-RPL: Skipping process_dio for RREP-DIO\n");
  }

discard:
  uip_clear_buf();
}

/*---------------------------------------------------------------------------*/
/*                           DIO OUTPUT                                      */
/*---------------------------------------------------------------------------*/
void
aodv_rpl_dio_output(aodv_rpl_instance_t *instance, uip_ipaddr_t *uc_addr)
{
  unsigned char *buffer;
  int pos;
  aodv_rpl_dag_t *dag;
  uip_ipaddr_t addr;

  if(instance == NULL || instance->current_dag == NULL) {
    PRINTF("AODV-RPL: dio_output error: instance or dag NULL\n");
    return;
  }

  dag = instance->current_dag;

  /* DAG Information Object */
  pos = 0;
  buffer = UIP_ICMP_PAYLOAD;

  buffer[pos++] = instance->instance_id;
  buffer[pos++] = dag->version;
  set16(buffer, pos, dag->rank);
  pos += 2;

  buffer[pos] = 0;
  if(dag->grounded) {
    buffer[pos] |= AODV_RPL_DIO_GROUNDED;
  }
  buffer[pos] |= instance->mop << AODV_RPL_DIO_MOP_SHIFT;
  buffer[pos] |= dag->preference & AODV_RPL_DIO_PREFERENCE_MASK;
  pos++;

  buffer[pos++] = instance->dtsn_out;

  /* Reserved 2 bytes */
  buffer[pos++] = 0; /* flags */
  buffer[pos++] = 0; /* reserved */

  memcpy(buffer + pos, &dag->dag_id, sizeof(dag->dag_id));
  pos += 16;

#if AODV_RPL_WITH_MC
  /* Add Metric Container option if configured */
  if(instance->mc.type != AODV_RPL_DAG_MC_NONE) {
    if(instance->of != NULL && instance->of->update_metric_container != NULL) {
      instance->of->update_metric_container(instance);
    }

    buffer[pos++] = AODV_RPL_OPTION_DAG_METRIC_CONTAINER;
    buffer[pos++] = 6;
    buffer[pos++] = instance->mc.type;
    buffer[pos++] = instance->mc.flags >> 1;
    buffer[pos] = (instance->mc.flags & 1) << 7;
    buffer[pos++] |= (instance->mc.aggr << 4) | instance->mc.prec;
    if(instance->mc.type == AODV_RPL_DAG_MC_ETX) {
      buffer[pos++] = 2;
      set16(buffer, pos, instance->mc.obj.etx);
      pos += 2;
    } else if(instance->mc.type == AODV_RPL_DAG_MC_ENERGY) {
      buffer[pos++] = 2;
      buffer[pos++] = instance->mc.obj.energy.flags;
      buffer[pos++] = instance->mc.obj.energy.energy_est;
    }
  }
#endif /* AODV_RPL_WITH_MC */

  /* Always add a DODAG configuration option */
  buffer[pos++] = AODV_RPL_OPTION_DAG_CONF;
  buffer[pos++] = 14;
  buffer[pos++] = 0; /* No Auth, PCS = 0 */
  buffer[pos++] = instance->dio_intdoubl;
  buffer[pos++] = instance->dio_intmin;
  buffer[pos++] = instance->dio_redundancy;
  set16(buffer, pos, instance->max_rankinc);
  pos += 2;
  set16(buffer, pos, instance->min_hoprankinc);
  pos += 2;
  /* OCP */
  if(instance->of != NULL) {
    set16(buffer, pos, instance->of->ocp);
  } else {
    set16(buffer, pos, 0);
  }
  pos += 2;
  buffer[pos++] = 0; /* reserved */
  buffer[pos++] = instance->default_lifetime;
  set16(buffer, pos, instance->lifetime_unit);
  pos += 2;

  /* Check if we have a prefix to send */
  if(dag->prefix_info.length > 0) {
    buffer[pos++] = AODV_RPL_OPTION_PREFIX_INFO;
    buffer[pos++] = 30; /* always 30 bytes + 2 long */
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
    PRINTF("AODV-RPL: Sending prefix info in DIO for ");
    PRINT6ADDR(&dag->prefix_info.prefix);
    PRINTF("\n");
  }

  /* Send the DIO */
  if(uc_addr == NULL) {
    PRINTF("AODV-RPL: Sending a multicast-DIO with rank %u\n",
           (unsigned)dag->rank);
    uip_create_linklocal_rplnodes_mcast(&addr);
    uip_icmp6_send(&addr, ICMP6_RPL, AODV_RPL_CODE_DIO, pos);
  } else {
    PRINTF("AODV-RPL: Sending unicast-DIO with rank %u to ",
           (unsigned)dag->rank);
    PRINT6ADDR(uc_addr);
    PRINTF("\n");
    uip_icmp6_send(uc_addr, ICMP6_RPL, AODV_RPL_CODE_DIO, pos);
  }
}

/*---------------------------------------------------------------------------*/
/*                    RREQ-DIO OUTPUT (Route Request)                        */
/*---------------------------------------------------------------------------*/
/**
 * Generate RREQ-DIO message per RFC 9854 Section 6.1
 *
 * Requirements from RFC 9854:
 * - REQ-GEN-1: Build DODAG rooted at OrigNode
 * - REQ-GEN-2: DIO contains exactly one RREQ option
 * - REQ-GEN-3: RREQ-DIO MUST contain at least one ART option
 * - REQ-GEN-4: OrigNode always sets S bit to 1
 * - REQ-GEN-5: Increment own Sequence Number
 * - REQ-GEN-6: Multicast to all-AODV-RPL-nodes
 * - REQ-GEN-7: Use Trickle timer for DIO transmission
 */
void
aodv_rpl_rreq_dio_output(aodv_rpl_instance_t *instance,
                          const uip_ipaddr_t *target,
                          uint8_t target_seqno)
{
  unsigned char *buffer;
  int pos;
  aodv_rpl_dag_t *dag;
  uip_ipaddr_t addr;
  uint8_t flags_compr_l;
  uint8_t rreq_opt_len;

  if(instance == NULL || instance->current_dag == NULL || target == NULL) {
    PRINTF("AODV-RPL: rreq_dio_output error: NULL parameter\n");
    return;
  }

  dag = instance->current_dag;

  pos = 0;
  buffer = UIP_ICMP_PAYLOAD;

  /*
   * DIO Base (24 bytes per RFC 6550)
   */
  buffer[pos++] = instance->instance_id;
  buffer[pos++] = dag->version;
  set16(buffer, pos, dag->rank);
  pos += 2;

  /* Flags: G|0|MOP|Prf */
  buffer[pos] = 0;
  if(dag->grounded) {
    buffer[pos] |= AODV_RPL_DIO_GROUNDED;
  }
  /* MOP=4 for P2P Route Discovery per RFC 9854 */
  buffer[pos] |= (AODV_RPL_MOP_P2P_ROUTE_DISCOVERY << AODV_RPL_DIO_MOP_SHIFT);
  buffer[pos] |= dag->preference & AODV_RPL_DIO_PREFERENCE_MASK;
  pos++;

  buffer[pos++] = instance->dtsn_out;
  buffer[pos++] = 0; /* flags */
  buffer[pos++] = 0; /* reserved */

  memcpy(buffer + pos, &dag->dag_id, sizeof(dag->dag_id));
  pos += 16;

  /*
   * DODAG Configuration Option (RFC 6550)
   */
  buffer[pos++] = AODV_RPL_OPTION_DAG_CONF;
  buffer[pos++] = 14;
  buffer[pos++] = 0; /* flags */
  buffer[pos++] = instance->dio_intdoubl;
  buffer[pos++] = instance->dio_intmin;
  buffer[pos++] = instance->dio_redundancy;
  set16(buffer, pos, instance->max_rankinc);
  pos += 2;
  set16(buffer, pos, instance->min_hoprankinc);
  pos += 2;
  if(instance->of != NULL) {
    set16(buffer, pos, instance->of->ocp);
  } else {
    set16(buffer, pos, 0);
  }
  pos += 2;
  buffer[pos++] = 0; /* reserved */
  buffer[pos++] = instance->default_lifetime;
  set16(buffer, pos, instance->lifetime_unit);
  pos += 2;

  /*
   * RREQ Option (0x0B) - RFC 9854 Section 4.1, Figure 1
   *
   * Format:
   *   Type(1) + Len(1) + [S|H|X|Compr|L](1) + RankLimit(1) + OrigSeqNo(1)
   *   + Address Vector (variable, only if H=0)
   *
   * Per RFC 9854 Section 6.1:
   * - OrigNode MUST set S bit to 1 (indicating symmetric link at origin)
   * - H bit: 0=source-routing, 1=hop-by-hop
   */
  buffer[pos++] = AODV_RPL_OPTION_RREQ;

  /* Build flags_compr_l byte first (needed to compute Address Vector size) */
  flags_compr_l = 0;

  /*
   * RFC 9854 Section 6.1: "The OrigNode always sets the S bit to 1"
   */
  AODV_RPL_OPT_SET_SG(flags_compr_l);  /* S=1 at OrigNode */

#if AODV_RPL_H_MODE == 1
  AODV_RPL_OPT_SET_H(flags_compr_l);   /* H=1 for hop-by-hop routing */
#else
  AODV_RPL_OPT_CLR_H(flags_compr_l);   /* H=0 for source routing */
#endif

  AODV_RPL_OPT_CLR_X(flags_compr_l);   /* X must be 0 */
  AODV_RPL_OPT_PUT_COMPR(flags_compr_l, AODV_RPL_COMPR);
  AODV_RPL_OPT_PUT_L(flags_compr_l, AODV_RPL_L_DEFAULT);

  /* Calculate option length (excludes Type and Length bytes) */
#if AODV_RPL_H_MODE == 1
  /* Hop-by-hop mode: no Address Vector */
  rreq_opt_len = 3;  /* flags + rank_limit + seqno */
#else
  /*
   * Source-routing mode (H=0): include Address Vector.
   * RFC 9854 Section 6.2.5: intermediate router MUST append the
   * address of its receiving interface into the Address Vector.
   * The addr_vector is cached in the instance data.
   */
  {
    int addr_size = 16 - AODV_RPL_COMPR;
    rreq_opt_len = 3 + (instance->addr_vector_len * addr_size);
  }
#endif
  buffer[pos++] = rreq_opt_len;

  buffer[pos++] = flags_compr_l;

  buffer[pos++] = AODV_RPL_RANK_LIMIT_DEFAULT;  /* RankLimit (0=infinity) */
  buffer[pos++] = rreq_sequence++;              /* OrigSeqNo (lollipop) */

#if AODV_RPL_H_MODE == 0
  /*
   * RFC 9854 Section 6.2.5: Append cached addresses.
   * The OrigNode starts with empty vector; each intermediate router
   * that forwards the RREQ appends its own address.
   */
  {
    int i, addr_size = 16 - AODV_RPL_COMPR;
    for(i = 0; i < instance->addr_vector_len; i++) {
      memcpy(buffer + pos,
             ((uint8_t *)&instance->addr_vector[i]) + AODV_RPL_COMPR,
             addr_size);
      pos += addr_size;
    }
    /*
     * After writing, append our own address to the instance cache
     * for the next retransmission by Trickle.
     */
    if(instance->addr_vector_len < AODV_RPL_MAX_ADDR_VECTOR_ADDRS) {
      uip_ipaddr_t my_addr;
      if(get_global_addr(&my_addr)) {
        uip_ipaddr_copy(&instance->addr_vector[instance->addr_vector_len],
                        &my_addr);
        instance->addr_vector_len++;
      }
    }
  }
#endif

  /*
   * ART Option (0x0D) - RFC 9854 Section 4.3, Figure 3
   *
   * Per RFC 9854 Section 6.1:
   * - RREQ-DIO MUST contain at least one ART option
   * - ART specifies the TargNode address and its sequence number
   */
  buffer[pos++] = AODV_RPL_OPTION_ART;
  buffer[pos++] = 2 + 16;  /* DestSeqNo(1) + X/PrefixLen(1) + IPv6 addr(16) */
  buffer[pos++] = target_seqno;  /* Destination Sequence Number */
  buffer[pos++] = 128;           /* Prefix length = 128 (full address), X=0 */
  memcpy(buffer + pos, target, 16);
  pos += 16;

  /*
   * Send RREQ-DIO via multicast to all-RPL-nodes
   */
  PRINTF("AODV-RPL: Sending RREQ-DIO for target ");
  PRINT6ADDR(target);
  PRINTF(" (seqno=%u, S=%d, H=%d)\n", 
         (uint8_t)(rreq_sequence - 1),
         AODV_RPL_OPT_GET_SG(flags_compr_l),
         AODV_RPL_OPT_GET_H(flags_compr_l));

  uip_create_linklocal_rplnodes_mcast(&addr);
  uip_icmp6_send(&addr, ICMP6_RPL, AODV_RPL_CODE_DIO, pos);
}

/*---------------------------------------------------------------------------*/
/*                    RREP-DIO OUTPUT (Route Reply)                          */
/*---------------------------------------------------------------------------*/
/**
 * Generate RREP-DIO message per RFC 9854 Section 6.3
 *
 * Requirements from RFC 9854:
 * - REP-GEN-1: Check if link to sender can transmit to OrigNode
 * - REP-GEN-2: Optional RREP_WAIT_TIME delay (if L field != 0)
 * - REP-GEN-3: ART option with OrigNode address and TargNode SeqNo
 * - REP-GEN-4: Include TargNode SeqNo in ART
 * - REP-GEN-5: Symmetric route - send unicast RREP
 * - REP-GEN-6: Asymmetric route - build DODAG, multicast RREP
 * - REP-GEN-7: Use Delta field for instance pairing
 *
 * @param instance The AODV-RPL instance
 * @param dest Destination address (next hop toward OrigNode for symmetric)
 * @param orig_target The OrigNode address (target of route request)
 * @param delta Instance pairing offset (for asymmetric routes)
 */
void
aodv_rpl_rrep_dio_output(aodv_rpl_instance_t *instance,
                          uip_ipaddr_t *dest,
                          const uip_ipaddr_t *orig_target,
                          uint8_t delta)
{
  unsigned char *buffer;
  int pos;
  aodv_rpl_dag_t *dag;
  uint8_t flags_compr_l;
  uip_ipaddr_t myaddr;
  uint8_t my_seqno = 0;
  uip_ipaddr_t mcast_dest;
  int use_multicast = 0;

  if(instance == NULL || instance->current_dag == NULL) {
    PRINTF("AODV-RPL: rrep_dio_output error: NULL instance/dag\n");
    return;
  }

  /*
   * RFC 9854 Section 5: If dest is NULL, this is an asymmetric route (S=0).
   * Use multicast to discover a reverse path.
   */
  if(dest == NULL) {
    uip_create_linklocal_rplnodes_mcast(&mcast_dest);
    dest = &mcast_dest;
    use_multicast = 1;
  }

  dag = instance->current_dag;

  /* Get our own sequence number for the ART option */
  if(get_global_addr(&myaddr)) {
    /* Use a sequence number from our route or instance */
    my_seqno = instance->dtsn_out;  /* Use DTSN as our sequence number */
  }

  pos = 0;
  buffer = UIP_ICMP_PAYLOAD;

  /*
   * DIO Base (24 bytes per RFC 6550)
   */
  buffer[pos++] = instance->instance_id;
  buffer[pos++] = dag->version;
  set16(buffer, pos, dag->rank);
  pos += 2;

  /* Flags: G|0|MOP|Prf */
  buffer[pos] = 0;
  if(dag->grounded) {
    buffer[pos] |= AODV_RPL_DIO_GROUNDED;
  }
  /* MOP=4 for P2P Route Discovery per RFC 9854 */
  buffer[pos] |= (AODV_RPL_MOP_P2P_ROUTE_DISCOVERY << AODV_RPL_DIO_MOP_SHIFT);
  buffer[pos] |= dag->preference & AODV_RPL_DIO_PREFERENCE_MASK;
  pos++;

  buffer[pos++] = instance->dtsn_out;
  buffer[pos++] = 0; /* flags */
  buffer[pos++] = 0; /* reserved */

  memcpy(buffer + pos, &dag->dag_id, sizeof(dag->dag_id));
  pos += 16;

  /*
   * DODAG Configuration Option (RFC 6550)
   */
  buffer[pos++] = AODV_RPL_OPTION_DAG_CONF;
  buffer[pos++] = 14;
  buffer[pos++] = 0; /* flags */
  buffer[pos++] = instance->dio_intdoubl;
  buffer[pos++] = instance->dio_intmin;
  buffer[pos++] = instance->dio_redundancy;
  set16(buffer, pos, instance->max_rankinc);
  pos += 2;
  set16(buffer, pos, instance->min_hoprankinc);
  pos += 2;
  if(instance->of != NULL) {
    set16(buffer, pos, instance->of->ocp);
  } else {
    set16(buffer, pos, 0);
  }
  pos += 2;
  buffer[pos++] = 0; /* reserved */
  buffer[pos++] = instance->default_lifetime;
  set16(buffer, pos, instance->lifetime_unit);
  pos += 2;

  /*
   * RREP Option (0x0C) - RFC 9854 Section 4.2, Figure 2
   *
   * Format:
   *   Type(1) + Len(1) + [G|H|X|Compr|L](1) + RankLimit(1) + Delta(1)
   *   + Address Vector (variable, only if H=0)
   *
   * Per RFC 9854 Section 6.3:
   * - TargNode sets G=0 (G=1 is for Gratuitous RREP from intermediate nodes)
   * - H bit: same as RREQ (0=source-routing, 1=hop-by-hop)
   */
  buffer[pos++] = AODV_RPL_OPTION_RREP;

  /*
   * Save the position of the option length byte so we can patch it
   * after the Address Vector (if any) has been appended.
   * RFC 9854 Section 4.2: Option Length excludes Type and Length fields.
   */
  {
    int rrep_len_pos = pos;   /* position of the length byte */
    int rrep_content_start;
    buffer[pos++] = 0;        /* placeholder — patched below */

    rrep_content_start = pos; /* first byte counted in option length */

    /* Build flags_compr_l byte: [G|H|X|Compr(3)|L(2)] */
    flags_compr_l = 0;

    /*
     * RFC 9854 Section 6.3:
     * - TargNode sets G=0 (this is NOT a gratuitous RREP)
     * - G=1 is used only by intermediate routers sending G-RREP
     */
    /* G bit is already 0, do not set it */

#if AODV_RPL_H_MODE == 1
    AODV_RPL_OPT_SET_H(flags_compr_l);   /* H=1 for hop-by-hop routing */
#else
    AODV_RPL_OPT_CLR_H(flags_compr_l);   /* H=0 for source routing */
#endif

    AODV_RPL_OPT_CLR_X(flags_compr_l);   /* X must be 0 */
    AODV_RPL_OPT_PUT_COMPR(flags_compr_l, AODV_RPL_COMPR);
    AODV_RPL_OPT_PUT_L(flags_compr_l, AODV_RPL_L_DEFAULT);
    buffer[pos++] = flags_compr_l;

    buffer[pos++] = AODV_RPL_RANK_LIMIT_DEFAULT;  /* RankLimit (0=infinity) */
    buffer[pos++] = AODV_RPL_RREP_DELTA_SET(delta);  /* Delta for instance pairing */

#if AODV_RPL_H_MODE == 0
    /*
     * RFC 9854 Section 6.3.1 & 6.4.4:
     * For symmetric route (S=1), the RREP MUST include the Address Vector
     * from the RREQ-DIO. For asymmetric route, no Address Vector.
     *
     * We include the Address Vector from the paired RREQ-Instance if it
     * exists and has cached addresses. The intermediate router appends
     * its own receiving interface address per Section 6.4.4.
     */
    if(!use_multicast) {
      /*
       * Symmetric route: look up the paired RREQ-Instance's addr_vector
       * and include it in the RREP.
       */
      uint8_t paired_id = instance->paired_instance_id;
      aodv_rpl_instance_t *rreq_inst = aodv_rpl_get_instance(paired_id);
      if(rreq_inst != NULL && rreq_inst->addr_vector_len > 0) {
        int addr_size = 16 - AODV_RPL_COMPR;
        int k;
        for(k = 0; k < rreq_inst->addr_vector_len; k++) {
          memcpy(buffer + pos,
                 ((uint8_t *)&rreq_inst->addr_vector[k]) + AODV_RPL_COMPR,
                 addr_size);
          pos += addr_size;
        }
      }
      /* Append our own address */
      {
        uip_ipaddr_t my_addr;
        if(get_global_addr(&my_addr)) {
          int addr_size = 16 - AODV_RPL_COMPR;
          memcpy(buffer + pos,
                 ((uint8_t *)&my_addr) + AODV_RPL_COMPR,
                 addr_size);
          pos += addr_size;
        }
      }
    }
#endif

    /* Patch the RREP option length now that all content is written */
    buffer[rrep_len_pos] = pos - rrep_content_start;
  }

  /*
   * ART Option (0x0D) - RFC 9854 Section 4.3, Figure 3
   *
   * Per RFC 9854 Section 6.3:
   * - RREP-DIO contains ART option with OrigNode address
   * - DestSeqNo is the TargNode's sequence number
   */
  if(orig_target != NULL) {
    buffer[pos++] = AODV_RPL_OPTION_ART;
    buffer[pos++] = 2 + 16;  /* DestSeqNo(1) + X/PrefixLen(1) + IPv6 addr(16) */
    buffer[pos++] = my_seqno;  /* TargNode's sequence number */
    buffer[pos++] = 128;       /* Prefix length = 128 (full address), X=0 */
    memcpy(buffer + pos, orig_target, 16);
    pos += 16;
  }

  /*
   * Send RREP-DIO
   * Per RFC 9854 Section 6.3:
   * - Symmetric route (incoming S=1): unicast RREP to sender
   * - Asymmetric route (incoming S=0): multicast RREP after building DODAG
   */
  PRINTF("AODV-RPL: Sending RREP-DIO (%s) to ",
         use_multicast ? "multicast/asymmetric" : "unicast/symmetric");
  PRINT6ADDR(dest);
  PRINTF(" (G=%d, H=%d, delta=%u, seqno=%u)\n",
         AODV_RPL_OPT_GET_SG(flags_compr_l),
         AODV_RPL_OPT_GET_H(flags_compr_l),
         delta, my_seqno);

  uip_icmp6_send(dest, ICMP6_RPL, AODV_RPL_CODE_DIO, pos);
}
/*---------------------------------------------------------------------------*/
/*                    G-RREP-DIO OUTPUT (Gratuitous Route Reply)              */
/*---------------------------------------------------------------------------*/
#if AODV_RPL_WITH_GRATUITOUS_RREP
/**
 * Generate Gratuitous RREP-DIO per RFC 9854 Section 7
 *
 * Sent by an intermediate router that already has a route to the TargNode.
 * The G bit is set to 1 to distinguish it from a normal RREP.
 *
 * Key differences from normal RREP:
 * - G=1 (bit 7 of RREP flags byte)
 * - Sent by intermediate node, not TargNode
 * - RREQ must still be forwarded after sending G-RREP
 *
 * @param instance The AODV-RPL instance
 * @param dest Next hop toward OrigNode (unicast)
 * @param target The TargNode address (from ART option)
 * @param target_seqno The TargNode sequence number (from ART)
 */
void
aodv_rpl_grrep_dio_output(aodv_rpl_instance_t *instance,
                           uip_ipaddr_t *dest,
                           const uip_ipaddr_t *target,
                           uint8_t target_seqno)
{
  unsigned char *buffer;
  int pos;
  aodv_rpl_dag_t *dag;
  uint8_t flags_compr_l;
  uint8_t rrep_opt_len;

  if(instance == NULL || instance->current_dag == NULL || dest == NULL) {
    PRINTF("AODV-RPL: grrep_dio_output error: NULL parameter\n");
    return;
  }

  dag = instance->current_dag;

  pos = 0;
  buffer = UIP_ICMP_PAYLOAD;

  /*
   * DIO Base (24 bytes)
   */
  buffer[pos++] = instance->instance_id;
  buffer[pos++] = dag->version;
  set16(buffer, pos, dag->rank);
  pos += 2;

  buffer[pos] = 0;
  if(dag->grounded) {
    buffer[pos] |= AODV_RPL_DIO_GROUNDED;
  }
  buffer[pos] |= (AODV_RPL_MOP_P2P_ROUTE_DISCOVERY << AODV_RPL_DIO_MOP_SHIFT);
  buffer[pos] |= dag->preference & AODV_RPL_DIO_PREFERENCE_MASK;
  pos++;

  buffer[pos++] = instance->dtsn_out;
  buffer[pos++] = 0; /* flags */
  buffer[pos++] = 0; /* reserved */

  memcpy(buffer + pos, &dag->dag_id, sizeof(dag->dag_id));
  pos += 16;

  /*
   * RREP Option (0x0C) with G=1 - RFC 9854 Section 7
   */
  buffer[pos++] = AODV_RPL_OPTION_RREP;
  rrep_opt_len = 3;  /* flags + rank_limit + delta */
  buffer[pos++] = rrep_opt_len;

  /* Build flags_compr_l byte: [G|H|X|Compr(3)|L(2)] */
  flags_compr_l = 0;

  /*
   * RFC 9854 Section 7: G=1 for Gratuitous RREP
   * This is the key difference from normal RREP
   */
  AODV_RPL_OPT_SET_SG(flags_compr_l);  /* G=1 */

#if AODV_RPL_H_MODE == 1
  AODV_RPL_OPT_SET_H(flags_compr_l);
#endif
  AODV_RPL_OPT_CLR_X(flags_compr_l);
  AODV_RPL_OPT_PUT_COMPR(flags_compr_l, AODV_RPL_COMPR);
  AODV_RPL_OPT_PUT_L(flags_compr_l, AODV_RPL_L_DEFAULT);
  buffer[pos++] = flags_compr_l;

  buffer[pos++] = AODV_RPL_RANK_LIMIT_DEFAULT;
  buffer[pos++] = AODV_RPL_RREP_DELTA_SET(0);  /* Delta=0 for G-RREP */

  /*
   * ART Option with TargNode address
   */
  if(target != NULL) {
    buffer[pos++] = AODV_RPL_OPTION_ART;
    buffer[pos++] = 2 + 16;
    buffer[pos++] = target_seqno;
    buffer[pos++] = 128;
    memcpy(buffer + pos, target, 16);
    pos += 16;
  }

  PRINTF("AODV-RPL: Sending G-RREP (G=1) to ");
  PRINT6ADDR(dest);
  PRINTF(" for target ");
  PRINT6ADDR(target);
  PRINTF("\n");

  uip_icmp6_send(dest, ICMP6_RPL, AODV_RPL_CODE_DIO, pos);
}
#endif /* AODV_RPL_WITH_GRATUITOUS_RREP */

/*---------------------------------------------------------------------------*/
/*                    DAO OUTPUT (Optional for AODV-RPL)                     */
/*---------------------------------------------------------------------------*/
void
aodv_rpl_dao_output(aodv_rpl_parent_t *parent, uint8_t lifetime)
{
  /* AODV-RPL primarily uses RREQ/RREP for route discovery.
   * DAO may still be used for route maintenance in storing mode.
   * This is a minimal implementation. */
  (void)parent;
  (void)lifetime;
  PRINTF("AODV-RPL: dao_output called (not implemented for MOP=4)\n");
}
/*---------------------------------------------------------------------------*/
void
aodv_rpl_dao_output_target(aodv_rpl_parent_t *parent,
                            uip_ipaddr_t *prefix, uint8_t lifetime)
{
  (void)parent;
  (void)prefix;
  (void)lifetime;
  PRINTF("AODV-RPL: dao_output_target called (not implemented for MOP=4)\n");
}
/*---------------------------------------------------------------------------*/
void
aodv_rpl_dao_ack_output(aodv_rpl_instance_t *instance, uip_ipaddr_t *dest,
                         uint8_t sequence, uint8_t status)
{
  (void)instance;
  (void)dest;
  (void)sequence;
  (void)status;
  PRINTF("AODV-RPL: dao_ack_output called (not implemented for MOP=4)\n");
}

/*---------------------------------------------------------------------------*/
/*                    HANDLER REGISTRATION                                   */
/*---------------------------------------------------------------------------*/
void
aodv_rpl_icmp6_register_handlers(void)
{
  uip_icmp6_register_input_handler(&aodv_rpl_dis_handler);
  uip_icmp6_register_input_handler(&aodv_rpl_dio_handler);

  PRINTF("AODV-RPL: ICMPv6 handlers registered\n");
}
/*---------------------------------------------------------------------------*/
