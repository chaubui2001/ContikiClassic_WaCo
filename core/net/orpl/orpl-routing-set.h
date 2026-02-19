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
 *         ORPL routing set data structures and API (Bloom filter / bitmap).
 *
 * @author
 *         Simon Duquennoy <simonduq@sics.se>
 */

#ifndef ORPL_ROUTING_SET_H
#define ORPL_ROUTING_SET_H

#include "orpl-conf.h"
#include "net/uip.h"

/*---------------------------------------------------------------------------*/
/* Routing set byte length (derived from bit length) */
#define ORPL_ROUTING_SET_BYTES  (ORPL_ROUTING_SET_M / 8)

/*---------------------------------------------------------------------------*/
/* The routing set data structure */
struct routing_set_s {
  unsigned char u8[ORPL_ROUTING_SET_BYTES];
};

/*---------------------------------------------------------------------------*/
/* Routing set broadcast payload structure */
struct routing_set_broadcast_s {
  uint16_t edc;
  struct routing_set_s rs;
};

/*---------------------------------------------------------------------------*/
/* Public API */

/** @brief Initialize the routing set module (double-buffer). */
void orpl_routing_set_init(void);

/** @brief Get a pointer to the active (current) routing set. */
struct routing_set_s *orpl_routing_set_get_active(void);

/** @brief Insert an IPv6 address into the active routing set. */
void orpl_routing_set_insert(const uip_ipaddr_t *addr);

/** @brief Merge another routing set into the active one. */
void orpl_routing_set_merge(const struct routing_set_s *rs);

/** @brief Check if an IPv6 address is contained in the active routing set.
 *  @return Non-zero if the address is (probably) in the set. */
int orpl_routing_set_contains(const uip_ipaddr_t *addr);

/** @brief Swap the active and warmup routing sets (for ageing). */
void orpl_routing_set_swap(void);

/** @brief Count the number of set bits in the active routing set. */
int orpl_routing_set_count_bits(void);

/*---------------------------------------------------------------------------*/
#endif /* ORPL_ROUTING_SET_H */
