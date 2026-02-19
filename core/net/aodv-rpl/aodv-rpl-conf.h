/**
 * @file aodv-rpl-conf.h
 * @brief Compile-time configuration for AODV-RPL (RFC 9854).
 *
 * All tuneable parameters live here.  Application code overrides
 * a macro by defining `AODV_RPL_CONF_<NAME>` before this header is
 * included (typically in `project-conf.h`).
 *
 * Based on ContikiRPL's rpl-conf.h.
 *
 * @see RFC 9854
 * @see rpl-conf.h — reference configuration header
 *
 * @author AODV-RPL Project
 * @date   2026-02-18
 */

#ifndef AODV_RPL_CONF_H
#define AODV_RPL_CONF_H

/*---------------------------------------------------------------------------*/
/** @name Instance and DAG limits
 *  @{ */

/** Maximum simultaneous RPL Instances. */
#ifdef AODV_RPL_CONF_MAX_INSTANCES
#define AODV_RPL_MAX_INSTANCES AODV_RPL_CONF_MAX_INSTANCES
#else
#define AODV_RPL_MAX_INSTANCES 3
#endif

/** Maximum DAGs per RPL Instance. */
#ifdef AODV_RPL_CONF_MAX_DAG_PER_INSTANCE
#define AODV_RPL_MAX_DAG_PER_INSTANCE AODV_RPL_CONF_MAX_DAG_PER_INSTANCE
#else
#define AODV_RPL_MAX_DAG_PER_INSTANCE 2
#endif

/** Maximum P2P routes stored simultaneously. */
#ifdef AODV_RPL_CONF_MAX_P2P_ROUTES
#define AODV_RPL_MAX_P2P_ROUTES AODV_RPL_CONF_MAX_P2P_ROUTES
#else
#define AODV_RPL_MAX_P2P_ROUTES 8
#endif

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Mode of Operation
 *  @{ */

/** MOP 4 = P2P Route Discovery (RFC 9854). */
#define AODV_RPL_MOP_P2P_ROUTE_DISCOVERY 4

/** Default MOP used when creating a DODAG. */
#ifdef AODV_RPL_CONF_MOP
#define AODV_RPL_MOP_DEFAULT AODV_RPL_CONF_MOP
#else
#define AODV_RPL_MOP_DEFAULT AODV_RPL_MOP_P2P_ROUTE_DISCOVERY
#endif

/** Convenience alias — code may use AODV_RPL_MOP instead of _DEFAULT. */
#ifndef AODV_RPL_MOP
#define AODV_RPL_MOP AODV_RPL_MOP_DEFAULT
#endif

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Objective Function
 *  @{ */

/** Default Objective Code Point. MRHOF = 1, OF0 = 0. */
#ifdef AODV_RPL_CONF_OF_OCP
#define AODV_RPL_OF_OCP AODV_RPL_CONF_OF_OCP
#else
#define AODV_RPL_OF_OCP 1   /* MRHOF by default */
#endif

/** OCP values (RFC 6550/6552/6719). */
#define AODV_RPL_OCP_OF0     0
#define AODV_RPL_OCP_MRHOF   1

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Trickle Timer Parameters (RFC 6206 / RFC 6550 §8.3)
 *  @{ */

/** DIO Interval Min (Imin = 2^val ms). */
#ifdef AODV_RPL_CONF_DIO_INTERVAL_MIN
#define AODV_RPL_DIO_INTERVAL_MIN AODV_RPL_CONF_DIO_INTERVAL_MIN
#else
#define AODV_RPL_DIO_INTERVAL_MIN 12  /* 2^12 ms ≈ 4 s */
#endif

/** DIO Interval Doublings (Imax = Imin × 2^val). */
#ifdef AODV_RPL_CONF_DIO_INTERVAL_DOUBLINGS
#define AODV_RPL_DIO_INTERVAL_DOUBLINGS AODV_RPL_CONF_DIO_INTERVAL_DOUBLINGS
#else
#define AODV_RPL_DIO_INTERVAL_DOUBLINGS 8
#endif

/** DIO Redundancy Constant (k). */
#ifdef AODV_RPL_CONF_DIO_REDUNDANCY
#define AODV_RPL_DIO_REDUNDANCY AODV_RPL_CONF_DIO_REDUNDANCY
#else
#define AODV_RPL_DIO_REDUNDANCY 10
#endif

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Rank Parameters
 *  @{ */

/** Infinite rank sentinel. */
#define AODV_RPL_INFINITE_RANK 0xFFFF

/** Minimum Hop Rank Increase (MinHopRankIncrease). */
#ifdef AODV_RPL_CONF_MIN_HOPRANKINC
#define AODV_RPL_MIN_HOPRANKINC AODV_RPL_CONF_MIN_HOPRANKINC
#else
#define AODV_RPL_MIN_HOPRANKINC 256
#endif

/** Maximum Rank Increase before poisoning. */
#ifdef AODV_RPL_CONF_MAX_RANKINC
#define AODV_RPL_MAX_RANKINC AODV_RPL_CONF_MAX_RANKINC
#else
#define AODV_RPL_MAX_RANKINC (7 * AODV_RPL_MIN_HOPRANKINC)
#endif

/** Root rank — the rank of a DODAG root (= MinHopRankIncrease). */
#define AODV_RPL_ROOT_RANK(instance) ((instance)->min_hoprankinc)

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Route Lifetime
 *  @{ */

/** Default route lifetime (in lifetime_unit multiples). */
#ifdef AODV_RPL_CONF_DEFAULT_LIFETIME
#define AODV_RPL_DEFAULT_LIFETIME AODV_RPL_CONF_DEFAULT_LIFETIME
#else
#define AODV_RPL_DEFAULT_LIFETIME 30
#endif

/** Lifetime unit in seconds. */
#ifdef AODV_RPL_CONF_DEFAULT_LIFETIME_UNIT
#define AODV_RPL_DEFAULT_LIFETIME_UNIT AODV_RPL_CONF_DEFAULT_LIFETIME_UNIT
#else
#define AODV_RPL_DEFAULT_LIFETIME_UNIT 60
#endif

/** Infinite route lifetime sentinel. */
#define AODV_RPL_ROUTE_INFINITE_LIFETIME 0xFFFFFFFF

/** Delete period (seconds) — stale route kept before purge. */
#ifdef AODV_RPL_CONF_DELETE_PERIOD
#define AODV_RPL_DELETE_PERIOD AODV_RPL_CONF_DELETE_PERIOD
#else
#define AODV_RPL_DELETE_PERIOD 60
#endif

/** Default Metric Container type (IANA type). */
#ifdef AODV_RPL_CONF_DAG_MC
#define AODV_RPL_DAG_MC AODV_RPL_CONF_DAG_MC
#else
#define AODV_RPL_DAG_MC AODV_RPL_DAG_MC_NONE
#endif

/**
 * Compute route lifetime in lifetime-unit multiples.
 * Override via AODV_RPL_CONF_LIFETIME(instance, default_lifetime).
 */
#ifdef AODV_RPL_CONF_LIFETIME
#define AODV_RPL_LIFETIME(instance, default_lifetime) \
    AODV_RPL_CONF_LIFETIME(instance, default_lifetime)
#else
#define AODV_RPL_LIFETIME(instance, default_lifetime) (default_lifetime)
#endif

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Instance ID
 *  @{ */

/** Base Instance ID for locally-assigned P2P instances. */
#ifdef AODV_RPL_CONF_INSTANCE_ID_BASE
#define AODV_RPL_INSTANCE_ID_BASE AODV_RPL_CONF_INSTANCE_ID_BASE
#else
#define AODV_RPL_INSTANCE_ID_BASE 0x80
#endif

/** Default Instance ID for root creation. */
#ifdef AODV_RPL_CONF_DEFAULT_INSTANCE
#define AODV_RPL_DEFAULT_INSTANCE AODV_RPL_CONF_DEFAULT_INSTANCE
#else
#define AODV_RPL_DEFAULT_INSTANCE 0x1e
#endif

/** @} */

/*---------------------------------------------------------------------------*/
/** @name RREP Wait Time (RFC 9854 §6.3)
 *  @{ */

/** Divisor for RREP_WAIT_TIME = L_duration / divisor. */
#ifdef AODV_RPL_CONF_RREP_WAIT_DIVISOR
#define AODV_RPL_RREP_WAIT_DIVISOR AODV_RPL_CONF_RREP_WAIT_DIVISOR
#else
#define AODV_RPL_RREP_WAIT_DIVISOR 4
#endif

/** Rejoin re-enable time in seconds (RFC 9854 §4.1). */
#ifdef AODV_RPL_CONF_REJOIN_REENABLE
#define AODV_RPL_REJOIN_REENABLE AODV_RPL_CONF_REJOIN_REENABLE
#else
#define AODV_RPL_REJOIN_REENABLE 300
#endif

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Feature Toggles
 *  @{ */

/** Enable protocol statistics counters. */
#ifdef AODV_RPL_CONF_STATS
#define AODV_RPL_STATS AODV_RPL_CONF_STATS
#else
#define AODV_RPL_STATS 0
#endif

/** Enable Metric Container support. */
#ifdef AODV_RPL_CONF_WITH_MC
#define AODV_RPL_WITH_MC AODV_RPL_CONF_WITH_MC
#else
#define AODV_RPL_WITH_MC 1
#endif

/** Enable DAO-ACK processing. */
#ifdef AODV_RPL_CONF_WITH_DAO_ACK
#define AODV_RPL_WITH_DAO_ACK AODV_RPL_CONF_WITH_DAO_ACK
#else
#define AODV_RPL_WITH_DAO_ACK 1
#endif

/** Enable parent probing. */
#ifdef AODV_RPL_CONF_WITH_PROBING
#define AODV_RPL_WITH_PROBING AODV_RPL_CONF_WITH_PROBING
#else
#define AODV_RPL_WITH_PROBING 1
#endif

/** Probing interval in seconds. */
#ifdef AODV_RPL_CONF_PROBING_INTERVAL
#define AODV_RPL_PROBING_INTERVAL AODV_RPL_CONF_PROBING_INTERVAL
#else
#define AODV_RPL_PROBING_INTERVAL (2 * 60)
#endif

/** Enable multicast support. */
#ifdef AODV_RPL_CONF_WITH_MULTICAST
#define AODV_RPL_WITH_MULTICAST AODV_RPL_CONF_WITH_MULTICAST
#else
#define AODV_RPL_WITH_MULTICAST 0
#endif

/** Enable non-storing mode support. */
#ifdef AODV_RPL_CONF_WITH_NON_STORING
#define AODV_RPL_WITH_NON_STORING AODV_RPL_CONF_WITH_NON_STORING
#else
#define AODV_RPL_WITH_NON_STORING 0
#endif

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Link Symmetry Detection (RFC 9854 §5 / Appendix A)
 *  @{ */

/** ETX threshold for considering a link symmetric.
 *  Fixed-point (× LINK_STATS_ETX_DIVISOR). */
#ifdef AODV_RPL_CONF_SYMMETRIC_ETX_THRESHOLD
#define AODV_RPL_SYMMETRIC_ETX_THRESHOLD AODV_RPL_CONF_SYMMETRIC_ETX_THRESHOLD
#else
#define AODV_RPL_SYMMETRIC_ETX_THRESHOLD 384  /* ETX ≤ 3.0 */
#endif

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Periodic Timer
 *  @{ */

/** Period of the route-maintenance timer (seconds). */
#ifdef AODV_RPL_CONF_PERIODIC_INTERVAL
#define AODV_RPL_PERIODIC_INTERVAL AODV_RPL_CONF_PERIODIC_INTERVAL
#else
#define AODV_RPL_PERIODIC_INTERVAL 60
#endif

/** @} */

/*---------------------------------------------------------------------------*/
/** @name P2P Route Discovery Parameters (RFC 9854 §5)
 *  @{ */

/** Default address compression (0–15, # prefix octets elided). */
#ifdef AODV_RPL_CONF_COMPR
#define AODV_RPL_COMPR AODV_RPL_CONF_COMPR
#else
#define AODV_RPL_COMPR 0
#endif

/** Default L-field (route lifetime code). */
#ifdef AODV_RPL_CONF_L_DEFAULT
#define AODV_RPL_L_DEFAULT AODV_RPL_CONF_L_DEFAULT
#else
#define AODV_RPL_L_DEFAULT 2  /* 64 seconds */
#endif

/** Default RankLimit. 0 means unlimited. */
#ifdef AODV_RPL_CONF_RANK_LIMIT_DEFAULT
#define AODV_RPL_RANK_LIMIT_DEFAULT AODV_RPL_CONF_RANK_LIMIT_DEFAULT
#else
#define AODV_RPL_RANK_LIMIT_DEFAULT 0
#endif

/** Maximum entries in the Address Vector (H=0 mode). */
#ifdef AODV_RPL_CONF_MAX_ADDR_VECTOR_ADDRS
#define AODV_RPL_MAX_ADDR_VECTOR_ADDRS AODV_RPL_CONF_MAX_ADDR_VECTOR_ADDRS
#else
#define AODV_RPL_MAX_ADDR_VECTOR_ADDRS 10
#endif

/** @} */

#endif /* AODV_RPL_CONF_H */
