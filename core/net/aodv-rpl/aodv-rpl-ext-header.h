/**
 * @file aodv-rpl-ext-header.h
 * @brief IPv6 extension header API for AODV-RPL (RFC 9854).
 *
 * Provides structures and functions for:
 * - **Hop-by-Hop Options header** — RPL option (RFC 6553) carrying
 *   Instance ID, sender rank, and O/R/F flags for loop detection.
 * - **Source Routing Header (SRH)** — RFC 6554 for P2P routes.
 * - **P2P-specific headers** — insertion, extraction, and detection
 *   of P2P route information in outgoing/incoming packets.
 *
 * @see RFC 6553 — RPL Option for Carrying RPL Information in Data-Plane
 * @see RFC 6554 — An IPv6 Routing Header for Source Routes
 * @see aodv-rpl-ext-header.c
 *
 * @author AODV-RPL Project
 * @date   2026-02-17
 */

#ifndef AODV_RPL_EXT_HEADER_H
#define AODV_RPL_EXT_HEADER_H

#include "net/ip/uip.h"

/*---------------------------------------------------------------------------*/
/* RPL Extension Header Constants */

/* Hop-by-Hop header length (8 bytes aligned) */
#define AODV_RPL_HOP_BY_HOP_LEN     8

/* RPL Option length within HBH */
#define AODV_RPL_HDR_OPT_LEN        4

/* Routing Header length (base) */
#define AODV_RPL_RH_LEN             4

/* Source Routing Header specific length */
#define AODV_RPL_SRH_LEN            4

/* Routing Header Type for RPL Source Route */
#define AODV_RPL_RH_TYPE_SRH        3

/*---------------------------------------------------------------------------*/
/* RPL Option Flags */
#define AODV_RPL_HDR_OPT_DOWN       0x80  /* Packet going down the DAG */
#define AODV_RPL_HDR_OPT_RANK_ERR   0x40  /* Rank error detected */
#define AODV_RPL_HDR_OPT_FWD_ERR    0x20  /* Forwarding error */

/*---------------------------------------------------------------------------*/
/* Extension Header Structures
 *
 * The following structs are defined in core/net/ip/uip.h and are
 * available via the #include at the top of this file:
 *
 *   uip_ext_hdr_opt_rpl  — RPL Option within Hop-by-Hop header (RFC 6553)
 *                          Fields: opt_type, opt_len, flags, instance,
 *                          senderrank.
 *
 *   uip_rpl_srh_hdr      — RPL Source Routing Header (RFC 6554)
 *                          Fields: cmpr, pad, reserved[2].
 *
 * Do NOT redefine them here; doing so causes "redefinition of struct"
 * errors on compilers that treat 'typedef struct X { … } X;' and a
 * later 'struct X { … };' as a conflict.
 */

/*---------------------------------------------------------------------------*/
/* Extension Header API */

/**
 * @brief Verify and process incoming Hop-by-Hop header
 * @param uip_ext_opt_offset Offset to the extension header option
 * @return 1 if valid, 0 if packet should be dropped
 */
int aodv_rpl_verify_hbh_header(int uip_ext_opt_offset);

/**
 * @brief Update or insert RPL extension headers before sending
 * @return 1 on success, 0 on failure
 */
int aodv_rpl_update_header(void);

/**
 * @brief Remove RPL extension headers from a packet
 */
void aodv_rpl_remove_header(void);

/**
 * @brief Process Source Routing Header and update destination
 * @return 1 if SRH processed, 0 if no SRH or final destination
 */
int aodv_rpl_process_srh_header(void);

/**
 * @brief Get next hop from Source Routing Header
 * @param ipaddr Output: next hop address
 * @return 1 if next hop found, 0 otherwise
 */
int aodv_rpl_srh_get_next_hop(uip_ipaddr_t *ipaddr);

/*---------------------------------------------------------------------------*/
/* AODV-RPL P2P specific functions */

/**
 * @brief Insert P2P route information into extension header
 * @param target Target address for P2P route
 * @return 1 on success, 0 on failure
 */
int aodv_rpl_insert_p2p_header(const uip_ipaddr_t *target);

/**
 * @brief Check if packet has P2P route header
 * @return 1 if P2P header present, 0 otherwise
 */
int aodv_rpl_has_p2p_header(void);

/**
 * @brief Extract P2P route information from packet header
 * @param originator Output: originator address
 * @param target Output: target address
 * @return 1 if extracted successfully, 0 otherwise
 */
int aodv_rpl_extract_p2p_info(uip_ipaddr_t *originator, uip_ipaddr_t *target);

#endif /* AODV_RPL_EXT_HEADER_H */
