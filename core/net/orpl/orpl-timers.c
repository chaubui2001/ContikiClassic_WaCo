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
 *         ORPL timer management (Trickle timer for DIO, periodic timer).
 *
 * @author Joakim Eriksson <joakime@sics.se>, Nicolas Tsiftes <nvt@sics.se>
 *         (ORPL adaptation: Simon Duquennoy <simonduq@sics.se>)
 */

#include "contiki-conf.h"
#include "orpl-private.h"
#include "orpl.h"
#include "lib/random.h"
#include "sys/ctimer.h"

#if UIP_CONF_IPV6

#define DEBUG DEBUG_NONE
#include "net/uip-debug.h"

/*---------------------------------------------------------------------------*/
static struct ctimer periodic_timer;

static void handle_periodic_timer(void *ptr);
static void new_dio_interval(orpl_instance_t *instance);
static void handle_dio_timer(void *ptr);

/* dio_send_ok is true if the node is ready to send DIOs */
static uint8_t dio_send_ok;

/*---------------------------------------------------------------------------*/
/**
 * @brief Periodic timer callback — recalculates EDC ranks.
 * @param ptr  Unused.
 *
 * Unlike standard RPL, ORPL does not purge routes or send DIS here.
 * Only EDC recalculation is needed since ORPL uses opportunistic
 * forwarding via routing sets.
 *
 * ### Call Graph
 * - Called by: ctimer (periodic_timer expiry)
 * - Calls:    orpl_recalculate_ranks(), ctimer_reset()
 */
static void
handle_periodic_timer(void *ptr)
{
  /* ORPL doesn't need to purge routes nor send DIS.
   * We just update EDC periodically. */
  orpl_recalculate_ranks();
  ctimer_reset(&periodic_timer);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Start a new Trickle DIO interval.
 * @param[in,out] instance  The ORPL instance whose timer to set.
 *
 * Computes the interval length as 2^(dio_intcurrent) ms, picks a
 * random point in [I/2, I] for the DIO send time, resets the
 * redundancy counter, and schedules handle_dio_timer().
 *
 * @see RFC 6206 — The Trickle Algorithm
 */
static void
new_dio_interval(orpl_instance_t *instance)
{
  uint32_t time;
  clock_time_t ticks;

  time = 1UL << instance->dio_intcurrent;

  /* Convert from milliseconds to CLOCK_TICKS. */
  ticks = (time * CLOCK_SECOND) / 1000;
  instance->dio_next_delay = ticks;

  /* random number between I/2 and I */
  ticks = ticks / 2 + (ticks / 2 * (uint32_t)random_rand()) / RANDOM_RAND_MAX;

  instance->dio_next_delay -= ticks;
  instance->dio_send = 1;

#if ORPL_CONF_STATS
  instance->dio_totint++;
  instance->dio_totrecv += instance->dio_counter;
#endif

  /* reset the redundancy counter */
  instance->dio_counter = 0;

  /* schedule the timer */
  PRINTF("ORPL: Scheduling DIO timer %lu ticks in future (Interval)\n", ticks);
  ctimer_set(&instance->dio_timer, ticks, &handle_dio_timer, instance);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Trickle DIO timer expiry handler.
 * @param ptr  Pointer to the ORPL instance.
 *
 * On first fire (dio_send=1): sends a DIO if the redundancy counter
 * is below the threshold, then also triggers orpl_trickle_callback()
 * which broadcasts routing sets.  On second fire (dio_send=0):
 * doubles the interval and starts a new Trickle period.
 *
 * Postpones transmission until a valid link-local address is available.
 *
 * ### Call Graph
 * - Called by: ctimer (instance->dio_timer expiry)
 * - Calls:    orpl_dio_output(), orpl_trickle_callback(),
 *             new_dio_interval()
 */
static void
handle_dio_timer(void *ptr)
{
  orpl_instance_t *instance;

  instance = (orpl_instance_t *)ptr;

  PRINTF("ORPL: DIO Timer triggered\n");
  if(!dio_send_ok) {
    if(uip_ds6_get_link_local(ADDR_PREFERRED) != NULL) {
      dio_send_ok = 1;
    } else {
      PRINTF("ORPL: Postponing DIO transmission since link local address is not ok\n");
      ctimer_set(&instance->dio_timer, CLOCK_SECOND, &handle_dio_timer, instance);
      return;
    }
  }

  if(instance->dio_send) {
    /* send DIO if counter is less than desired redundancy */
    if(instance->dio_counter < instance->dio_redundancy) {
#if ORPL_CONF_STATS
      instance->dio_totsend++;
#endif
      orpl_dio_output(instance, NULL);
      /* ORPL trickle callback — handles routing set broadcast */
      orpl_trickle_callback(instance);
    } else {
      PRINTF("ORPL: Suppressing DIO transmission (%d >= %d)\n",
             instance->dio_counter, instance->dio_redundancy);
    }
    instance->dio_send = 0;
    PRINTF("ORPL: Scheduling DIO timer %lu ticks in future (sent)\n",
           instance->dio_next_delay);
    ctimer_set(&instance->dio_timer, instance->dio_next_delay, handle_dio_timer, instance);
  } else {
    /* check if we need to double interval */
    if(instance->dio_intcurrent < instance->dio_intmin + instance->dio_intdoubl) {
      instance->dio_intcurrent++;
      PRINTF("ORPL: DIO Timer interval doubled %d\n", instance->dio_intcurrent);
    }
    new_dio_interval(instance);
  }
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Start (or restart) the periodic maintenance timer.
 *
 * Sets a 1-second recurring timer that triggers EDC recalculation.
 */
void
orpl_reset_periodic_timer(void)
{
  ctimer_set(&periodic_timer, CLOCK_SECOND, handle_periodic_timer, NULL);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Reset the Trickle DIO timer to its minimum interval.
 * @param[in,out] instance  The ORPL instance.
 *
 * Called when a topology change is detected (e.g., new parent,
 * routing set update) to accelerate DIO dissemination.
 * Leaf-only nodes never reset the DIO timer.
 *
 * @see RFC 6206 Section 4.2 — Trickle Timer Reset
 */
void
orpl_reset_dio_timer(orpl_instance_t *instance)
{
#if !ORPL_LEAF_ONLY
  /* Do not reset if we are already on the minimum interval. */
  if(instance->dio_intcurrent > instance->dio_intmin) {
    instance->dio_counter = 0;
    instance->dio_intcurrent = instance->dio_intmin;
    new_dio_interval(instance);
  }
#if ORPL_CONF_STATS
  orpl_stats.resets++;
#endif
#endif /* !ORPL_LEAF_ONLY */
}

/*---------------------------------------------------------------------------*/
#endif /* UIP_CONF_IPV6 */
