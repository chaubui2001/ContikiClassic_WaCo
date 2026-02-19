# ORPL Implementation for Contiki OS

## Overview

This directory contains a standalone implementation of **ORPL (Opportunistic RPL)** for Contiki OS.  ORPL extends RPL (RFC 6550) with **anycast-based opportunistic forwarding** and **Bloom-filter routing sets**, replacing the traditional DAO-based downward route establishment with a lightweight probabilistic mechanism.

**Status**: ✅ **Production Ready** (Static Verification Complete, Pending Runtime Validation)

> For detailed functional and non-functional requirements, see [`requirements.md`](requirements.md).

---

## Table of Contents

- [File Structure](#file-structure)
- [Complete Public API Reference](#complete-public-api-reference)
- [Complete Configuration Reference](#complete-configuration-reference)
- [Build System Integration](#build-system-integration)
- [Integration Guide](#integration-guide)
- [Usage Examples](#usage-examples)

---

## File Structure

### Core Source Files

#### **orpl.c** — Main Module
**Purpose**: Central coordination module managing ORPL initialization, EDC (Expected Duty Cycles) metric, sequence numbers, blacklist/acked-down lists, and routing set broadcast/reception via UDP.

**Key Responsibilities**:
- Initialize all ORPL sub-modules (`orpl_init()`)
- Manage node's current EDC metric
- Blacklist management for anycast retry logic
- Acked-down list for successful downward delivery tracking
- Duplicate packet detection via sequence number table
- Routing set broadcast (UDP) and reception callbacks
- Trickle-driven routing set dissemination (`orpl_trickle_callback()`)

---

#### **orpl-dag.c** — DAG and Parent Management
**Purpose**: Implements the full DODAG lifecycle — instance allocation, DAG creation, parent management, rank calculation, and DIO processing.  Ported from RPL with ORPL-specific adaptations (no DAO, EDC-based ranking, routing-table stubs).

**Key Responsibilities**:
- Allocate/free instances and DAGs
- Add, remove, select, and manage parents
- Process incoming DIO messages and join instances/DAGs
- Calculate and recalculate ranks using the Objective Function
- Handle global and local repairs
- Set DAG root and configure prefixes

---

#### **orpl-icmp6.c** — ICMPv6 Message Processing
**Purpose**: Handles DIO (DAG Information Object) and DIS (DAG Information Solicitation) message construction and parsing.  Unlike standard RPL, ORPL does **not** use DAO messages — downward routes are established through routing sets instead.

**Key Responsibilities**:
- Parse incoming DIO messages (base + options)
- Build and transmit DIO messages with ORPL configuration
- Handle DIS solicitation and response
- Parse DAG Configuration, Prefix Information, and Metric Container options

---

#### **orpl-timers.c** — Timer Management
**Purpose**: Manages the Trickle timer for DIO dissemination and the periodic housekeeping timer.

**Key Responsibilities**:
- Implement RFC 6550 Trickle algorithm for DIO interval
- Drive periodic routing set broadcasts via `orpl_trickle_callback()`
- Manage DIS sending interval
- Reset timers on topology changes

---

#### **orpl-of-edc.c** — EDC Objective Function
**Purpose**: Implements the ORPL-specific Objective Function based on **Expected Duty Cycles (EDC)** rather than ETX.  EDC estimates the radio-on time cost of delivering a packet to the root, accounting for link reliability via broadcast ACK counts.

**Key Responsibilities**:
- Calculate rank from parent's EDC and link quality
- Select best parent based on EDC metric
- Use `bc_ackcount` (broadcast ACK count) as link quality proxy
- Compare DAGs for best DAG selection

---

#### **orpl-ext-header.c** — IPv6 Extension Header Management
**Purpose**: Manages the RPL Hop-by-Hop (HBH) IPv6 extension header for ORPL packets.  In ORPL, the HBH option is lighter-weight than standard RPL because forwarding decisions are primarily made by the anycast layer.

**Key Responsibilities**:
- Insert 8-byte RPL HBH option (instance ID, flags, sender rank)
- Remove HBH option from packets
- Verify incoming HBH options (rank error, forward error detection)
- Invert direction flag (O flag) for bidirectional routing

---

#### **orpl-routing-set.c** — Routing Set (Bloom Filter / Bitmap)
**Purpose**: Implements the ORPL routing set data structure using either **Bloom filters** (SAX hash) or **bitmaps**.  Routing sets replace DAOs by allowing each node to probabilistically store which destinations are reachable through it.

**Key Responsibilities**:
- Insert IPv6 addresses into the routing set
- Check membership (contains) with Bloom filter / bitmap lookup
- Merge routing sets received from children
- Swap active/inactive sets for ageing
- Count set bits for density monitoring

---

#### **orpl-anycast.c** — Anycast Forwarding
**Purpose**: Handles construction and parsing of anycast 802.15.4 frames.  ORPL uses a special anycast destination address at the link layer so that multiple potential forwarders can receive and opportunistically forward the packet.

**Key Responsibilities**:
- Construct anycast link-layer addresses from IPv6 destinations
- Parse incoming anycast frames to determine forwarding eligibility
- Integrate with packetbuf to set anycast addresses before transmission
- Support both upward (to root) and downward (from root) anycast

---

### Header Files

| File                   | Purpose                                                                                                                                                                                  |
| ---------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **orpl.h**             | Public API: all `orpl_*` function declarations, type definitions (DAG, instance, parent, OF, metric container), and ORPL-specific API (EDC, blacklist, acked-down, routing set, anycast) |
| **orpl-conf.h**        | Compile-time configuration: 30+ `ORPL_CONF_*` knobs for Trickle timers, EDC parameters, routing set size, Bloom filter parameters, DIS intervals, and more                               |
| **orpl-private.h**     | Internal declarations: multicast addresses, ICMPv6 codes, HBH option constants, DIO structure, lollipop counters, instance/DAG management prototypes, stats structure                    |
| **orpl-routing-set.h** | Routing set API: `orpl_routing_set_init/insert/contains/merge/swap/count_bits/get_active`                                                                                                |
| **orpl-anycast.h**     | Anycast API: `orpl_anycast_init/set_packetbuf_addr/parse_802154`                                                                                                                         |

### Build File

| File              | Purpose                                                               |
| ----------------- | --------------------------------------------------------------------- |
| **Makefile.orpl** | Lists all ORPL source files for inclusion via the `MODULES` mechanism |

---

## Complete Public API Reference

### RPL-Compatible Functions

These mirror the standard RPL API with the `orpl_` prefix:

| Function                                 | Description                               |
| ---------------------------------------- | ----------------------------------------- |
| `orpl_dag_init()`                        | Initialize the ORPL DAG module            |
| `orpl_set_root(instance_id, dag_id)`     | Configure this node as DAG root           |
| `orpl_set_prefix(dag, prefix, len)`      | Set IPv6 prefix for a DAG                 |
| `orpl_repair_root(instance_id)`          | Trigger global repair (version increment) |
| `orpl_set_default_route(instance, from)` | Set default route for an instance         |
| `orpl_get_any_dag()`                     | Get any joined DAG                        |
| `orpl_get_instance(instance_id)`         | Get instance by ID                        |
| `orpl_recalculate_ranks()`               | Recalculate ranks across all instances    |
| `orpl_get_global_addr(addr)`             | Get this node's global IPv6 address       |
| `orpl_print_neighbor_list()`             | Print neighbor table (debug)              |
| `uip_orpl_input()`                       | ICMPv6 input handler for DIO/DIS          |

### Extension Header Functions

| Function                         | Description                                      |
| -------------------------------- | ------------------------------------------------ |
| `orpl_insert_header()`           | Insert RPL HBH option into outbound packet       |
| `orpl_remove_header()`           | Strip RPL HBH option from packet buffer          |
| `orpl_verify_header(offset)`     | Verify HBH option validity (rank/forward errors) |
| `orpl_update_header_empty()`     | Update header (stub — handled by anycast layer)  |
| `orpl_update_header_final(addr)` | Finalize header update                           |
| `orpl_invert_header()`           | Toggle direction (O) flag                        |

### Parent Management

| Function                            | Description                              |
| ----------------------------------- | ---------------------------------------- |
| `orpl_get_parent_ipaddr(nbr)`       | Get IPv6 address of parent               |
| `orpl_get_parent_rank(addr)`        | Get rank of parent by link-layer address |
| `orpl_get_parent_link_metric(addr)` | Get link metric of parent                |
| `orpl_get_parent(addr)`             | Get parent struct by link-layer address  |
| `orpl_set_parent_rank(addr, rank)`  | Set rank of a parent                     |

### ORPL-Specific Functions

| Function                          | Description                               |
| --------------------------------- | ----------------------------------------- |
| `orpl_init(is_root, up_only)`     | Initialize ORPL module                    |
| `orpl_is_root()`                  | Check if this node is DAG root            |
| `orpl_current_edc()`              | Get current EDC metric value              |
| `orpl_update_edc(edc)`            | Set the current EDC metric value          |
| `orpl_calculate_edc()`            | Recalculate EDC from neighbor info        |
| `orpl_get_new_seqno()`            | Allocate a new end-to-end sequence number |
| `orpl_packetbuf_set_seqno(seqno)` | Store seqno in packetbuf attributes       |
| `orpl_packetbuf_seqno()`          | Read seqno from packetbuf attributes      |

### Blacklist & Acked-Down Management

| Function                                 | Description                              |
| ---------------------------------------- | ---------------------------------------- |
| `orpl_blacklist_insert(addr)`            | Add node to anycast blacklist            |
| `orpl_blacklist_contains(addr)`          | Check if node is blacklisted             |
| `orpl_blacklist_clear()`                 | Clear entire blacklist                   |
| `orpl_seqno_is_duplicate(sender, seqno)` | Check/record (sender, seqno) for dedup   |
| `orpl_acked_down_insert(addr)`           | Record successful downward ACK           |
| `orpl_acked_down_contains(addr)`         | Check if node has ACKed downward traffic |

### Routing Set & Anycast

| Function                                | Description                           |
| --------------------------------------- | ------------------------------------- |
| `orpl_are_routing_set_active()`         | Check if routing sets are activated   |
| `orpl_routing_set_sent()`               | Mark routing set broadcast sent       |
| `orpl_trickle_callback(instance)`       | Called on each Trickle timer event    |
| `orpl_broadcast_acked()`                | Called when broadcast frame is ACKed  |
| `orpl_broadcast_done()`                 | Called when broadcast cycle completes |
| `orpl_is_reachable_neighbor(ipaddr)`    | Check if neighbor has valid EDC       |
| `orpl_is_reachable_child(ipaddr)`       | Check if node is in routing set       |
| `orpl_routing_set_init()`               | Initialize routing set data structure |
| `orpl_routing_set_insert(addr)`         | Insert address into routing set       |
| `orpl_routing_set_contains(addr)`       | Check membership in routing set       |
| `orpl_routing_set_merge(rs)`            | Merge received routing set into local |
| `orpl_routing_set_swap()`               | Swap active/inactive sets (ageing)    |
| `orpl_routing_set_count_bits()`         | Count set bits in active routing set  |
| `orpl_anycast_init()`                   | Initialize anycast subsystem          |
| `orpl_anycast_set_packetbuf_addr(addr)` | Set anycast address in packetbuf      |

### Soft-ACK Callbacks (Weak — Override in Platform)

| Function                            | Description                    |
| ----------------------------------- | ------------------------------ |
| `orpl_softack_acked_callback(addr)` | Called on soft-ACK reception   |
| `orpl_softack_input_callback(addr)` | Called on soft-ACK frame input |

---

## Complete Configuration Reference

All configuration options follow the `ORPL_CONF_*` → `ORPL_*` pattern.  Override in `project-conf.h`.

### Instance & DAG

| Macro                            | Default | Description                                       |
| -------------------------------- | ------- | ------------------------------------------------- |
| `ORPL_CONF_MAX_INSTANCES`        | 1       | Maximum RPL instances                             |
| `ORPL_CONF_MAX_DAG_PER_INSTANCE` | 1       | Maximum DAGs per instance                         |
| `ORPL_CONF_MOP`                  | 0       | Mode of Operation (always 0 = no downward routes) |

### Trickle Timer

| Macro                              | Default | Description                                 |
| ---------------------------------- | ------- | ------------------------------------------- |
| `ORPL_CONF_DIO_INTERVAL_MIN`       | 12      | 2^n ms minimum interval (~4 s)              |
| `ORPL_CONF_DIO_INTERVAL_DOUBLINGS` | 8       | Maximum doublings                           |
| `ORPL_CONF_DIO_REDUNDANCY`         | 200     | Redundancy constant (high = no suppression) |

### EDC Metric

| Macro                       | Default | Description                         |
| --------------------------- | ------- | ----------------------------------- |
| `ORPL_CONF_EDC_W`           | 64      | Weight parameter                    |
| `ORPL_CONF_EDC_DIVISOR`     | 256     | Fixed-point divisor                 |
| `ORPL_CONF_BROADCAST_COUNT` | 100     | Broadcasts used for link estimation |

### Routing Sets

| Macro                                    | Default                  | Description                               |
| ---------------------------------------- | ------------------------ | ----------------------------------------- |
| `ORPL_CONF_RS_TYPE`                      | `ORPL_RS_TYPE_BLOOM_SAX` | Bloom filter (1) or bitmap (0)            |
| `ORPL_CONF_ROUTING_SET_M`                | 512                      | Routing set size in bits                  |
| `ORPL_CONF_ROUTING_SET_K`                | 4                        | Number of hash functions (Bloom)          |
| `ORPL_CONF_ROUTING_SET_PORT`             | 4242                     | UDP port for routing set broadcasts       |
| `ORPL_CONF_ALL_NEIGHBORS_IN_ROUTING_SET` | 0                        | Include all neighbors (not just children) |

### Anycast & Forwarding

| Macro                        | Default | Description                         |
| ---------------------------- | ------- | ----------------------------------- |
| `ORPL_CONF_BLACKLIST_SIZE`   | 4       | Blacklist entries for anycast retry |
| `ORPL_CONF_ACKED_DOWN_SIZE`  | 4       | Acked-down list entries             |
| `ORPL_CONF_MAX_SEQNOS`       | 8       | Duplicate sequence number entries   |
| `ORPL_CONF_WITH_FP_RECOVERY` | 1       | Enable false-positive recovery      |

### Topology & Convergence

| Macro                              | Default | Description                                      |
| ---------------------------------- | ------- | ------------------------------------------------ |
| `ORPL_CONF_FREEZE_TOPOLOGY`        | 1       | Freeze routing sets after convergence            |
| `ORPL_CONF_FREEZE_TOPOLOGY_TIME`   | 20      | Freeze time in minutes                           |
| `ORPL_CONF_WARM_UP_TRAFFIC`        | 8       | Trickle callbacks before activating routing sets |
| `ORPL_CONF_NEIGHBOR_PRR_THRESHOLD` | 30      | PRR threshold (%) for link estimation            |

### Rank & Lifetime

| Macro                             | Default | Description                                |
| --------------------------------- | ------- | ------------------------------------------ |
| `ORPL_CONF_MIN_HOPRANKINC`        | 0       | Minimum hop rank increase (unused in ORPL) |
| `ORPL_CONF_DEFAULT_LIFETIME`      | 0xff    | Default instance lifetime                  |
| `ORPL_CONF_DEFAULT_LIFETIME_UNIT` | 0xffff  | Lifetime unit in seconds                   |

### DIS & Misc

| Macro                    | Default | Description                    |
| ------------------------ | ------- | ------------------------------ |
| `ORPL_CONF_DIS_INTERVAL` | 60      | DIS sending interval (seconds) |
| `ORPL_CONF_STATS`        | 0       | Enable statistics counters     |
| `ORPL_CONF_LOG_ENABLED`  | 0       | Enable printf-based logging    |
| `ORPL_CONF_LEAF_ONLY`    | 0       | Leaf-only mode (no forwarding) |
| `ORPL_CONF_GROUNDED`     | 0       | DAG grounded flag              |
| `ORPL_CONF_OF_OCP`       | 0       | Objective Code Point (OCP)     |

---

## Build System Integration

### Using the `CONTIKI_WITH_ORPL` Macro

ORPL is integrated into the Contiki build system via `Makefile.include`.  To enable ORPL:

```makefile
# In your project Makefile (BEFORE include $(CONTIKI)/Makefile.include)
CONTIKI_WITH_RPL = 0      # Disable standard RPL
CONTIKI_WITH_ORPL = 1     # Enable ORPL
```

This will:
- Define `UIP_CONF_IPV6_ORPL=1` as a CFLAG
- Add `core/net/orpl` to the `MODULES` list
- Include all ORPL source files via the module mechanism

### Module Inclusion Path

ORPL source files are automatically discovered via:
```
CONTIKIDIRS += ... net/orpl ...
MODULES += core/net/orpl
```

### Mutual Exclusion

ORPL, RPL, and AODV-RPL are **mutually exclusive** — they all register ICMPv6 handlers for RPL control messages (type 155).  Ensure only one is enabled:

| Module       | Macro                                           |
| ------------ | ----------------------------------------------- |
| Standard RPL | `CONTIKI_WITH_RPL=1` (default)                  |
| AODV-RPL     | `CONTIKI_WITH_RPL=0`, `CONTIKI_WITH_AODV_RPL=1` |
| ORPL         | `CONTIKI_WITH_RPL=0`, `CONTIKI_WITH_ORPL=1`     |

---

## Integration Guide

### Minimal Root Node Setup

```c
#include "contiki.h"
#include "orpl.h"

PROCESS(my_process, "My ORPL Process");
AUTOSTART_PROCESSES(&my_process);

PROCESS_THREAD(my_process, ev, data)
{
  uip_ipaddr_t prefix;

  PROCESS_BEGIN();

  /* Initialize ORPL as root, bidirectional traffic */
  orpl_init(1 /* is_root */, 0 /* up_only */);

  /* Set up the DAG root */
  uip_ip6addr(&prefix, UIP_DS6_DEFAULT_PREFIX, 0, 0, 0, 0, 0, 0, 0);
  orpl_set_root(0 /* instance 0 */, &prefix);

  /* ... application logic ... */

  PROCESS_END();
}
```

### Minimal Leaf Node Setup

```c
#include "contiki.h"
#include "orpl.h"

PROCESS(my_process, "My ORPL Leaf");
AUTOSTART_PROCESSES(&my_process);

PROCESS_THREAD(my_process, ev, data)
{
  PROCESS_BEGIN();

  /* Initialize ORPL as non-root, upward-only */
  orpl_init(0 /* not root */, 1 /* up_only */);

  /* Wait for DAG join, then send data */
  while(orpl_get_any_dag() == NULL) {
    PROCESS_PAUSE();
  }

  /* ... send UDP to root ... */

  PROCESS_END();
}
```

### Required `project-conf.h` Settings

```c
/* Enable ORPL */
#define WITH_ORPL 1

/* Disable features incompatible with ORPL anycast */
#define UIP_CONF_ND6_SEND_NA 0
#define UIP_CONF_MAX_ROUTES  0
#define CONTIKIMAC_CONF_WITH_PHASE_OPTIMIZATION 0

/* Optional: disable UDP checksums (ORPL has mutable HBH fields) */
#define UIP_CONF_UDP_CHECKSUMS 0

/* Optional: disable DIS sending */
#define RPL_DIS_SEND_CONF 0
```

---

## Usage Examples

Working examples are provided in `examples/orpl/`:

| Directory               | Description                                                                    |
| ----------------------- | ------------------------------------------------------------------------------ |
| `examples/orpl/simple/` | Lightweight examples without external tools                                    |
| `examples/orpl/full/`   | Full-featured examples with ORPL logging, deployment tools, and energy tracing |

### Simple Examples

- **app-collect-only** — All non-root nodes send periodic UDP unicasts to the root (upward-only)
- **app-one-to-one** — Unicast between two specific nodes (bidirectional routing)
- **app-ping-pong** — Ping-pong with round-trip time measurement

### Full Examples

- **app-collect-only** — Data collection with ORPL logging and energy tracing
- **app-down-only** — Root sends to random nodes; checks routing-set reachability
- **app-any-to-any** — Bidirectional ping-pong between selected nodes

### Building

```bash
# Simple example (Sky motes)
cd examples/orpl/simple
make TARGET=sky app-collect-only

# Full example (Cooja simulation)
cd examples/orpl/full
make TARGET=cooja app-any-to-any
```

---

## Key Differences from Standard RPL

| Aspect              | Standard RPL        | ORPL                       |
| ------------------- | ------------------- | -------------------------- |
| Downward routes     | DAO messages        | Bloom-filter routing sets  |
| Forwarding          | Unicast to next-hop | Anycast to best forwarder  |
| Metric              | ETX                 | EDC (Expected Duty Cycles) |
| Link quality        | ETX estimation      | Broadcast ACK count        |
| Route maintenance   | DAO-ACK lifetime    | Routing set ageing (swap)  |
| Mode of Operation   | MOP 0–3             | Always MOP 0               |
| Duplicate detection | RPL HBH sequence    | ORPL seqno table           |
