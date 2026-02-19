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
 *         ORPL routing set implementation (Bloom filter / bitmap).
 *
 * @author
 *         Simon Duquennoy <simonduq@sics.se>
 */

#include "orpl-routing-set.h"
#include "orpl-conf.h"
#include "net/uip.h"

#include <string.h>
#include <stdio.h>

/*---------------------------------------------------------------------------*/
/* Double-buffered routing sets for ageing */
static struct routing_set_s routing_sets[2];
static int active_index = 0;

/*---------------------------------------------------------------------------*/
/**
 * @brief SAX hash function for Bloom filter bit indexing.
 * @param[in] data        Raw byte data to hash (typically IPv6 address).
 * @param[in] len         Length of @p data in bytes.
 * @param[in] hash_index  Initial seed / hash variant index (0..K-1).
 * @return Bit index in [0, ORPL_ROUTING_SET_M).
 *
 * Uses the Shift-Add-XOR hash variant.  Each of the K hash functions
 * for the Bloom filter uses a different @p hash_index seed.
 *
 * @see "ORPL: Opportunistic RPL" (SenSys 2013), Section 3.2
 */
#if ORPL_RS_TYPE == ORPL_RS_TYPE_BLOOM_SAX
static uint16_t
sax_hash(const unsigned char *data, int len, int hash_index)
{
  uint16_t hash = hash_index;
  int i;
  for(i = 0; i < len; i++) {
    hash ^= (hash << 5) + (hash >> 2) + data[i];
  }
  return hash % ORPL_ROUTING_SET_M;
}
#endif /* ORPL_RS_TYPE_BLOOM_SAX */

/*---------------------------------------------------------------------------*/
/**
 * @brief Simple bitmap hash (modulo) for non-Bloom routing sets.
 * @param[in] data  Raw byte data to hash.
 * @param[in] len   Length of @p data in bytes.
 * @return Bit index in [0, ORPL_ROUTING_SET_M).
 *
 * Uses the last 2 bytes of the IPv6 address (IID suffix) as a
 * 16-bit identifier, then maps to a bit index via modulo.
 */
#if ORPL_RS_TYPE == ORPL_RS_TYPE_BITMAP
static uint16_t
bitmap_hash(const unsigned char *data, int len)
{
  /* Use the last two bytes of the IPv6 address as the hash */
  uint16_t id = (data[len - 2] << 8) | data[len - 1];
  return id % ORPL_ROUTING_SET_M;
}
#endif /* ORPL_RS_TYPE_BITMAP */

/*---------------------------------------------------------------------------*/
/**
 * @brief Set a single bit in a routing set.
 * @param[in,out] rs         Routing set to modify.
 * @param[in]     bit_index  Bit position to set (0-based).
 */
static void
rs_set_bit(struct routing_set_s *rs, uint16_t bit_index)
{
  uint16_t byte_index = bit_index / 8;
  uint8_t bit_mask = 1 << (bit_index % 8);
  rs->u8[byte_index] |= bit_mask;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Test whether a bit is set in a routing set.
 * @param[in] rs         Routing set to query.
 * @param[in] bit_index  Bit position to check.
 * @return Non-zero if the bit is set, 0 otherwise.
 */
static int
rs_check_bit(const struct routing_set_s *rs, uint16_t bit_index)
{
  uint16_t byte_index = bit_index / 8;
  uint8_t bit_mask = 1 << (bit_index % 8);
  return (rs->u8[byte_index] & bit_mask) != 0;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Initialize the double-buffered routing sets.
 *
 * Clears both routing set buffers and sets the active index to 0.
 * Called once during orpl_init().
 *
 * ### Call Graph
 * - Called by: orpl_init() in orpl.c
 * - Calls:    memset()
 */
void
orpl_routing_set_init(void)
{
  memset(&routing_sets[0], 0, sizeof(struct routing_set_s));
  memset(&routing_sets[1], 0, sizeof(struct routing_set_s));
  active_index = 0;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Get a pointer to the currently active routing set.
 * @return Pointer to the active routing_set_s buffer.
 *
 * The active set is broadcast to neighbors via UDP.
 */
struct routing_set_s *
orpl_routing_set_get_active(void)
{
  return &routing_sets[active_index];
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Insert an IPv6 address into the routing set (active + warmup).
 * @param[in] addr  IPv6 address to insert.
 *
 * For Bloom filter mode: sets K bits using K different hash seeds.
 * For bitmap mode: sets 1 bit using the IID-based hash.
 * Both the active and warmup buffers are updated to ensure smooth
 * transition during swap.
 *
 * ### Call Graph
 * - Called by: orpl_set_reachable() in orpl.c (when a child is reachable)
 * - Calls:    sax_hash() or bitmap_hash(), rs_set_bit()
 */
void
orpl_routing_set_insert(const uip_ipaddr_t *addr)
{
  const unsigned char *data = (const unsigned char *)addr;
  int len = sizeof(uip_ipaddr_t);

#if ORPL_RS_TYPE == ORPL_RS_TYPE_BLOOM_SAX
  int k;
  for(k = 0; k < ORPL_ROUTING_SET_K; k++) {
    uint16_t h = sax_hash(data, len, k);
    rs_set_bit(&routing_sets[active_index], h);
    /* Also insert into warmup set for smooth transition */
    rs_set_bit(&routing_sets[1 - active_index], h);
  }
#elif ORPL_RS_TYPE == ORPL_RS_TYPE_BITMAP
  uint16_t h = bitmap_hash(data, len);
  rs_set_bit(&routing_sets[active_index], h);
  rs_set_bit(&routing_sets[1 - active_index], h);
#endif
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Merge a received routing set into the local routing set.
 * @param[in] rs  Routing set received from a child node.
 *
 * Performs a bitwise OR of the received set into both the active and
 * warmup buffers.  This propagates reachability information upward
 * through the DODAG.
 *
 * ### Call Graph
 * - Called by: orpl_handle_routing_set_update() in orpl.c
 * - Calls:    (inline bitwise OR loop)
 */
void
orpl_routing_set_merge(const struct routing_set_s *rs)
{
  int i;
  for(i = 0; i < ORPL_ROUTING_SET_BYTES; i++) {
    routing_sets[active_index].u8[i] |= rs->u8[i];
    routing_sets[1 - active_index].u8[i] |= rs->u8[i];
  }
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Test whether an IPv6 address is in the active routing set.
 * @param[in] addr  IPv6 address to look up.
 * @return 1 if the address is (probably) in the set, 0 if definitely not.
 *
 * For Bloom filter: all K hash bits must be set (false positives possible).
 * For bitmap: the single hash bit must be set.
 *
 * @note Bloom filters have a non-zero false positive rate controlled
 *       by ORPL_ROUTING_SET_M and ORPL_ROUTING_SET_K.
 *
 * ### Call Graph
 * - Called by: orpl_anycast_select_forwarder() in orpl-anycast.c
 * - Calls:    sax_hash() or bitmap_hash(), rs_check_bit()
 */
int
orpl_routing_set_contains(const uip_ipaddr_t *addr)
{
  const unsigned char *data = (const unsigned char *)addr;
  int len = sizeof(uip_ipaddr_t);

#if ORPL_RS_TYPE == ORPL_RS_TYPE_BLOOM_SAX
  int k;
  for(k = 0; k < ORPL_ROUTING_SET_K; k++) {
    uint16_t h = sax_hash(data, len, k);
    if(!rs_check_bit(&routing_sets[active_index], h)) {
      return 0;
    }
  }
  return 1;
#elif ORPL_RS_TYPE == ORPL_RS_TYPE_BITMAP
  uint16_t h = bitmap_hash(data, len);
  return rs_check_bit(&routing_sets[active_index], h);
#else
  return 0;
#endif
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Swap the active and warmup routing set buffers.
 *
 * The warmup buffer (which has been accumulating new entries)
 * becomes the active buffer.  The old active buffer is cleared
 * to serve as the new warmup buffer.  This implements ageing:
 * entries not re-inserted during the warmup period are forgotten.
 *
 * @see "ORPL" (SenSys 2013), Section 3.2 — Routing set ageing
 *
 * ### Call Graph
 * - Called by: orpl_trickle_callback() in orpl-timers.c
 * - Calls:    memset()
 */
void
orpl_routing_set_swap(void)
{
  /* Swap active index: the warmup set becomes the active set,
   * and the old active set is cleared for warmup. */
  active_index = 1 - active_index;
  memset(&routing_sets[1 - active_index], 0, sizeof(struct routing_set_s));
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Count the number of bits set in the active routing set.
 * @return Population count (number of 1-bits).
 *
 * Useful for estimating the fill ratio of the Bloom filter
 * and for debug logging.
 */
int
orpl_routing_set_count_bits(void)
{
  int count = 0;
  int i, j;
  for(i = 0; i < ORPL_ROUTING_SET_BYTES; i++) {
    uint8_t byte = routing_sets[active_index].u8[i];
    for(j = 0; j < 8; j++) {
      if(byte & (1 << j)) {
        count++;
      }
    }
  }
  return count;
}
