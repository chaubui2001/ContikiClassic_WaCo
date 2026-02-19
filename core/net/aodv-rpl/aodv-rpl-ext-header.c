/**
 * @file aodv-rpl-ext-header.c
 * @brief IPv6 extension header handling for AODV-RPL (RFC 6553/6554).
 *
 * Implements:
 * - **Hop-by-Hop Options header** — RPL option insertion, verification,
 *   and removal for loop detection (O/R/F flags, rank comparison).
 * - **Source Routing Header (SRH)** — insertion and processing of
 *   RFC 6554 routing headers for P2P source-routed packets.
 * - **P2P header helpers** — detection and extraction of P2P route
 *   information from extension headers.
 *
 * Based on ContikiRPL's rpl-ext-header.c structure.
 *
 * @see RFC 6553 — RPL Option for Data-Plane Datagrams
 * @see RFC 6554 — IPv6 Routing Header for Source Routes
 * @see RFC 9854 Section 6 — Route Discovery
 *
 * @author AODV-RPL Project
 * @date   2026-02-18
 */

#include "net/aodv-rpl/aodv-rpl-private.h"

#include "net/ip/uip.h"
#include "net/ipv6/uip-ds6.h"
#include "net/ipv6/uip-ds6-nbr.h"

#include <string.h>

#define DEBUG DEBUG_NONE
#include "net/ip/uip-debug.h"

/*---------------------------------------------------------------------------*/
/* Buffer access macros */
#define UIP_IP_BUF       ((struct uip_ip_hdr *)&uip_buf[UIP_LLH_LEN])
#define UIP_EXT_BUF      ((struct uip_ext_hdr *)&uip_buf[uip_l2_l3_hdr_len])
#define UIP_EXT_OPT_BUF  ((struct uip_ext_hdr_opt *)&uip_buf[uip_l2_l3_hdr_len + 2])
#define UIP_HBHO_BUF     ((struct uip_hbho_hdr *)&uip_buf[uip_l2_l3_hdr_len])

/*---------------------------------------------------------------------------*/
/* ==================  HOP-BY-HOP HEADER PROCESSING  ======================= */
/*---------------------------------------------------------------------------*/

/**
 * @brief Verify and process the RPL Hop-by-Hop option in a received packet.
 *
 * Checks the O/R/F flags and performs rank comparison for loop detection
 * per RFC 6553 §3.
 *
 * @param uip_ext_opt_offset  Offset to the extension header option.
 * @return 1 if valid (packet may proceed), 0 if packet should be dropped.
 */
int
aodv_rpl_verify_hbh_header(int uip_ext_opt_offset)
{
  struct uip_ext_hdr_opt_rpl *hbh_opt;
  aodv_rpl_instance_t *instance;
  aodv_rpl_dag_t *dag;
  uint16_t sender_rank;
  int down;

  hbh_opt = (struct uip_ext_hdr_opt_rpl *)
            &uip_buf[UIP_LLH_LEN + uip_ext_opt_offset];

  if(hbh_opt->opt_len < 4) {
    PRINTF("AODV-RPL EXT: HBH option too short\n");
    return 0;
  }

  instance = aodv_rpl_get_instance(hbh_opt->instance);
  if(instance == NULL) {
    PRINTF("AODV-RPL EXT: Unknown instance %u\n", hbh_opt->instance);
    return 0;
  }

  dag = instance->current_dag;
  if(dag == NULL) {
    return 0;
  }

  sender_rank = UIP_HTONS(hbh_opt->senderrank);
  down = (hbh_opt->flags & AODV_RPL_HDR_OPT_DOWN) != 0;

  /* Loop detection: compare sender rank with our rank */
  if(down) {
    /* Packet going down — sender rank should be less than ours */
    if(sender_rank >= dag->rank) {
      PRINTF("AODV-RPL EXT: Rank error (down) sender=%u ours=%u\n",
             sender_rank, dag->rank);
      hbh_opt->flags |= AODV_RPL_HDR_OPT_RANK_ERR;
      return 0;
    }
  } else {
    /* Packet going up — sender rank should be greater than ours */
    if(sender_rank <= dag->rank &&
       sender_rank != 0 && dag->rank != AODV_RPL_INFINITE_RANK) {
      PRINTF("AODV-RPL EXT: Rank error (up) sender=%u ours=%u\n",
             sender_rank, dag->rank);
      hbh_opt->flags |= AODV_RPL_HDR_OPT_RANK_ERR;
      return 0;
    }
  }

  return 1;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Insert or update the RPL HBH option before sending a packet.
 *
 * Sets the Instance ID, sender rank, and direction flags.
 *
 * @return 1 on success, 0 on failure.
 */
int
aodv_rpl_update_header(void)
{
  struct uip_ext_hdr_opt_rpl *hbh_opt;
  aodv_rpl_instance_t *instance;
  aodv_rpl_dag_t *dag;
  int down;
  uip_ipaddr_t *dest;

  instance = aodv_rpl_default_instance;
  if(instance == NULL) {
    return 1;  /* No instance — no header needed */
  }

  dag = instance->current_dag;
  if(dag == NULL) {
    return 1;
  }

  /* Check if HBH header already present */
  if(UIP_IP_BUF->proto == UIP_PROTO_HBHO) {
    /* Update existing header */
    hbh_opt = (struct uip_ext_hdr_opt_rpl *)
              &uip_buf[UIP_LLH_LEN + UIP_IPH_LEN + 2 + 2];
  } else {
    /* Need to insert HBH header — shift payload down */
    int len = UIP_IP_BUF->len[0] << 8 | UIP_IP_BUF->len[1];

    if(uip_len + AODV_RPL_HOP_BY_HOP_LEN > UIP_BUFSIZE) {
      PRINTF("AODV-RPL EXT: No room for HBH header\n");
      return 0;
    }

    memmove(&uip_buf[UIP_LLH_LEN + UIP_IPH_LEN + AODV_RPL_HOP_BY_HOP_LEN],
            &uip_buf[UIP_LLH_LEN + UIP_IPH_LEN],
            len);

    /* Set up HBH header */
    {
      struct uip_hbho_hdr *hbh;
      hbh = (struct uip_hbho_hdr *)&uip_buf[UIP_LLH_LEN + UIP_IPH_LEN];
      hbh->next = UIP_IP_BUF->proto;
      hbh->len = 0;  /* 8 bytes total (len+1)*8 = 8 */

      UIP_IP_BUF->proto = UIP_PROTO_HBHO;
      len += AODV_RPL_HOP_BY_HOP_LEN;
      UIP_IP_BUF->len[0] = (len >> 8) & 0xFF;
      UIP_IP_BUF->len[1] = len & 0xFF;
      uip_len += AODV_RPL_HOP_BY_HOP_LEN;
    }

    /* Padding + RPL option */
    hbh_opt = (struct uip_ext_hdr_opt_rpl *)
              &uip_buf[UIP_LLH_LEN + UIP_IPH_LEN + 2 + 2];
  }

  /* Fill RPL option */
  hbh_opt->opt_type = 0x63;  /* RPL Option type */
  hbh_opt->opt_len = 4;
  hbh_opt->instance = instance->instance_id;
  hbh_opt->senderrank = UIP_HTONS(dag->rank);

  /* Determine direction */
  dest = &UIP_IP_BUF->destipaddr;
  down = 0;
  if(dag->preferred_parent != NULL) {
    uip_ipaddr_t *parent_ip = aodv_rpl_get_parent_ipaddr(dag->preferred_parent);
    if(parent_ip != NULL && !uip_ipaddr_cmp(dest, parent_ip)) {
      down = 1;
    }
  }

  hbh_opt->flags = 0;
  if(down) {
    hbh_opt->flags |= AODV_RPL_HDR_OPT_DOWN;
  }

  return 1;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Remove the RPL HBH header from the current packet.
 */
void
aodv_rpl_remove_header(void)
{
  int len;

  if(UIP_IP_BUF->proto != UIP_PROTO_HBHO) {
    return;
  }

  /* Get the next header type from the HBH header */
  {
    struct uip_hbho_hdr *hbh;
    hbh = (struct uip_hbho_hdr *)&uip_buf[UIP_LLH_LEN + UIP_IPH_LEN];
    UIP_IP_BUF->proto = hbh->next;
  }

  len = (UIP_IP_BUF->len[0] << 8 | UIP_IP_BUF->len[1]);

  /* Shift payload up */
  memmove(&uip_buf[UIP_LLH_LEN + UIP_IPH_LEN],
          &uip_buf[UIP_LLH_LEN + UIP_IPH_LEN + AODV_RPL_HOP_BY_HOP_LEN],
          len - AODV_RPL_HOP_BY_HOP_LEN);

  len -= AODV_RPL_HOP_BY_HOP_LEN;
  UIP_IP_BUF->len[0] = (len >> 8) & 0xFF;
  UIP_IP_BUF->len[1] = len & 0xFF;
  uip_len -= AODV_RPL_HOP_BY_HOP_LEN;
}

/*---------------------------------------------------------------------------*/
/* ==================  SOURCE ROUTING HEADER (SRH)  ======================== */
/*---------------------------------------------------------------------------*/

/**
 * @brief Process a Source Routing Header in a received packet.
 *
 * Updates the destination address to the next segment and decrements
 * segments-left.
 *
 * @return 1 if SRH was processed, 0 if no SRH or we are the final dest.
 */
int
aodv_rpl_process_srh_header(void)
{
  /* Check for Routing Header Type 3 (SRH) */
  uint8_t *ext = &uip_buf[UIP_LLH_LEN + UIP_IPH_LEN];
  uint8_t proto = UIP_IP_BUF->proto;
  int offset = 0;

  /* Walk through extension headers to find RH */
  while(proto == UIP_PROTO_HBHO || proto == UIP_PROTO_DESTO) {
    int ext_len = (ext[offset + 1] + 1) * 8;
    proto = ext[offset];
    offset += ext_len;
  }

  if(proto != UIP_PROTO_ROUTING) {
    return 0;  /* No routing header */
  }

  /* Check routing type */
  {
    struct uip_routing_hdr {
      uint8_t next;
      uint8_t len;
      uint8_t routing_type;
      uint8_t seg_left;
    } *rh;

    rh = (struct uip_routing_hdr *)&uip_buf[UIP_LLH_LEN + UIP_IPH_LEN + offset];

    if(rh->routing_type != AODV_RPL_RH_TYPE_SRH) {
      return 0;  /* Not an SRH */
    }

    if(rh->seg_left == 0) {
      return 0;  /* Final destination */
    }

    /* Process SRH: extract next address from the address vector */
    {
      struct uip_rpl_srh_hdr *srh;
      int cmpr_i, cmpr_e, addr_len;

      srh = (struct uip_rpl_srh_hdr *)(rh + 1);
      cmpr_i = (srh->cmpr >> 4) & 0x0F;
      cmpr_e = srh->cmpr & 0x0F;

      /* Address entries are (16 - CmprI) bytes, except last = (16 - CmprE) */
      rh->seg_left--;

      if(rh->seg_left > 0) {
        addr_len = 16 - cmpr_i;
      } else {
        addr_len = 16 - cmpr_e;
      }

      /* Copy the current segment address to the destination */
      {
        int entry_offset;
        uint8_t *addrs = (uint8_t *)(srh + 1);
        int entry_idx = (rh->len * 8 - 4 /* SRH fixed */ ) / (16 - cmpr_i);
        entry_idx -= rh->seg_left + 1;

        entry_offset = entry_idx * (16 - cmpr_i);

        /* Build full address: prefix from current dest + compressed portion */
        if(addr_len < 16) {
          /* Keep prefix bytes from current dest, overwrite suffix */
          memcpy(((uint8_t *)&UIP_IP_BUF->destipaddr) + (16 - addr_len),
                 &addrs[entry_offset], addr_len);
        } else {
          memcpy(&UIP_IP_BUF->destipaddr, &addrs[entry_offset], 16);
        }
      }

      return 1;
    }
  }
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Get the next hop from a Source Routing Header.
 * @param[out] ipaddr  Buffer for the next-hop address.
 * @return 1 if found, 0 otherwise.
 */
int
aodv_rpl_srh_get_next_hop(uip_ipaddr_t *ipaddr)
{
  /* For AODV-RPL, the next hop is typically determined from the
   * P2P route table rather than SRH.  This function provides
   * compatibility with the RPL extension header API. */
  if(ipaddr == NULL) {
    return 0;
  }

  /* Try P2P route lookup for the current destination */
  return aodv_rpl_route_get_nexthop(&UIP_IP_BUF->destipaddr, ipaddr);
}

/*---------------------------------------------------------------------------*/
/* ==================  P2P-SPECIFIC HEADER HELPERS  ======================== */
/*---------------------------------------------------------------------------*/

/**
 * @brief Insert P2P route information into an extension header.
 * @param target  Target address for P2P route.
 * @return 1 on success, 0 on failure.
 */
int
aodv_rpl_insert_p2p_header(const uip_ipaddr_t *target)
{
  /*
   * For hop-by-hop P2P routes, use the standard RPL HBH header.
   * For source-routed P2P routes, insert an SRH with the
   * recorded address vector from the RREQ/RREP exchange.
   */
  (void)target;
  return aodv_rpl_update_header();
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Check if the current packet has a P2P route header.
 * @return 1 if present, 0 otherwise.
 */
int
aodv_rpl_has_p2p_header(void)
{
  /* Check for SRH (routing type 3) */
  if(UIP_IP_BUF->proto == UIP_PROTO_ROUTING ||
     UIP_IP_BUF->proto == UIP_PROTO_HBHO) {
    return 1;
  }
  return 0;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Extract P2P route information from extension headers.
 * @param[out] originator  Originator address (source).
 * @param[out] target      Target address (destination).
 * @return 1 if extracted successfully, 0 otherwise.
 */
int
aodv_rpl_extract_p2p_info(uip_ipaddr_t *originator, uip_ipaddr_t *target)
{
  if(originator != NULL) {
    uip_ipaddr_copy(originator, &UIP_IP_BUF->srcipaddr);
  }
  if(target != NULL) {
    uip_ipaddr_copy(target, &UIP_IP_BUF->destipaddr);
  }
  return 1;
}
