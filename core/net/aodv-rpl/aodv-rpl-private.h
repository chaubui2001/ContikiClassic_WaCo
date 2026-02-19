/**
 * @file aodv-rpl-private.h
 * @brief Internal declarations for AODV-RPL (RFC 9854).
 *
 * Contains:
 * - ICMPv6 message codes
 * - DIO base field masks and constants
 * - Parsed DIO structure (`aodv_rpl_dio_t`)
 * - RREQ/RREP/ART option codes and on-wire structures
 * - Lollipop counter macros
 * - Internal function prototypes (timers, ICMPv6 I/O, DAG mgmt)
 *
 * NOT for public consumption — only included by AODV-RPL `.c` files.
 *
 * Based on ContikiRPL's `rpl-private.h`.
 *
 * @see RFC 9854
 * @see rpl-private.h
 *
 * @author AODV-RPL Project
 * @date   2026-02-18
 */

#ifndef AODV_RPL_PRIVATE_H
#define AODV_RPL_PRIVATE_H

#include "net/aodv-rpl/aodv-rpl.h"
#include "net/aodv-rpl/aodv-rpl-ns.h"
#include "net/aodv-rpl/aodv-rpl-ext-header.h"
#include "net/aodv-rpl/aodv-rpl-util.h"
#include "net/aodv-rpl/aodv-rpl-route.h"
#include "net/aodv-rpl/aodv-rpl-dag-root.h"

/*---------------------------------------------------------------------------*/
/** @name ICMPv6 RPL Message Codes (RFC 6550 §6)
 *  @{ */
#define AODV_RPL_CODE_DIS         0x00  /**< DAG Information Solicitation. */
#define AODV_RPL_CODE_DIO         0x01  /**< DAG Information Object. */
#define AODV_RPL_CODE_DAO         0x02  /**< Destination Advertisement Object. */
#define AODV_RPL_CODE_DAO_ACK     0x03  /**< DAO Acknowledgment. */
/** @} */

/*---------------------------------------------------------------------------*/
/** @name DAO-ACK Status Codes (RFC 6550 §9.3)
 *  @{ */
#define AODV_RPL_DAO_ACK_UNCONDITIONAL      0   /**< Unconditional accept. */
#define AODV_RPL_DAO_ACK_TIMEOUT           -1   /**< No ACK received. */
#define AODV_RPL_DAO_ACK_UNABLE_TO_ACCEPT  128  /**< General reject. */
#define AODV_RPL_DAO_ACK_UNABLE_TO_ADD_ROUTE_AT_ROOT 255 /**< Root full. */
/** @} */

/*---------------------------------------------------------------------------*/
/** @name DIO Base Field Masks
 *  @{ */
#define AODV_RPL_DIO_GROUNDED        0x80
#define AODV_RPL_DIO_MOP_SHIFT       3
#define AODV_RPL_DIO_MOP_MASK        0x38
#define AODV_RPL_DIO_PREFERENCE_MASK 0x07
/** @} */

/*---------------------------------------------------------------------------*/
/** @name Standard RPL Option Types (RFC 6550 §6.7)
 *  @{ */
#define AODV_RPL_OPTION_PAD1                  0x00
#define AODV_RPL_OPTION_PADN                  0x01
#define AODV_RPL_OPTION_DAG_METRIC_CONTAINER  0x02
#define AODV_RPL_OPTION_ROUTE_INFO            0x03
#define AODV_RPL_OPTION_DAG_CONF              0x04
#define AODV_RPL_OPTION_TARGET                0x05
#define AODV_RPL_OPTION_TRANSIT               0x06
#define AODV_RPL_OPTION_SOLICITED_INFO        0x07
#define AODV_RPL_OPTION_PREFIX_INFO           0x08
#define AODV_RPL_OPTION_TARGET_DESC           0x09
/** @} */

/*---------------------------------------------------------------------------*/
/** @name AODV-RPL Specific Option Types (RFC 9854 §4, IANA)
 *  @{ */
#define AODV_RPL_OPTION_RREQ                  0x0B
#define AODV_RPL_OPTION_RREP                  0x0C
#define AODV_RPL_OPTION_ART                   0x0D
/** @} */

/*---------------------------------------------------------------------------*/
/** @name Option Processing Flags
 *  @{ */
#define AODV_RPL_OPT_FLAG_SKIP_UNKNOWN        0x80
#define AODV_RPL_OPT_FLAG_COPY_UNKNOWN        0x40
/** @} */

/*---------------------------------------------------------------------------*/
/** @name Prefix Information Option Flags
 *  @{ */
#define AODV_RPL_PREFIX_FLAG_ON_LINK          0x80
#define AODV_RPL_PREFIX_FLAG_AUTONOMOUS       0x40
#define AODV_RPL_PREFIX_FLAG_ROUTER           0x20
/** @} */

/*---------------------------------------------------------------------------*/
/** @name Target Option Flags
 *  @{ */
#define AODV_RPL_TARGET_FLAG_MULTICAST        0x01
/** @} */

/*---------------------------------------------------------------------------*/
/** @name Transit Information Option Flags
 *  @{ */
#define AODV_RPL_TRANSIT_FLAG_EXTERNAL        0x80
/** @} */

/*---------------------------------------------------------------------------*/
/** @name RREQ Option Flags (RFC 9854 §4.1)
 *
 * Byte 2 layout: [S|H|X|Compr(3)|L(2)]
 *  @{ */
#define AODV_RPL_RREQ_FLAG_S                  0x80
#define AODV_RPL_RREQ_FLAG_H                  0x40
#define AODV_RPL_RREQ_FLAG_X                  0x20
#define AODV_RPL_RREQ_COMPR_MASK              0x1C
#define AODV_RPL_RREQ_COMPR_SHIFT             2
#define AODV_RPL_RREQ_L_MASK                  0x03
/** @} */

/*---------------------------------------------------------------------------*/
/** @name RREP Option Flags (RFC 9854 §4.2)
 *
 * Byte 2 layout: [G|H|X|Compr(3)|L(2)]
 *  @{ */
#define AODV_RPL_RREP_FLAG_G                  0x80
#define AODV_RPL_RREP_FLAG_H                  0x40
#define AODV_RPL_RREP_FLAG_X                  0x20
#define AODV_RPL_RREP_COMPR_MASK              0x1C
#define AODV_RPL_RREP_COMPR_SHIFT             2
#define AODV_RPL_RREP_L_MASK                  0x03

/** RREP Delta field accessors (byte 4: [Delta(6)|XX(2)]). */
#define AODV_RPL_RREP_DELTA_MASK              0xFC
#define AODV_RPL_RREP_DELTA_SHIFT             2
#define AODV_RPL_RREP_DELTA_GET(x)            (((x) & AODV_RPL_RREP_DELTA_MASK) >> AODV_RPL_RREP_DELTA_SHIFT)
#define AODV_RPL_RREP_DELTA_SET(d)            (((uint8_t)(d) << AODV_RPL_RREP_DELTA_SHIFT) & AODV_RPL_RREP_DELTA_MASK)
/** @} */

/*---------------------------------------------------------------------------*/
/** @name L-field values → seconds (RFC 9854 §4.1)
 *  @{ */
#define AODV_RPL_L_NO_LIMIT          0x00
#define AODV_RPL_L_16S               0x01
#define AODV_RPL_L_64S               0x02
#define AODV_RPL_L_256S              0x03
/** @} */

/*---------------------------------------------------------------------------*/
/** @name ART Option Accessors
 *  @{ */
#define AODV_RPL_ART_PREFIXLEN_MASK  0x7F
#define AODV_RPL_ART_X_MASK          0x80
/** @} */

/*---------------------------------------------------------------------------*/
/** @name On-wire Option Structures
 *  @{ */

/** Generic option header. */
typedef struct aodv_rpl_option_hdr {
  uint8_t type;
  uint8_t length;
} aodv_rpl_option_hdr_t;

/** Prefix Information Option (RFC 6550 §6.7.10). */
typedef struct aodv_rpl_prefix_info {
  uint8_t type;
  uint8_t length;
  uint8_t prefix_length;
  uint8_t flags;
  uint32_t valid_lifetime;
  uint32_t preferred_lifetime;
  uint32_t reserved;
  uip_ipaddr_t prefix;
} aodv_rpl_prefix_info_t;

/** DAG Configuration Option (RFC 6550 §6.7.6). */
typedef struct aodv_rpl_dag_conf {
  uint8_t type;
  uint8_t length;
  uint8_t flags;
  uint8_t dio_intdoubl;
  uint8_t dio_intmin;
  uint8_t dio_redundancy;
  uint16_t max_rankinc;
  uint16_t min_hoprankinc;
  uint16_t ocp;
  uint8_t reserved;
  uint8_t default_lifetime;
  uint16_t lifetime_unit;
} aodv_rpl_dag_conf_t;

/** Route Information Option (RFC 6550 §6.7.5). */
typedef struct aodv_rpl_route_info {
  uint8_t type;
  uint8_t length;
  uint8_t prefix_length;
  uint8_t flags;
  uint32_t route_lifetime;
  uip_ipaddr_t prefix;
} aodv_rpl_route_info_t;

/** RPL Target Option (RFC 6550 §6.7.7). */
typedef struct aodv_rpl_target {
  uint8_t type;
  uint8_t length;
  uint8_t flags;
  uint8_t prefix_length;
  uip_ipaddr_t target;
} aodv_rpl_target_t;

/** Transit Information Option (RFC 6550 §6.7.8). */
typedef struct aodv_rpl_transit {
  uint8_t type;
  uint8_t length;
  uint8_t flags;
  uint8_t path_control;
  uint8_t path_sequence;
  uint8_t path_lifetime;
  uip_ipaddr_t parent;
} aodv_rpl_transit_t;

/** RREQ Option (RFC 9854 §4.1, Figure 1). */
typedef struct aodv_rpl_rreq_opt {
  uint8_t type;            /**< 0x0B */
  uint8_t length;
  uint8_t flags_compr_l;   /**< [S|H|X|Compr(3)|L(2)] */
  uint8_t rank_limit;
  uint8_t orig_seqno;
  /* Address Vector follows (variable, only if H=0) */
} aodv_rpl_rreq_opt_t;

#define AODV_RPL_RREQ_OPT_FIXED_LEN  5

/** RREP Option (RFC 9854 §4.2, Figure 2). */
typedef struct aodv_rpl_rrep_opt {
  uint8_t type;            /**< 0x0C */
  uint8_t length;
  uint8_t flags_compr_l;   /**< [G|H|X|Compr(3)|L(2)] */
  uint8_t rank_limit;
  uint8_t delta_xx;        /**< [Delta(6)|XX(2)] */
  /* Address Vector follows (variable, only if H=0) */
} aodv_rpl_rrep_opt_t;

#define AODV_RPL_RREP_OPT_FIXED_LEN  5

/** ART Option (RFC 9854 §4.3, Figure 3). */
typedef struct aodv_rpl_art_opt {
  uint8_t type;            /**< 0x0D */
  uint8_t length;
  uint8_t dest_seqno;
  uint8_t x_prefix_len;   /**< [X(1)|PrefixLength(7)] */
  /* Target Prefix/Address follows (variable) */
} aodv_rpl_art_opt_t;

#define AODV_RPL_ART_OPT_FIXED_LEN   4

/*---------------------------------------------------------------------------*/
/** @name RREQ/RREP Option Bitfield Macros
 *
 * The flags_compr_l byte for both RREQ (Figure 1) and RREP (Figure 2)
 * options has the layout:
 *
 *     Bit 7   6   5 4 3   2 1 0
 *         S/G  H   X  Compr   L
 *         (1) (1) (1) (3)   (2)
 *
 * S = Symmetric link (RREQ) / G = Gratuitous RREP (RREP)
 * H = Hop-by-hop routing (1) or source-routing (0)
 * X = Reserved, must be 0
 * Compr = Address compression (# prefix octets elided, 0-7)
 * L = Lifetime code (0-3)
 *
 *  @{ */

/* --- Bit 7: S flag (RREQ) / G flag (RREP) --- */
#define AODV_RPL_OPT_GET_SG(b)       (((b) >> 7) & 0x01)
#define AODV_RPL_OPT_SET_SG(b)       ((b) |= 0x80)
#define AODV_RPL_OPT_CLR_SG(b)       ((b) &= ~0x80)

/* --- Bit 6: H flag --- */
#define AODV_RPL_OPT_GET_H(b)        (((b) >> 6) & 0x01)
#define AODV_RPL_OPT_SET_H(b)        ((b) |= 0x40)
#define AODV_RPL_OPT_CLR_H(b)        ((b) &= ~0x40)

/* --- Bit 5: X flag (reserved, must be 0) --- */
#define AODV_RPL_OPT_CLR_X(b)        ((b) &= ~0x20)

/* --- Bits 4:2: Compr (3 bits, 0-7) --- */
#define AODV_RPL_OPT_GET_COMPR(b)    (((b) >> 2) & 0x07)
#define AODV_RPL_OPT_PUT_COMPR(b, v) \
  ((b) = ((b) & ~0x1C) | (((v) & 0x07) << 2))

/* --- Bits 1:0: L (2 bits, 0-3) --- */
#define AODV_RPL_OPT_GET_L(b)        ((b) & 0x03)
#define AODV_RPL_OPT_PUT_L(b, v)     ((b) = ((b) & ~0x03) | ((v) & 0x03))

/** @} */

/*---------------------------------------------------------------------------*/
/** @name RREP Delta and ART PrefixLength Extraction
 *  @{ */

/** Mask for the 7-bit PrefixLength in ART's x_prefix_len byte [X(1)|PrefixLen(7)]. */
#define AODV_RPL_ART_PREFIXLEN_MASK     0x7F
#define AODV_RPL_ART_PREFIXLEN_GET(byte) ((byte) & AODV_RPL_ART_PREFIXLEN_MASK)

/** @} */

/** Legacy aliases for backward compatibility. */
typedef aodv_rpl_rreq_opt_t aodv_rpl_p2p_rreq_t;
typedef aodv_rpl_rrep_opt_t aodv_rpl_p2p_rrep_t;

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Parsed DIO Structure
 *
 * Populated by `dio_input()` from the on-wire fields.
 *  @{ */

typedef struct aodv_rpl_dio {
  uip_ipaddr_t dag_id;
  aodv_rpl_rank_t rank;
  uint8_t instance_id;
  uint8_t version;
  uint8_t grounded;
  uint8_t mop;
  uint8_t preference;
  uint8_t dtsn;

  /* DODAG Configuration */
  uint8_t dag_intdoubl;
  uint8_t dag_intmin;
  uint8_t dag_redund;
  aodv_rpl_rank_t dag_max_rankinc;
  aodv_rpl_rank_t dag_min_hoprankinc;
  aodv_rpl_ocp_t ocp;
  uint8_t default_lifetime;
  uint16_t lifetime_unit;

  /* Prefix Information */
  aodv_rpl_prefix_t prefix_info;

  /* Metric Container */
  aodv_rpl_metric_container_t mc;

  /* AODV-RPL RREQ/RREP-specific parsed fields */
  uint8_t has_rreq;          /**< 1 if RREQ option present. */
  uint8_t has_rrep;          /**< 1 if RREP option present. */
  uint8_t has_art;           /**< Number of ART options found. */

  /* RREQ parsed fields */
  uint8_t rreq_flags;        /**< [S|H|X|Compr|L] */
  uint8_t rreq_rank_limit;
  uint8_t rreq_orig_seqno;
  const uint8_t *rreq_addr_vector;
  int rreq_addr_vector_len;

  /* RREP parsed fields */
  uint8_t rrep_flags;        /**< [G|H|X|Compr|L] */
  uint8_t rrep_rank_limit;
  uint8_t rrep_delta;
  const uint8_t *rrep_addr_vector;
  int rrep_addr_vector_len;

  /* ART parsed fields (first ART option) */
  uip_ipaddr_t art_target;
  uint8_t art_prefix_len;
  uint8_t art_dest_seqno;
} aodv_rpl_dio_t;

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Lollipop Counter (RFC 6550 §7.2)
 *  @{ */

#define AODV_RPL_LOLLIPOP_MAX_VALUE        255
#define AODV_RPL_LOLLIPOP_CIRCULAR_REGION  128
#define AODV_RPL_LOLLIPOP_SEQUENCE_WINDOWS 16
#define AODV_RPL_LOLLIPOP_INIT             (AODV_RPL_LOLLIPOP_MAX_VALUE - AODV_RPL_LOLLIPOP_SEQUENCE_WINDOWS + 1)

#define AODV_RPL_LOLLIPOP_INCREMENT(counter) \
  do {                                                     \
    if((counter) > AODV_RPL_LOLLIPOP_CIRCULAR_REGION) {    \
      (counter) = ((counter) + 1) & AODV_RPL_LOLLIPOP_MAX_VALUE; \
    } else {                                               \
      (counter) = ((counter) + 1) & AODV_RPL_LOLLIPOP_CIRCULAR_REGION; \
    }                                                      \
  } while(0)

#define AODV_RPL_LOLLIPOP_IS_INIT(counter) \
  ((counter) > AODV_RPL_LOLLIPOP_CIRCULAR_REGION)

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Internal Function Prototypes — ICMPv6 I/O
 *  @{ */

void aodv_rpl_icmp6_register_handlers(void);
void aodv_rpl_dis_output(uip_ipaddr_t *addr);
void aodv_rpl_dio_output(aodv_rpl_instance_t *instance, uip_ipaddr_t *uc_addr);
void aodv_rpl_dao_output(aodv_rpl_parent_t *parent, uint8_t lifetime);
void aodv_rpl_dao_output_target(aodv_rpl_parent_t *parent,
                                uip_ipaddr_t *prefix, uint8_t lifetime);
void aodv_rpl_dao_ack_output(aodv_rpl_instance_t *instance,
                              uip_ipaddr_t *dest, uint8_t sequence, uint8_t status);

/** RFC 9854 RREQ-DIO output (OrigNode → multicast). */
void aodv_rpl_rreq_dio_output(aodv_rpl_instance_t *instance,
                               const uip_ipaddr_t *target,
                               uint8_t target_seqno);

/** RFC 9854 RREP-DIO output (TargNode → unicast or multicast). */
void aodv_rpl_rrep_dio_output(aodv_rpl_instance_t *instance,
                               uip_ipaddr_t *dest,
                               const uip_ipaddr_t *orig_target,
                               uint8_t delta);

/** RFC 9854 Gratuitous RREP-DIO output. */
void aodv_rpl_grrep_dio_output(aodv_rpl_instance_t *rreq_instance,
                                const uip_ipaddr_t *orig_node,
                                const uip_ipaddr_t *targ_node);

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Internal Function Prototypes — Options
 *  @{ */

void aodv_rpl_options_init(void);

int aodv_rpl_parse_dio_options(const uint8_t *buf, int len,
                                aodv_rpl_dio_t *dio);
int aodv_rpl_build_dio_options(uint8_t *buf, int max_len,
                                aodv_rpl_instance_t *instance,
                                aodv_rpl_dag_t *dag);
int aodv_rpl_build_dao_options(uint8_t *buf, int max_len,
                                const uip_ipaddr_t *target,
                                uint8_t lifetime);

int aodv_rpl_build_rreq_option(uint8_t *buf, int max_len,
                                uint8_t flags, uint8_t rank_limit,
                                uint8_t orig_seqno,
                                const uint8_t *addr_vector,
                                int addr_vector_len);
int aodv_rpl_build_rrep_option(uint8_t *buf, int max_len,
                                uint8_t flags, uint8_t rank_limit,
                                uint8_t delta,
                                const uint8_t *addr_vector,
                                int addr_vector_len);
int aodv_rpl_build_art_option(uint8_t *buf, int max_len,
                               const uip_ipaddr_t *target,
                               uint8_t prefix_len, uint8_t dest_seqno);

int aodv_rpl_parse_rreq_option(const uint8_t *buf, int len,
                                uint8_t *flags, uint8_t *rank_limit,
                                uint8_t *orig_seqno,
                                const uint8_t **addr_vector,
                                int *addr_vector_len);
int aodv_rpl_parse_rrep_option(const uint8_t *buf, int len,
                                uint8_t *flags, uint8_t *rank_limit,
                                uint8_t *delta,
                                const uint8_t **addr_vector,
                                int *addr_vector_len);
int aodv_rpl_parse_art_option(const uint8_t *buf, int len,
                               uip_ipaddr_t *target,
                               uint8_t *prefix_len, uint8_t *dest_seqno);

int aodv_rpl_prefix_option_size(uint8_t prefix_len);
int aodv_rpl_skip_unknown_option(const uint8_t *buf, int len);

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Internal Function Prototypes — Timers
 *  @{ */

void aodv_rpl_timers_init(void);
void aodv_rpl_reset_dio_timer(aodv_rpl_instance_t *instance);
void aodv_rpl_schedule_dio(aodv_rpl_instance_t *instance);
void aodv_rpl_schedule_dao(aodv_rpl_instance_t *instance);
void aodv_rpl_schedule_dao_now(aodv_rpl_instance_t *instance);
void aodv_rpl_cancel_dao(aodv_rpl_instance_t *instance);
void aodv_rpl_start_l_field_timer(aodv_rpl_instance_t *instance);
void aodv_rpl_start_rrep_wait_timer(aodv_rpl_instance_t *instance);
void aodv_rpl_cancel_rrep_wait_timer(aodv_rpl_instance_t *instance);
void aodv_rpl_purge_dags(void);

#if AODV_RPL_WITH_PROBING
void aodv_rpl_schedule_probing(aodv_rpl_instance_t *instance);
#endif

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Internal Function Prototypes — Objective Function Lookup
 *  @{ */

/** Find the Objective Function implementation for a given OCP. */
aodv_rpl_of_t *aodv_rpl_find_of(aodv_rpl_ocp_t ocp);

/** @} */

/** @name Internal Function Prototypes — Periodic Maintenance
 *  @{ */

void aodv_rpl_reset_periodic_timer(void);

/*---------------------------------------------------------------------------*/
/** @name Internal Function Prototypes — DAG Management
 *  @{ */

void aodv_rpl_process_dio(uip_ipaddr_t *from, aodv_rpl_dio_t *dio);
aodv_rpl_parent_t *aodv_rpl_add_parent(aodv_rpl_dag_t *dag,
                                        aodv_rpl_dio_t *dio,
                                        uip_ipaddr_t *from);
aodv_rpl_parent_t *aodv_rpl_find_parent(aodv_rpl_dag_t *dag,
                                         uip_ipaddr_t *from);
aodv_rpl_parent_t *aodv_rpl_select_preferred_parent(aodv_rpl_dag_t *dag);
void aodv_rpl_remove_parent(aodv_rpl_parent_t *parent);
void aodv_rpl_join_instance(uip_ipaddr_t *from, aodv_rpl_dio_t *dio);
void aodv_rpl_join_dag(uip_ipaddr_t *from, aodv_rpl_dio_t *dio);

aodv_rpl_instance_t *aodv_rpl_get_default_instance(void);

aodv_rpl_parent_t *aodv_rpl_find_parent_any_dag(
    aodv_rpl_instance_t *instance, const uip_ipaddr_t *addr);

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Internal Function Prototypes — Routes
 *  @{ */

void aodv_rpl_remove_routes(aodv_rpl_dag_t *dag);
void aodv_rpl_remove_routes_by_nexthop(const uip_ipaddr_t *next_hop,
                                        aodv_rpl_dag_t *dag);
void aodv_rpl_purge_routes(void);

/** Check if a route to dest exists in the AODV-RPL route table. */
int aodv_rpl_has_route_to(const uip_ipaddr_t *dest);

/** Add a route via aodv_rpl routing (analogous to rpl_add_route). */
uip_ds6_route_t *aodv_rpl_add_route(aodv_rpl_dag_t *dag,
                                     uip_ipaddr_t *prefix,
                                     int prefix_len,
                                     uip_ipaddr_t *next_hop);

/** @} */

/*---------------------------------------------------------------------------*/
/** @name RPL Multicast Address Compat
 *
 * Standard RPL defines uip_create_linklocal_rplnodes_mcast in rpl-private.h.
 * We replicate it here so AODV-RPL ICMPv6 code can use the same all-RPL-nodes
 * multicast address (ff02::1a) without including rpl-private.h.
 *  @{ */

#ifndef uip_create_linklocal_rplnodes_mcast
#define uip_create_linklocal_rplnodes_mcast(addr) \
  uip_ip6addr((addr), 0xff02, 0, 0, 0, 0, 0, 0, 0x001a)
#endif

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Objective Functions (externally defined)
 *  @{ */

extern aodv_rpl_of_t aodv_rpl_mrhof;
extern aodv_rpl_of_t aodv_rpl_of0;

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Neighbor-eviction policy
 *  @{ */

#include "net/nbr-table.h"

const linkaddr_t *aodv_rpl_nbr_policy_find_removable(nbr_table_reason_t reason,
                                                      void *data);

/** @} */

#endif /* AODV_RPL_PRIVATE_H */
