/**
 * @file aodv-rpl-timers.c
 * @brief Timer management for AODV-RPL (RFC 9854 / RFC 6206).
 *
 * Manages all protocol timers:
 * - **DIO Trickle timer** (RFC 6206): adaptive DIO transmission
 * - **DAO timer**: periodic DAO transmission
 * - **Periodic timer**: route purging, DAG maintenance
 * - **L-field timer** (RFC 9854 §4.1): RREQ/RREP-Instance lifetime
 * - **RREP_WAIT timer** (RFC 9854 §6.3): delayed RREP at TargNode
 *
 * Based on ContikiRPL's rpl-timers.c structure.
 *
 * @see RFC 6206 — The Trickle Algorithm
 * @see RFC 9854 Section 6 — Protocol Operation
 *
 * @author AODV-RPL Project
 * @date   2026-02-18
 */

#include "net/aodv-rpl/aodv-rpl-private.h"

#include "sys/ctimer.h"
#include "sys/clock.h"
#include "random.h"

#include <string.h>

#define DEBUG DEBUG_NONE
#include "net/ip/uip-debug.h"

/*---------------------------------------------------------------------------*/
/* Periodic maintenance timer */
static struct ctimer periodic_timer;
#define AODV_RPL_PERIODIC_TIMER_INTERVAL \
  (AODV_RPL_PERIODIC_INTERVAL * CLOCK_SECOND)

/*---------------------------------------------------------------------------*/
/* ========================  TRICKLE DIO TIMER  ============================ */
/*---------------------------------------------------------------------------*/

/**
 * @brief DIO Trickle timer callback.
 *
 * Implements RFC 6206: when the timer fires, if the counter is below
 * the redundancy constant, send a DIO.  Then schedule the next interval.
 */
static void
handle_dio_timer(void *ptr)
{
  aodv_rpl_instance_t *instance = (aodv_rpl_instance_t *)ptr;

  if(!instance->used) {
    return;
  }

  if(instance->dio_send) {
    /* Check redundancy constant */
    if(instance->dio_redundancy == 0 ||
       instance->dio_counter < instance->dio_redundancy) {
      /* Send DIO */
      aodv_rpl_dio_output(instance, NULL);
#if AODV_RPL_CONF_STATS
      instance->dio_totsend++;
#endif
    }
    instance->dio_send = 0;
  }

  /* Schedule next half-interval event */
  {
    clock_time_t interval;
    clock_time_t half;

    interval = aodv_rpl_calc_trickle_interval(instance->dio_intmin,
                                               instance->dio_intdoubl,
                                               instance->dio_intcurrent);
    half = interval / 2;
    /* Random time in [I/2, I) */
    instance->dio_next_delay = half + (random_rand() % half);
    instance->dio_send = 1;

    ctimer_set(&instance->dio_timer, instance->dio_next_delay,
               handle_dio_timer, instance);
  }

  /* Double interval if not at max */
  if(instance->dio_intcurrent < instance->dio_intdoubl) {
    instance->dio_intcurrent++;
  }

#if AODV_RPL_CONF_STATS
  instance->dio_totint++;
#endif
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Reset the DIO Trickle timer (inconsistency detected).
 *
 * Resets Icurrent to Imin and restarts the timer.  Called when
 * topology changes occur (new parent, rank change, version change).
 */
void
aodv_rpl_reset_dio_timer(aodv_rpl_instance_t *instance)
{
  if(instance == NULL || !instance->used) {
    return;
  }

  instance->dio_intcurrent = 0;
  instance->dio_counter = 0;
  instance->dio_send = 1;

  /* Start at Imin */
  {
    clock_time_t interval;
    interval = aodv_rpl_calc_trickle_interval(instance->dio_intmin,
                                               instance->dio_intdoubl, 0);
    /* Random jitter in [0, interval/2) */
    instance->dio_next_delay = random_rand() % (interval / 2 + 1);
    ctimer_set(&instance->dio_timer, instance->dio_next_delay,
               handle_dio_timer, instance);
  }

  PRINTF("AODV-RPL Timers: DIO Trickle reset for instance %u\n",
         instance->instance_id);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Schedule the next DIO transmission.
 *
 * Used for explicit one-shot DIO scheduling (e.g., after DIS reception).
 */
void
aodv_rpl_schedule_dio(aodv_rpl_instance_t *instance)
{
  if(instance == NULL || !instance->used) {
    return;
  }

  instance->dio_send = 1;
  if(!ctimer_expired(&instance->dio_timer)) {
    return;  /* Timer already running */
  }

  /* Send soon with small jitter */
  ctimer_set(&instance->dio_timer,
             CLOCK_SECOND / 8 + (random_rand() % (CLOCK_SECOND / 4)),
             handle_dio_timer, instance);
}

/*---------------------------------------------------------------------------*/
/* ===========================  DAO TIMER  ================================= */
/*---------------------------------------------------------------------------*/

/**
 * @brief DAO timer callback.
 */
static void
handle_dao_timer(void *ptr)
{
  aodv_rpl_instance_t *instance = (aodv_rpl_instance_t *)ptr;
  aodv_rpl_dag_t *dag;

  if(!instance->used) {
    return;
  }

  dag = instance->current_dag;
  if(dag == NULL || dag->preferred_parent == NULL) {
    return;
  }

  /* Send DAO to preferred parent */
  aodv_rpl_dao_output(dag->preferred_parent, instance->default_lifetime);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Schedule a DAO transmission with jitter.
 */
void
aodv_rpl_schedule_dao(aodv_rpl_instance_t *instance)
{
  if(instance == NULL || !instance->used) {
    return;
  }

  ctimer_set(&instance->dao_timer,
             CLOCK_SECOND + (random_rand() % (CLOCK_SECOND * 4)),
             handle_dao_timer, instance);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Schedule an immediate DAO transmission.
 */
void
aodv_rpl_schedule_dao_now(aodv_rpl_instance_t *instance)
{
  if(instance == NULL || !instance->used) {
    return;
  }

  /* Small jitter to avoid collision */
  ctimer_set(&instance->dao_timer,
             random_rand() % (CLOCK_SECOND / 4),
             handle_dao_timer, instance);
}

/*---------------------------------------------------------------------------*/
/* ==================  L-FIELD TIMER (RFC 9854 §4.1)  ====================== */
/*---------------------------------------------------------------------------*/

/**
 * @brief L-field timer callback.
 *
 * When the L-field lifetime expires, the RREQ/RREP-Instance MUST be
 * torn down (RFC 9854 Section 6.1).
 */
static void
handle_l_field_timer(void *ptr)
{
  aodv_rpl_instance_t *instance = (aodv_rpl_instance_t *)ptr;

  if(!instance->used || !instance->is_rreq_instance) {
    return;
  }

  PRINTF("AODV-RPL Timers: L-field expired for instance %u\n",
         instance->instance_id);

  /* Free the instance — RFC 9854 §6.1 */
  aodv_rpl_free_instance(instance);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Start the L-field lifetime timer for an RREQ/RREP-Instance.
 *
 * Converts the L-field value to seconds and starts a ctimer.
 */
void
aodv_rpl_start_l_field_timer(aodv_rpl_instance_t *instance)
{
  uint32_t lifetime_s;

  if(instance == NULL || !instance->used) {
    return;
  }

  switch(instance->l_field & 0x03) {
  case 0:  return;  /* L=0: no time limit */
  case 1:  lifetime_s = 16;  break;
  case 2:  lifetime_s = 64;  break;
  case 3:  lifetime_s = 256; break;
  default: lifetime_s = 64;  break;
  }

  ctimer_set(&instance->l_field_timer,
             (clock_time_t)lifetime_s * CLOCK_SECOND,
             handle_l_field_timer, instance);

  PRINTF("AODV-RPL Timers: L-field timer set to %lu s for instance %u\n",
         (unsigned long)lifetime_s, instance->instance_id);
}

/*---------------------------------------------------------------------------*/
/* ===============  RREP_WAIT TIMER (RFC 9854 §6.3)  ======================= */
/*---------------------------------------------------------------------------*/

/**
 * @brief RREP_WAIT timer callback.
 *
 * At the TargNode: when RREP_WAIT_TIME expires without receiving a
 * better RREQ, the TargNode sends its RREP to the OrigNode.
 */
static void
handle_rrep_wait_timer(void *ptr)
{
  aodv_rpl_instance_t *instance = (aodv_rpl_instance_t *)ptr;

  if(!instance->used) {
    return;
  }

  PRINTF("AODV-RPL Timers: RREP_WAIT expired for instance %u\n",
         instance->instance_id);

  /*
   * The actual RREP generation is handled by the ICMPv6 layer.
   * This timer callback signals that it's time to send the RREP.
   * The RREP output function is called from aodv-rpl-icmp6.c
   * which monitors this timer.
   */
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Start the RREP_WAIT timer.
 *
 * RREP_WAIT_TIME = L_duration / AODV_RPL_RREP_WAIT_DIVISOR.
 * If L=0, no timer is started (send RREP immediately).
 */
void
aodv_rpl_start_rrep_wait_timer(aodv_rpl_instance_t *instance)
{
  uint32_t duration_s;
  clock_time_t wait;

  if(instance == NULL || !instance->used) {
    return;
  }

  /* Compute L_duration */
  switch(instance->l_field & 0x03) {
  case 0:  return;  /* L=0: no wait, send immediately */
  case 1:  duration_s = 16;  break;
  case 2:  duration_s = 64;  break;
  case 3:  duration_s = 256; break;
  default: duration_s = 64;  break;
  }

  wait = (clock_time_t)(duration_s / AODV_RPL_RREP_WAIT_DIVISOR) * CLOCK_SECOND;
  if(wait == 0) {
    wait = CLOCK_SECOND;  /* Minimum 1 second */
  }

  ctimer_set(&instance->rrep_wait_timer, wait,
             handle_rrep_wait_timer, instance);

  PRINTF("AODV-RPL Timers: RREP_WAIT set to %lu ticks for instance %u\n",
         (unsigned long)wait, instance->instance_id);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Cancel the RREP_WAIT timer.
 *
 * Called when a better RREQ is received before the timer fires,
 * or when the RREP has been sent.
 */
void
aodv_rpl_cancel_rrep_wait_timer(aodv_rpl_instance_t *instance)
{
  if(instance == NULL) {
    return;
  }
  ctimer_stop(&instance->rrep_wait_timer);
}

/*---------------------------------------------------------------------------*/
/* =====================  PERIODIC MAINTENANCE  ============================ */
/*---------------------------------------------------------------------------*/

/**
 * @brief Periodic maintenance timer callback.
 *
 * Runs every AODV_RPL_PERIODIC_INTERVAL seconds to:
 * 1. Purge expired DAGs
 * 2. Purge expired P2P routes
 * 3. Run node storage periodic cleanup
 */
static void
handle_periodic_timer(void *ptr)
{
  /* Purge expired DAGs */
  aodv_rpl_purge_dags();

  /* Purge expired P2P routes */
  aodv_rpl_p2p_route_purge();

  /* Node storage maintenance */
  aodv_rpl_ns_periodic();

  /* Restart periodic timer */
  ctimer_reset(&periodic_timer);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Initialize the timer subsystem.
 *
 * Starts the periodic maintenance timer.  Called once from aodv_rpl_init().
 */
void
aodv_rpl_timers_init(void)
{
  ctimer_set(&periodic_timer, AODV_RPL_PERIODIC_TIMER_INTERVAL,
             handle_periodic_timer, NULL);

  PRINTF("AODV-RPL Timers: Initialized (period=%u s)\n",
         AODV_RPL_PERIODIC_INTERVAL);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Cancel a pending DAO transmission for an instance.
 * @param instance  The instance whose DAO timer should be stopped.
 *
 * Called during instance teardown (aodv_rpl_free_instance()).
 */
void
aodv_rpl_cancel_dao(aodv_rpl_instance_t *instance)
{
  if(instance == NULL) {
    return;
  }
  ctimer_stop(&instance->dao_timer);
  ctimer_stop(&instance->dao_lifetime_timer);
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Schedule neighbor probing for an instance.
 * @param instance  The instance to probe.
 *
 * In the current implementation, probing is handled implicitly via
 * the periodic timer and DIO/DIS exchanges.  This is a placeholder
 * for future explicit probing support.
 */
void
aodv_rpl_schedule_probing(aodv_rpl_instance_t *instance)
{
  /* Probing is handled via the periodic timer; no-op for now */
  (void)instance;
}

/*---------------------------------------------------------------------------*/
/**
 * @brief Reset (restart) the periodic maintenance timer.
 *
 * Called once during aodv_rpl_init() to start the periodic timer.
 */
void
aodv_rpl_reset_periodic_timer(void)
{
  ctimer_set(&periodic_timer, AODV_RPL_PERIODIC_TIMER_INTERVAL,
             handle_periodic_timer, NULL);
}
