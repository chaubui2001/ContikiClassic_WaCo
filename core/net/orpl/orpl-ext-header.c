/**
 * @addtogroup uip6
 * @{
 */
/*
 * Copyright (c) 2009, Swedish Institute of Computer Science.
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
 *         Management of RPL extension headers for ORPL
 *         (Hop-by-hop option).
 *
 * @author Joakim Eriksson <joakime@sics.se>, Nicolas Tsiftes <nvt@sics.se>
 *         (ORPL adaptation)
 */

#include "net/uip.h"
#include "net/tcpip.h"
#include "net/uip-ds6.h"
#include "orpl-private.h"
#include "orpl.h"
#include "orpl-routing-set.h"

#include <limits.h>
#include <string.h>

#define DEBUG DEBUG_NONE
#include "net/uip-debug.h"

#if UIP_CONF_IPV6
/*---------------------------------------------------------------------------*/
#define UIP_IP_BUF       ((struct uip_ip_hdr *)&uip_buf[UIP_LLH_LEN])
#define UIP_EXT_HDR_OPT_RPL_BUF  \
  ((struct uip_ext_hdr_opt_rpl *)&uip_buf[uip_l2_l3_hdr_len + 2])

/*---------------------------------------------------------------------------*/
/**
 * @brief Verify the RPL Hop-by-Hop option in an incoming packet.
 * @param[in] uip_ext_opt_offset  Byte offset to the extension header option.
 * @return 1 if valid, 0 if the packet should be dropped.
 *
 * Checks option length, instance ID, and forward-error / rank-error
 * flags.  In ORPL, rank errors are tolerated because opportunistic
 * forwarding may legitimately violate strict rank ordering.
 *
 * ### Call Graph
 * - Called by: uIP input path (ext header processing)
 * - Calls:    orpl_get_instance()
 */
int
orpl_verify_header(int uip_ext_opt_offset)
{
  orpl_instance_t *instance;
  int down = 0;

  if(UIP_EXT_HDR_OPT_RPL_BUF->opt_len != ORPL_HDR_OPT_LEN) {
    PRINTF("ORPL: Bad header option (wrong length)\n");
    return 0;
  }

  instance = orpl_get_instance(UIP_EXT_HDR_OPT_RPL_BUF->instance);
  if(instance == NULL) {
    PRINTF("ORPL: Unknown instance: %u\n", UIP_EXT_HDR_OPT_RPL_BUF->instance);
    return 0;
  }

  if(UIP_EXT_HDR_OPT_RPL_BUF->flags & ORPL_HDR_OPT_FWD_ERR) {
    PRINTF("ORPL: Forward error!\n");
    return 0;
  }

  down = (UIP_EXT_HDR_OPT_RPL_BUF->flags & ORPL_HDR_OPT_DOWN) ? 1 : 0;

  /* In ORPL, we always forward based on EDC and routing sets,
   * not strict rank ordering. A rank error may be normal in
   * opportunistic forwarding. */
  if(UIP_EXT_HDR_OPT_RPL_BUF->flags & ORPL_HDR_OPT_RANK_ERR) {
    PRINTF("ORPL: Rank error signalled in RPL option!\n");
    /* With ORPL, we don't drop packets on the first rank error */
    if(0) {
      /* second rank error => drop */
      PRINTF("ORPL: Packet dropped due to repeated rank errors\n");
      return 0;
    }
  }

  return 1;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Stub: update RPL HBH header with empty/default values.
 *
 * In ORPL, header updates are handled by the anycast layer;
 * this is a compatibility stub.
 */
void
orpl_update_header_empty(void)
{
  /* Stub: in ORPL, header update is handled by the anycast layer */
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Stub: finalize RPL HBH header for a specific address.
 * @param[in] addr  Destination address (unused in ORPL).
 * @return Always 1 (success).
 */
int
orpl_update_header_final(uip_ipaddr_t *addr)
{
  return 1;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Insert RPL Hop-by-Hop option into the outgoing IPv6 packet.
 *
 * Adds an 8-byte RPL HBH option (2-byte ext header + 2-byte option header
 * + 4-byte RPL option payload) containing the ORPL instance ID, direction
 * flags, and sender rank.  Called by the uIP output path before transmission.
 *
 * @note In ORPL the HBH option is lighter-weight than standard RPL because
 *       forwarding decisions are primarily made by the anycast layer.  The
 *       HBH option is still inserted for interoperability and rank-error
 *       detection.
 */
void
orpl_insert_header(void)
{
  if(orpl_default_instance == NULL) {
    return;
  }

  /* Only insert if there is no existing HBH header */
  if(UIP_IP_BUF->proto == UIP_PROTO_HBHO) {
    return;  /* Already present */
  }

  PRINTF("ORPL: Creating RPL Hop-by-Hop option\n");

  /* Shift the existing payload to make room for the HBH extension.
   * ORPL_HOP_BY_HOP_LEN = ORPL_HDR_OPT_LEN(4) + 2 (ext hdr) + 2 (opt hdr) = 8 */
  memmove(UIP_IP_BUF + 1 + ORPL_HOP_BY_HOP_LEN / sizeof(struct uip_ip_hdr),
          UIP_IP_BUF + 1,
          uip_len - UIP_IPH_LEN);

  /* Fill in extension header: next header = original proto, length = 0 (8 bytes) */
  uint8_t *hbh = (uint8_t *)(UIP_IP_BUF + 1);
  hbh[0] = UIP_IP_BUF->proto;         /* Original next-header */
  hbh[1] = 0;                         /* Hdr Ext Len in 8-octet units minus 1 */

  /* Fill in RPL option: type 0x63, length = ORPL_HDR_OPT_LEN */
  hbh[2] = 0x63;                      /* RPL option type */
  hbh[3] = ORPL_HDR_OPT_LEN;          /* Option data length */
  hbh[4] = 0;                         /* Flags (direction + rank error) */
  hbh[5] = orpl_default_instance->instance_id;  /* Instance ID */
  /* Sender rank (16-bit big-endian) */
  uint16_t rank = orpl_default_instance->current_dag != NULL ?
                  orpl_default_instance->current_dag->rank : ORPL_INFINITE_RANK;
  hbh[6] = (rank >> 8) & 0xff;
  hbh[7] = rank & 0xff;

  /* Update IPv6 header */
  UIP_IP_BUF->proto = UIP_PROTO_HBHO;
  uip_len += ORPL_HOP_BY_HOP_LEN;
  uip_ext_len += ORPL_HOP_BY_HOP_LEN;
  UIP_IP_BUF->len[0] = ((uip_len - UIP_IPH_LEN) >> 8);
  UIP_IP_BUF->len[1] = ((uip_len - UIP_IPH_LEN) & 0xff);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Remove the RPL Hop-by-Hop option from the packet buffer.
 *
 * Strips the 8-byte HBH extension header if present, restoring the
 * original next-header chain.  Called when the packet leaves the ORPL
 * domain or before local delivery.
 */
void
orpl_remove_header(void)
{
  uint8_t *hbh;

  if(UIP_IP_BUF->proto != UIP_PROTO_HBHO) {
    return;  /* No HBH header to remove */
  }

  PRINTF("ORPL: Removing RPL Hop-by-Hop option\n");

  hbh = (uint8_t *)(UIP_IP_BUF + 1);

  /* Restore original next-header */
  UIP_IP_BUF->proto = hbh[0];

  /* Shift payload back */
  memmove(UIP_IP_BUF + 1,
          (uint8_t *)(UIP_IP_BUF + 1) + ORPL_HOP_BY_HOP_LEN,
          uip_len - UIP_IPH_LEN - ORPL_HOP_BY_HOP_LEN);

  uip_len -= ORPL_HOP_BY_HOP_LEN;
  uip_ext_len -= ORPL_HOP_BY_HOP_LEN;
  UIP_IP_BUF->len[0] = ((uip_len - UIP_IPH_LEN) >> 8);
  UIP_IP_BUF->len[1] = ((uip_len - UIP_IPH_LEN) & 0xff);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Invert the direction (O flag) in the RPL HBH option.
 * @return 1 if the direction is now DOWN, 0 if UP.
 *
 * Toggles the ORPL_HDR_OPT_DOWN bit for reply packets that
 * travel in the opposite direction.
 */
uint8_t
orpl_invert_header(void)
{
  /* Invert the O flag (down/up) in the RPL HbH option */
  uint8_t flags;

  flags = UIP_EXT_HDR_OPT_RPL_BUF->flags;
  flags ^= ORPL_HDR_OPT_DOWN;
  UIP_EXT_HDR_OPT_RPL_BUF->flags = flags;

  return (flags & ORPL_HDR_OPT_DOWN) ? 1 : 0;
}

/*---------------------------------------------------------------------------*/
#endif /* UIP_CONF_IPV6 */
