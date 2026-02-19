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
 *         ORPL anycast implementation.
 *         Handles 802.15.4 frame parsing for anycast, soft-ack callbacks,
 *         and anycast address construction.
 *
 * @author
 *         Simon Duquennoy <simonduq@sics.se>
 */

#include "contiki.h"
#include "orpl.h"
#include "orpl-anycast.h"
#include "orpl-routing-set.h"
#include "orpl-private.h"
#include "net/packetbuf.h"
#include "net/linkaddr.h"

#include <string.h>

#define DEBUG DEBUG_NONE
#include "net/uip-debug.h"

/*---------------------------------------------------------------------------*/
/* UP/DOWN traffic flag */
static int orpl_up_only_flag = 0;

/*---------------------------------------------------------------------------*/
/**
 * @brief Initialize the ORPL anycast subsystem.
 *
 * Resets the directional flag to bi-directional mode.
 * Called once during orpl_init().
 */
void
orpl_anycast_init(void)
{
  orpl_up_only_flag = 0;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Build and set the anycast link-layer address in packetbuf.
 *
 * Encodes the direction (up/down), this node’s EDC, and a fresh
 * end-to-end sequence number into an 8-byte linkaddr_t, then sets
 * it as the packet’s receiver address.
 *
 * Layout (all bytes big-endian):
 * | Byte | Content                              |
 * |------|--------------------------------------|
 * | 0    | direction (3 bits) \| EDC high (5 bits) |
 * | 1    | EDC low (8 bits)                      |
 * | 2–5  | sequence number (32-bit)              |
 * | 6–7  | reserved / zero                       |
 *
 * ### Call Graph
 * - Called by: ORPL output path (before MAC submission)
 * - Calls:    orpl_current_edc(), orpl_get_new_seqno(), packetbuf_set_addr()
 */
void
orpl_anycast_set_packetbuf_addr(void)
{
  /* The anycast address contains the following information:
   * - direction, among up, down, nbr, recover
   * - the EDC of the sender
   * - the end-to-end sequence number
   *
   * Layout in linkaddr_t (8 bytes):
   *   byte[0]: direction (3 bits) | EDC high (5 bits)
   *   byte[1]: EDC low (8 bits)
   *   byte[2..5]: sequence number (32 bits, big-endian)
   *   byte[6..7]: reserved / zero
   */
  linkaddr_t addr;
  enum anycast_direction_e direction;
  uint16_t neighbor_edc;
  uint32_t seqno;

  memset(&addr, 0, sizeof(addr));

  /* Set direction */
  if(orpl_up_only_flag) {
    direction = direction_up;
  } else {
    direction = direction_down;
  }

  /* Set EDC */
  neighbor_edc = orpl_current_edc();

  /* Set sequence number */
  seqno = orpl_get_new_seqno();

  /* Build the anycast address */
  addr.u8[0] = (direction & 0x07) << 5;       /* Direction in first 3 bits */
  addr.u8[0] |= (neighbor_edc >> 8) & 0x1f;   /* EDC high byte */
  addr.u8[1] = neighbor_edc & 0xff;            /* EDC low byte */
  addr.u8[2] = (seqno >> 24) & 0xff;
  addr.u8[3] = (seqno >> 16) & 0xff;
  addr.u8[4] = (seqno >> 8) & 0xff;
  addr.u8[5] = seqno & 0xff;

  /* Set the address in packetbuf */
  packetbuf_set_addr(PACKETBUF_ADDR_RECEIVER, &addr);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Parse anycast fields from an 802.15.4 frame’s destination address.
 * @param[in]  data  Raw 802.15.4 destination address bytes.
 * @param[in]  len   Length of @p data in bytes (≥ 6 required).
 * @param[out] info  Parsed anycast fields (direction, sender EDC, seqno).
 * @return 1 on success, 0 on parse failure.
 *
 * ### Call Graph
 * - Called by: orpl_anycast_802154_frame_must_ack()
 * - Calls:    (none — pure parser)
 */
int
orpl_anycast_802154_frame_parse(const uint8_t *data, int len,
                                struct anycast_parsing_info *info)
{
  /* Parse anycast info from the destination address in an 802.15.4 frame.
   * This is a simplified parser that extracts the anycast fields from
   * the link-layer destination address. */
  if(info == NULL || data == NULL || len < 6) {
    return 0;
  }

  /* Extract direction */
  info->direction = (enum anycast_direction_e)((data[0] >> 5) & 0x07);

  /* Extract sender EDC */
  info->sender_edc = ((uint16_t)(data[0] & 0x1f) << 8) | data[1];

  /* Extract sequence number */
  info->seqno = ((uint32_t)data[2] << 24) |
                ((uint32_t)data[3] << 16) |
                ((uint32_t)data[4] << 8) |
                (uint32_t)data[5];

  return 1;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Determine if this node should soft-ACK an anycast frame.
 * @param[in] data  Raw 802.15.4 destination address bytes.
 * @param[in] len   Length of @p data in bytes.
 * @return 1 if this node should ACK (it is a suitable forwarder), 0 otherwise.
 *
 * Decision logic:
 * - **Upward**: ACK if our EDC is strictly lower than the sender’s.
 * - **Downward**: ACK if our EDC is higher (closer to the destination).
 * - **Recover**: ACK if our EDC is lower (better path to root).
 *
 * @note Routing-set membership check (for downward traffic) is done
 *       at a higher layer, not here.
 *
 * ### Call Graph
 * - Called by: MAC layer soft-ACK decision callback
 * - Calls:    orpl_anycast_802154_frame_parse(), orpl_current_edc()
 */
int
orpl_anycast_802154_frame_must_ack(const uint8_t *data, int len)
{
  struct anycast_parsing_info info;
  uint16_t my_edc;

  if(!orpl_anycast_802154_frame_parse(data, len, &info)) {
    return 0;
  }

  my_edc = orpl_current_edc();

  /* Determine if this node is a suitable anycast forwarder:
   * - For upward traffic: we must have a LOWER EDC than the sender
   * - For downward traffic: we must have a HIGHER EDC and the destination
   *   must be in our routing set */
  switch(info.direction) {
  case direction_up:
    /* We should ACK if our EDC is strictly lower */
    return (my_edc < info.sender_edc);

  case direction_down:
    /* We should ACK if our EDC is higher (closer to destination).
     * The actual destination check via routing set is done at a higher layer. */
    return (my_edc > info.sender_edc);

  case direction_recover:
    /* Recovery: accept if we are a neighbor with better EDC */
    return (my_edc < info.sender_edc);

  default:
    return 0;
  }
}
