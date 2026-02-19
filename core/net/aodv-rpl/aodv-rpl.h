/**
 * @file aodv-rpl.h
 * @brief Public API and type definitions for AODV-RPL (RFC 9854).
 *
 * This is the main public header for the AODV-RPL module, analogous to
 * ContikiRPL's `rpl.h`.  It provides:
 *
 * - Core data types: rank, parent, prefix, DAG, instance, OF vtable
 * - Metric container types (RFC 6551)
 * - Operating mode enumeration
 * - Public function declarations (init, mode, route discovery, etc.)
 * - Neighbor table declarations
 *
 * All AODV-RPL source files should `#include "net/aodv-rpl/aodv-rpl.h"`.
 *
 * @see RFC 9854
 * @see rpl.h — reference public API header
 *
 * @author AODV-RPL Project
 * @date   2026-02-18
 */

#ifndef AODV_RPL_H
#define AODV_RPL_H

#include "net/aodv-rpl/aodv-rpl-conf.h"

#include "lib/list.h"
#include "net/ip/uip.h"
#include "net/ipv6/uip-ds6.h"
#include "net/nbr-table.h"
#include "sys/ctimer.h"

/*---------------------------------------------------------------------------*/
/** @name Fundamental typedefs
 *  @{ */
typedef uint16_t aodv_rpl_rank_t;
typedef uint16_t aodv_rpl_ocp_t;
/** @} */

/*---------------------------------------------------------------------------*/
/** @name Metric Container Types (RFC 6551)
 *  @{ */

/* IANA Routing Metric/Constraint Type */
#define AODV_RPL_DAG_MC_NONE              0
#define AODV_RPL_DAG_MC_NSA               1
#define AODV_RPL_DAG_MC_ENERGY            2
#define AODV_RPL_DAG_MC_HOPCOUNT          3
#define AODV_RPL_DAG_MC_THROUGHPUT        4
#define AODV_RPL_DAG_MC_LATENCY           5
#define AODV_RPL_DAG_MC_LQL              6
#define AODV_RPL_DAG_MC_ETX               7
#define AODV_RPL_DAG_MC_LC                8

/* Common Header Flag bit indexes */
#define AODV_RPL_DAG_MC_FLAG_P            5
#define AODV_RPL_DAG_MC_FLAG_C            6
#define AODV_RPL_DAG_MC_FLAG_O            7
#define AODV_RPL_DAG_MC_FLAG_R            8

/* Aggregation modes */
#define AODV_RPL_DAG_MC_AGGR_ADDITIVE        0
#define AODV_RPL_DAG_MC_AGGR_MAXIMUM         1
#define AODV_RPL_DAG_MC_AGGR_MINIMUM         2
#define AODV_RPL_DAG_MC_AGGR_MULTIPLICATIVE  3

/* Energy metric sub-fields */
#define AODV_RPL_DAG_MC_ENERGY_INCLUDED      3
#define AODV_RPL_DAG_MC_ENERGY_TYPE          1
#define AODV_RPL_DAG_MC_ENERGY_ESTIMATION    0

/* Node energy types */
#define AODV_RPL_DAG_MC_ENERGY_TYPE_MAINS       0
#define AODV_RPL_DAG_MC_ENERGY_TYPE_BATTERY     1
#define AODV_RPL_DAG_MC_ENERGY_TYPE_SCAVENGING  2

/** Energy metric object. */
struct aodv_rpl_metric_object_energy {
  uint8_t flags;
  uint8_t energy_est;
};

/** Logical representation of a DAG Metric Container. */
struct aodv_rpl_metric_container {
  uint8_t type;
  uint8_t flags;
  uint8_t aggr;
  uint8_t prec;
  uint8_t length;
  union aodv_rpl_metric_object {
    struct aodv_rpl_metric_object_energy energy;
    uint16_t etx;
  } obj;
};
typedef struct aodv_rpl_metric_container aodv_rpl_metric_container_t;

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Forward declarations
 *  @{ */
struct aodv_rpl_instance;
struct aodv_rpl_dag;
/** @} */

/*---------------------------------------------------------------------------*/
/** @name Parent
 *  @{ */

#define AODV_RPL_PARENT_FLAG_UPDATED            0x1
#define AODV_RPL_PARENT_FLAG_LINK_METRIC_VALID  0x2

struct aodv_rpl_parent {
  struct aodv_rpl_dag *dag;
#if AODV_RPL_WITH_MC
  aodv_rpl_metric_container_t mc;
#endif
  aodv_rpl_rank_t rank;
  uint8_t dtsn;
  uint8_t flags;
};
typedef struct aodv_rpl_parent aodv_rpl_parent_t;

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Prefix Information
 *  @{ */

struct aodv_rpl_prefix {
  uip_ipaddr_t prefix;
  uint32_t lifetime;
  uint8_t length;
  uint8_t flags;
};
typedef struct aodv_rpl_prefix aodv_rpl_prefix_t;

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Directed Acyclic Graph (DAG)
 *  @{ */

struct aodv_rpl_dag {
  uip_ipaddr_t dag_id;
  aodv_rpl_rank_t min_rank;       /**< Minimum rank seen in this DAG. */
  uint8_t version;
  uint8_t grounded;
  uint8_t preference;
  uint8_t used;
  uint8_t joined;
  aodv_rpl_parent_t *preferred_parent;
  aodv_rpl_rank_t rank;
  struct aodv_rpl_instance *instance;
  aodv_rpl_prefix_t prefix_info;
  uint32_t lifetime;

  /* AODV-RPL P2P extensions */
  uint8_t s_bit;                  /**< Symmetric-route flag for RREQ-Instance. */
  uint8_t h_bit;                  /**< Hop-by-hop (1) vs source-route (0). */
};
typedef struct aodv_rpl_dag aodv_rpl_dag_t;

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Objective Function vtable
 *  @{ */

typedef struct aodv_rpl_instance aodv_rpl_instance_t;

struct aodv_rpl_of {
  void (*reset)(aodv_rpl_dag_t *);
#if AODV_RPL_WITH_DAO_ACK
  void (*dao_ack_callback)(aodv_rpl_parent_t *, int status);
#endif
  uint16_t (*parent_link_metric)(aodv_rpl_parent_t *);
  int (*parent_has_usable_link)(aodv_rpl_parent_t *);
  uint16_t (*parent_path_cost)(aodv_rpl_parent_t *);
  aodv_rpl_rank_t (*rank_via_parent)(aodv_rpl_parent_t *);
  int (*parent_is_acceptable)(aodv_rpl_parent_t *);
  aodv_rpl_parent_t *(*best_parent)(aodv_rpl_parent_t *, aodv_rpl_parent_t *);
  aodv_rpl_dag_t *(*best_dag)(aodv_rpl_dag_t *, aodv_rpl_dag_t *);
  void (*update_metric_container)(aodv_rpl_instance_t *);
  aodv_rpl_ocp_t ocp;
};
typedef struct aodv_rpl_of aodv_rpl_of_t;

/** @} */

/*---------------------------------------------------------------------------*/
/** @name RPL Instance
 *  @{ */

struct aodv_rpl_instance {
  /* DAG configuration */
  aodv_rpl_metric_container_t mc;
  aodv_rpl_of_t *of;
  aodv_rpl_dag_t *current_dag;
  aodv_rpl_dag_t dag_table[AODV_RPL_MAX_DAG_PER_INSTANCE];

  /* Default route */
  uip_ds6_defrt_t *def_route;

  /* Instance parameters */
  uint8_t instance_id;
  uint8_t used;
  uint8_t dtsn_out;
  uint8_t mop;

  /* Trickle DIO timer parameters */
  uint8_t dio_intdoubl;
  uint8_t dio_intmin;
  uint8_t dio_redundancy;
  uint8_t default_lifetime;
  uint8_t dio_intcurrent;
  uint8_t dio_send;
  uint8_t dio_counter;

  /* DAO tracking */
  uint8_t my_dao_seqno;
  uint8_t my_dao_transmissions;
  uint8_t has_downward_route;

  /* Rank limits */
  aodv_rpl_rank_t max_rankinc;
  aodv_rpl_rank_t min_hoprankinc;
  uint16_t lifetime_unit;

  /* AODV-RPL P2P extensions */
  uint8_t orig_seqno;            /**< Originator Sequence Number (RREQ). */
  uint8_t l_field;               /**< L-field value from RREQ/RREP. */
  uint8_t rank_limit;            /**< RankLimit from RREQ/RREP. */
  uint8_t is_rreq_instance;      /**< 1 if this is an RREQ-Instance. */
  uint8_t is_rrep_instance;      /**< 1 if this is an RREP-Instance. */
  uint8_t rrep_wait_pending;     /**< 1 while RREP_WAIT timer is active. */
  uint8_t paired_instance_id;    /**< RPLInstanceID of paired instance. */
  uint8_t delta;                 /**< Delta field for RPLInstanceID pairing. */
  uip_ipaddr_t rreq_target;     /**< TargNode address for Trickle RREQ-DIO. */
  uint16_t rreq_target_seqno;   /**< Expected seqno from TargNode. */
  uint8_t s_bit;                /**< S-flag from received RREQ (symmetric). */
  uip_ipaddr_t rrep_wait_from;  /**< Sender address for delayed RREP. */
  uint8_t last_rreq_seqno;     /**< Last RREQ orig seqno (dup detection). */
  uip_ipaddr_t addr_vector[10]; /**< Address vector buffer (H=0 mode). */
  uint8_t addr_vector_len;     /**< Current # of entries in addr_vector. */

#if AODV_RPL_CONF_STATS
  uint16_t dio_totint;
  uint16_t dio_totsend;
  uint16_t dio_totrecv;
#endif

  clock_time_t dio_next_delay;

#if AODV_RPL_WITH_PROBING
  struct ctimer probing_timer;
  aodv_rpl_parent_t *urgent_probing_target;
#endif

  struct ctimer dio_timer;
  struct ctimer dao_timer;
  struct ctimer dao_lifetime_timer;
  struct ctimer unicast_dio_timer;
  aodv_rpl_parent_t *unicast_dio_target;

  /* AODV-RPL specific timers */
  struct ctimer l_field_timer;   /**< L-field instance lifetime timer. */
  struct ctimer rrep_wait_timer; /**< RREP_WAIT_TIME timer (TargNode). */

#if AODV_RPL_WITH_DAO_ACK
  struct ctimer dao_retransmit_timer;
#endif
};

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Operating Modes
 *  @{ */

enum aodv_rpl_mode {
  AODV_RPL_MODE_MESH    = 0,  /**< Forward + reachable. */
  AODV_RPL_MODE_FEATHER = 1,  /**< Forward, not reachable. */
  AODV_RPL_MODE_LEAF    = 2,  /**< No forwarding, reachable. */
};

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Neighbor Parent Table
 *  @{ */

/** Declare the per-parent neighbor table. */
NBR_TABLE_DECLARE(aodv_rpl_parents);

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Public API Functions — User-Callable
 *
 *  Functions marked **User API** are intended to be called directly from
 *  application code.  Functions marked **Internal API** are called by other
 *  AODV-RPL modules and should not normally be called by applications.
 *  @{ */

/* ==== Core Initialization / Mode ==== */

/**
 * @brief Initialize the AODV-RPL subsystem.
 *
 * Must be called once at startup before any other AODV-RPL function.
 * Sets up the instance table, DAG module, periodic timers, ICMPv6
 * handlers, and joins the all-RPL-nodes multicast group (ff02::1a).
 *
 * @note **User API** — call from your main process / PROCESS_THREAD.
 * @note Calls: aodv_rpl_dag_init(), aodv_rpl_route_init(),
 *       aodv_rpl_timers_init(), aodv_rpl_icmp6_register_handlers()
 *
 * @see RFC 9854 Section 6
 */
void aodv_rpl_init(void);

/**
 * @brief Entry point from uIP for incoming RPL ICMPv6 messages.
 *
 * @note **Internal API** — registered via UIP_ICMP6_HANDLER; called by
 *       the uIP stack, not by applications.
 */
void uip_aodv_rpl_input(void);

/**
 * @brief Get the current AODV-RPL operating mode.
 * @return Current mode (MESH / FEATHER / LEAF).
 *
 * @note **User API** — safe to call at any time.
 */
enum aodv_rpl_mode aodv_rpl_get_mode(void);

/**
 * @brief Set the AODV-RPL operating mode.
 * @param mode New mode to set.
 * @return Previous mode before the change.
 *
 * @note **User API** — call to switch between mesh/leaf/feather modes.
 */
enum aodv_rpl_mode aodv_rpl_set_mode(enum aodv_rpl_mode mode);

/**
 * @brief Check if a downward route from the root exists.
 * @return 1 if the default instance has a downward route, 0 otherwise.
 *
 * @note **User API** — call before sending data to non-root nodes.
 */
int aodv_rpl_has_downward_route(void);

/* ==== Instance / DAG Management ==== */

/**
 * @brief Look up an AODV-RPL instance by its RPLInstanceID.
 * @param instance_id  The RPLInstanceID to search for.
 * @return Pointer to the matching instance, or NULL if not found.
 *
 * @note **User API** — safe to call at any time.
 * @see RFC 9854 §6.3.3 — RPLInstanceID pairing.
 */
aodv_rpl_instance_t *aodv_rpl_get_instance(uint8_t instance_id);

/**
 * @brief Allocate a new AODV-RPL instance from the instance table.
 * @param instance_id  RPLInstanceID for the new instance.
 * @return Pointer to the allocated instance, or NULL if table is full.
 *
 * @note **Internal API** — called by aodv_rpl_discover_route() and
 *       aodv_rpl_join_instance().
 * @see RFC 9854 §6.1 — OrigNode creates an RREQ-Instance.
 */
aodv_rpl_instance_t *aodv_rpl_alloc_instance(uint8_t instance_id);

/**
 * @brief Free an AODV-RPL instance and all associated DAGs/routes.
 * @param instance  Instance to free.
 *
 * @note **Internal API** — called by handle_l_field_timer(),
 *       aodv_rpl_purge_dags().
 */
void aodv_rpl_free_instance(aodv_rpl_instance_t *instance);

/**
 * @brief Return any active (joined) DAG from the instance table.
 * @return Pointer to the first joined DAG, or NULL.
 *
 * @note **User API** — call to obtain a DAG for rank queries,
 *       parent access, or route decisions in application code.
 */
aodv_rpl_dag_t *aodv_rpl_get_any_dag(void);

/**
 * @brief Look up a DAG whose prefix matches an address.
 * @param addr  Address to look up.
 * @return Matching DAG, or NULL.
 *
 * @note **Internal API** — used by forwarding logic.
 */
aodv_rpl_dag_t *aodv_rpl_get_dag(const uip_ipaddr_t *addr);

/**
 * @brief Allocate a DAG within an instance.
 * @param instance  Owning instance.
 * @param dag_id    DODAGID (128-bit IPv6 address).
 * @return Pointer to the new DAG, or NULL if table is full.
 *
 * @note **Internal API** — called by aodv_rpl_join_instance(),
 *       aodv_rpl_join_dag(), aodv_rpl_set_root().
 */
aodv_rpl_dag_t *aodv_rpl_alloc_dag(aodv_rpl_instance_t *instance,
                                    const uip_ipaddr_t *dag_id);

/**
 * @brief Free a DAG, removing associated routes and parent references.
 * @param dag  DAG to free.
 *
 * @note **Internal API** — called by aodv_rpl_free_instance(),
 *       aodv_rpl_purge_dags().
 */
void aodv_rpl_free_dag(aodv_rpl_dag_t *dag);

/**
 * @brief Create a root DODAG.
 * @param instance_id  RPLInstanceID for the new DODAG.
 * @param dag_id       DODAGID (typically this node's global address).
 * @return The new DAG, or NULL on failure.
 *
 * @note **User API** — call on the DAG root / sink node during startup.
 * @note Calls: aodv_rpl_alloc_instance(), aodv_rpl_alloc_dag(),
 *       aodv_rpl_reset_dio_timer().
 */
aodv_rpl_dag_t *aodv_rpl_set_root(uint8_t instance_id,
                                   uip_ipaddr_t *dag_id);

/**
 * @brief Set a prefix on a DAG.
 * @param dag     Target DAG.
 * @param prefix  IPv6 prefix address.
 * @param len     Prefix length in bits.
 * @return 1 on success, 0 on failure.
 *
 * @note **User API** — call after aodv_rpl_set_root() to configure
 *       the DAG's advertised prefix.
 */
int aodv_rpl_set_prefix(aodv_rpl_dag_t *dag, uip_ipaddr_t *prefix,
                         unsigned len);

/**
 * @brief Trigger a global repair from the root.
 * @param instance_id  RPLInstanceID of the instance to repair.
 * @return 1 on success, 0 on failure.
 *
 * @note **User API** — call from the DAG root to increment the
 *       version and force all nodes to re-join.
 */
int aodv_rpl_repair_root(uint8_t instance_id);

/**
 * @brief Set the default route for an instance (towards the root).
 * @param instance  Target instance.
 * @param from      Next-hop address towards the root.
 * @return 1 on success, 0 on failure.
 *
 * @note **Internal API** — called by DIO processing when a
 *       preferred parent is selected.
 */
int aodv_rpl_set_default_route(aodv_rpl_instance_t *instance,
                                uip_ipaddr_t *from);

/* ==== Parent Management ==== */

/**
 * @brief Get link statistics for a parent.
 * @param p  The parent.
 * @return Pointer to the link_stats, or NULL if unavailable.
 *
 * @note **User API / Internal API** — called by application code
 *       for diagnostics, and internally by OF implementations
 *       (aodv-rpl-mrhof.c, aodv-rpl-of0.c).
 */
const struct link_stats *aodv_rpl_get_parent_link_stats(aodv_rpl_parent_t *p);

/**
 * @brief Check if a parent's link probe is fresh.
 * @note **Internal API** — called by OF implementations.
 */
int aodv_rpl_parent_is_fresh(aodv_rpl_parent_t *p);

/**
 * @brief Check if a parent is reachable (has recent ETX data).
 * @note **Internal API** — called by aodv_rpl_select_preferred_parent().
 */
int aodv_rpl_parent_is_reachable(aodv_rpl_parent_t *p);

/**
 * @brief Get a parent's link metric (ETX).
 * @return ETX value, or 0xFFFF if no data.
 *
 * @note **User API** — safe to call for monitoring.
 */
uint16_t aodv_rpl_get_parent_link_metric(aodv_rpl_parent_t *p);

/**
 * @brief Compute our rank if we were to select this parent.
 * @return Computed rank, or AODV_RPL_INFINITE_RANK.
 *
 * @note **Internal API** — delegates to the OF's rank_via_parent().
 */
aodv_rpl_rank_t aodv_rpl_rank_via_parent(aodv_rpl_parent_t *p);

/**
 * @brief Get a parent's link-layer address.
 * @note **User API** — call from application / example code to log or
 *       identify the preferred parent.
 * @note Called by: example apps, aodv_rpl_get_parent_ipaddr().
 */
const linkaddr_t *aodv_rpl_get_parent_lladdr(aodv_rpl_parent_t *p);

/**
 * @brief Get a parent's IPv6 address.
 * @note **User API** — call from application code to identify parent.
 */
uip_ipaddr_t *aodv_rpl_get_parent_ipaddr(aodv_rpl_parent_t *nbr);

/**
 * @brief Look up a parent by link-layer address.
 * @note **Internal API** — called by neighbor callbacks.
 */
aodv_rpl_parent_t *aodv_rpl_get_parent(uip_lladdr_t *addr);

/**
 * @brief Get a parent's rank given its link-layer address.
 * @note **User API** — safe to call for monitoring.
 */
aodv_rpl_rank_t aodv_rpl_get_parent_rank(uip_lladdr_t *addr);

/**
 * @brief Get the uip_ds6_nbr entry for a parent.
 * @note **Internal API** — called by aodv_rpl_add_parent().
 */
uip_ds6_nbr_t *aodv_rpl_get_nbr(aodv_rpl_parent_t *parent);

/**
 * @brief Print all known parents to the debug console.
 * @note **User API** — call for debugging. Safe at any time.
 */
void aodv_rpl_print_neighbor_list(void);

/* ==== DAG Subsystem Init ==== */

/**
 * @brief Initialize the DAG subsystem (instance table, parent table).
 *
 * @note **Internal API** — called once by aodv_rpl_init().
 */
void aodv_rpl_dag_init(void);

/* ==== P2P Route Discovery (RFC 9854) ==== */

/**
 * @brief Initiate P2P route discovery to a target node.
 *
 * Allocates a new RREQ-Instance, starts Trickle DIO with RREQ option,
 * and sets the L-field lifetime timer.  The discovered route (if any)
 * is installed in the P2P route table when the RREP arrives.
 *
 * @param target  Destination IPv6 address (TargNode).
 * @return 0 on success, negative on failure.
 *
 * @note **User API** — this is the primary route discovery entry point
 *       for applications.
 * @note Calls: aodv_rpl_alloc_instance(), aodv_rpl_rreq_dio_output(),
 *       aodv_rpl_start_l_field_timer(), aodv_rpl_reset_dio_timer().
 * @see RFC 9854 §6.1 — OrigNode initiates route discovery.
 */
int aodv_rpl_discover_route(const uip_ipaddr_t *target);

/**
 * @brief Check whether a route to a destination is needed.
 * @param dest  Destination IPv6 address.
 * @return 1 if no valid P2P or DAG route exists and discovery is needed.
 *
 * @note **User API** — call before aodv_rpl_discover_route() to avoid
 *       redundant discoveries.
 */
int aodv_rpl_needs_route_discovery(const uip_ipaddr_t *dest);

/**
 * @brief Check if the current packet should be forwarded.
 * @return 1 if operating mode allows forwarding, 0 if leaf mode.
 *
 * @note **Internal API** — called by the extension header processing
 *       in aodv-rpl-ext-header.c and the forwarding engine.
 */
int aodv_rpl_should_forward(const uip_ipaddr_t *dest);

/* ==== Neighbor Callbacks ==== */

/**
 * @brief IPv6 neighbor cache removal callback.
 *
 * Called by uip-ds6-nbr when a neighbor is removed.  Removes the
 * corresponding parent from all DAGs.
 *
 * @note **Internal API** — registered as callback; not called directly.
 */
void aodv_rpl_ipv6_neighbor_callback(uip_ds6_nbr_t *nbr);

/** @} */

/*---------------------------------------------------------------------------*/
/** @name Global Variables (defined in aodv-rpl-dag.c)
 *  @{ */

extern aodv_rpl_instance_t aodv_rpl_instance_table[AODV_RPL_MAX_INSTANCES];
extern aodv_rpl_instance_t *aodv_rpl_default_instance;

/** @} */

#endif /* AODV_RPL_H */
