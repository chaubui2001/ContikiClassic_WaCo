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
 *         ORPL anycast address management and 802.15.4 frame parsing.
 *
 * @author
 *         Simon Duquennoy <simonduq@sics.se>
 */

#ifndef ORPL_ANYCAST_H
#define ORPL_ANYCAST_H

#include "orpl-conf.h"
#include "net/linkaddr.h"
#include "net/uip.h"

/*---------------------------------------------------------------------------*/
/* Anycast direction enum */
enum anycast_direction_e {
  direction_up = 0,    /* Towards the root */
  direction_down = 1,  /* Away from the root */
  direction_nbr = 2,   /* To a specific neighbor */
  direction_recover = 3 /* Recovery / false-positive recovery */
};

/*---------------------------------------------------------------------------*/
/* Parsed anycast information from 802.15.4 frames */
struct anycast_parsing_info {
  enum anycast_direction_e direction;
  uint16_t sender_edc;
  uint32_t seqno;
};

/*---------------------------------------------------------------------------*/
/* Public API */

/** @brief Initialize the anycast module. */
void orpl_anycast_init(void);

/** @brief Set anycast address information in the packet buffer.
 *  Encodes direction, EDC, and sequence number into the
 *  link-layer destination address. */
void orpl_anycast_set_packetbuf_addr(void);

/** @brief Parse an 802.15.4 frame for anycast information.
 *  @param data     Pointer to the raw 802.15.4 frame data.
 *  @param len      Length of the frame data.
 *  @param info     Output: parsed anycast information.
 *  @return         Non-zero on successful parse, 0 on failure. */
int orpl_anycast_802154_frame_parse(const uint8_t *data, int len,
                                    struct anycast_parsing_info *info);

/** @brief Determine if a received 802.15.4 frame should be acknowledged.
 *  Uses ORPL's EDC-based forwarder selection logic.
 *  @param data     Pointer to the raw 802.15.4 frame data.
 *  @param len      Length of the frame data.
 *  @return         Non-zero if this node should ACK the frame. */
int orpl_anycast_802154_frame_must_ack(const uint8_t *data, int len);

/*---------------------------------------------------------------------------*/
#endif /* ORPL_ANYCAST_H */
