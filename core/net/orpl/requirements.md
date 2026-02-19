# ORPL Requirements Specification

## 1. Introduction

This document defines the functional and non-functional requirements for the ORPL (Opportunistic RPL) module in `core/net/orpl/`.  Requirements are derived from:

- **RFC 6550** (RPL base protocol) for DODAG construction, Trickle timers, and DIO/DIS handling
- **ORPL research papers** (SenSys 2013, SenSys 2014) for opportunistic forwarding, EDC metric, and routing sets

### Compliance Key

| Status | Meaning                                |
| ------ | -------------------------------------- |
| ✅      | Implemented and verified               |
| ⚠️      | Partially implemented or stubbed       |
| ❌      | Not applicable / intentionally omitted |

---

## 2. Functional Requirements — RPL Base (RFC 6550)

### 2.1 DODAG Construction

| ID        | Requirement                                                   | Status | Notes                                                      |
| --------- | ------------------------------------------------------------- | ------ | ---------------------------------------------------------- |
| FR-RPL-01 | The module shall maintain at least one RPL instance           | ✅      | `orpl_instance_table[]`, max `ORPL_MAX_INSTANCES`          |
| FR-RPL-02 | Each instance shall support at least one DAG                  | ✅      | `dag_table[]` in instance, max `ORPL_MAX_DAG_PER_INSTANCE` |
| FR-RPL-03 | A node shall be able to act as DAG root                       | ✅      | `orpl_set_root()` in `orpl-dag.c`                          |
| FR-RPL-04 | Non-root nodes shall join a DAG upon receiving valid DIOs     | ✅      | `orpl_join_instance()` / `orpl_join_dag()` in `orpl-dag.c` |
| FR-RPL-05 | Each DAG shall have a unique DODAGID                          | ✅      | `dag_id` field in `orpl_dag_t`                             |
| FR-RPL-06 | DAG version number shall be tracked and support global repair | ✅      | `version` field, `global_repair()` in `orpl-dag.c`         |
| FR-RPL-07 | The module shall support configurable Mode of Operation (MOP) | ✅      | `ORPL_MOP_DEFAULT`, always MOP 0 for ORPL                  |
| FR-RPL-08 | The module shall support DAG prefix configuration             | ✅      | `orpl_set_prefix()`, `orpl_prefix_t`                       |

### 2.2 DIO Messages

| ID        | Requirement                                                      | Status | Notes                                    |
| --------- | ---------------------------------------------------------------- | ------ | ---------------------------------------- |
| FR-RPL-09 | The module shall transmit DIO messages                           | ✅      | `orpl_dio_output()` in `orpl-icmp6.c`    |
| FR-RPL-10 | DIO shall include: instance ID, version, rank, DODAGID, MOP, Prf | ✅      | Full DIO base parsing in `dio_input()`   |
| FR-RPL-11 | DIO shall support DAG Configuration option                       | ✅      | Option type 4 parsed and built           |
| FR-RPL-12 | DIO shall support Prefix Information option                      | ✅      | Option type 8 parsed and built           |
| FR-RPL-13 | DIO shall support Metric Container option                        | ✅      | Option type 2, `orpl_metric_container_t` |

### 2.3 DIS Messages

| ID        | Requirement                                 | Status | Notes                                 |
| --------- | ------------------------------------------- | ------ | ------------------------------------- |
| FR-RPL-14 | The module shall transmit DIS solicitations | ✅      | `orpl_dis_output()` in `orpl-icmp6.c` |
| FR-RPL-15 | Receipt of DIS shall trigger a DIO response | ✅      | `dis_input()` resets DIO timer        |
| FR-RPL-16 | DIS sending interval shall be configurable  | ✅      | `ORPL_CONF_DIS_INTERVAL`              |

### 2.4 DAO Messages

| ID        | Requirement             | Status | Notes                                                  |
| --------- | ----------------------- | ------ | ------------------------------------------------------ |
| FR-RPL-17 | DAO message support     | ❌      | Intentionally omitted — ORPL uses routing sets instead |
| FR-RPL-18 | DAO-ACK message support | ❌      | Not applicable                                         |

### 2.5 Trickle Timer (RFC 6206)

| ID        | Requirement                                  | Status | Notes                                    |
| --------- | -------------------------------------------- | ------ | ---------------------------------------- |
| FR-RPL-19 | DIO interval shall follow Trickle algorithm  | ✅      | Implemented in `orpl-timers.c`           |
| FR-RPL-20 | Configurable Imin (2^n ms)                   | ✅      | `ORPL_CONF_DIO_INTERVAL_MIN`             |
| FR-RPL-21 | Configurable Imax (doublings)                | ✅      | `ORPL_CONF_DIO_INTERVAL_DOUBLINGS`       |
| FR-RPL-22 | Configurable redundancy constant k           | ✅      | `ORPL_CONF_DIO_REDUNDANCY` (default 200) |
| FR-RPL-23 | Timer shall reset on inconsistency detection | ✅      | `orpl_reset_dio_timer()`                 |

### 2.6 Rank Calculation

| ID        | Requirement                                                   | Status | Notes                                                   |
| --------- | ------------------------------------------------------------- | ------ | ------------------------------------------------------- |
| FR-RPL-24 | Each node shall compute a rank based on an Objective Function | ✅      | `orpl_of_t` interface, `calculate_rank()`               |
| FR-RPL-25 | Rank shall increase strictly from root toward leaves          | ✅      | Enforced in `orpl_select_parent()`                      |
| FR-RPL-26 | Rank errors shall be detectable                               | ✅      | `ORPL_HDR_OPT_RANK_ERR` in HBH option                   |
| FR-RPL-27 | The module shall select a preferred parent                    | ✅      | `orpl_select_parent()` with `best_parent()` OF callback |

### 2.7 Parent Management

| ID        | Requirement                      | Status | Notes                                            |
| --------- | -------------------------------- | ------ | ------------------------------------------------ |
| FR-RPL-28 | Add parents from DIO             | ✅      | `orpl_add_parent()`                              |
| FR-RPL-29 | Remove parents on unreachability | ✅      | `orpl_remove_parent()` / `orpl_nullify_parent()` |
| FR-RPL-30 | Move parents between DAGs        | ✅      | `orpl_move_parent()`                             |
| FR-RPL-31 | Track parent freshness (DTSN)    | ✅      | `dtsn` field in `orpl_parent_t`                  |

### 2.8 Extension Headers

| ID        | Requirement                                | Status | Notes                                          |
| --------- | ------------------------------------------ | ------ | ---------------------------------------------- |
| FR-RPL-32 | Insert RPL HBH option in outbound packets  | ✅      | `orpl_insert_header()` — full implementation   |
| FR-RPL-33 | Verify/strip HBH option on inbound packets | ✅      | `orpl_verify_header()`, `orpl_remove_header()` |
| FR-RPL-34 | Support direction (O) flag toggle          | ✅      | `orpl_invert_header()`                         |

### 2.9 Repair Mechanisms

| ID        | Requirement                         | Status | Notes                                   |
| --------- | ----------------------------------- | ------ | --------------------------------------- |
| FR-RPL-35 | Global repair via version increment | ✅      | `orpl_repair_root()`, `global_repair()` |
| FR-RPL-36 | Local repair via rank reset and DIS | ✅      | `orpl_local_repair()`                   |

---

## 3. Functional Requirements — ORPL Extensions

### 3.1 EDC Metric

| ID         | Requirement                                         | Status | Notes                                                        |
| ---------- | --------------------------------------------------- | ------ | ------------------------------------------------------------ |
| FR-ORPL-01 | EDC shall replace ETX as the primary routing metric | ✅      | `orpl-of-edc.c`, `orpl_current_edc()`                        |
| FR-ORPL-02 | EDC shall be calculated from broadcast ACK counts   | ✅      | `bc_ackcount` in parent struct, `link_cost = W * BC / acks`  |
| FR-ORPL-03 | Weight parameter W shall be configurable            | ✅      | `ORPL_CONF_EDC_W`                                            |
| FR-ORPL-04 | Root shall have EDC = 0                             | ✅      | Set in `orpl_init(is_root=1)`                                |
| FR-ORPL-05 | Non-root EDC shall be recalculated periodically     | ✅      | `orpl_calculate_edc()` called from `orpl_trickle_callback()` |

### 3.2 Routing Sets

| ID         | Requirement                                                      | Status | Notes                                        |
| ---------- | ---------------------------------------------------------------- | ------ | -------------------------------------------- |
| FR-ORPL-06 | Each node shall maintain a routing set of reachable destinations | ✅      | `orpl-routing-set.c`, `routing_set_s`        |
| FR-ORPL-07 | Routing sets shall support Bloom filter implementation           | ✅      | `ORPL_RS_TYPE_BLOOM_SAX` with SAX hash       |
| FR-ORPL-08 | Routing sets shall support bitmap implementation                 | ✅      | `ORPL_RS_TYPE_BITMAP`                        |
| FR-ORPL-09 | Routing set size (M) shall be configurable                       | ✅      | `ORPL_CONF_ROUTING_SET_M` (default 512 bits) |
| FR-ORPL-10 | Number of hash functions (K) shall be configurable               | ✅      | `ORPL_CONF_ROUTING_SET_K` (default 4)        |
| FR-ORPL-11 | Nodes shall merge routing sets from children                     | ✅      | `orpl_routing_set_merge()` in UDP callback   |
| FR-ORPL-12 | Routing set ageing via double-buffered swap                      | ✅      | `orpl_routing_set_swap()`                    |
| FR-ORPL-13 | Routing sets shall be broadcast via UDP                          | ✅      | `simple_udp` on `ORPL_ROUTING_SET_PORT`      |
| FR-ORPL-14 | Each node inserts its own address into its routing set           | ✅      | Done in `orpl_trickle_callback()`            |

### 3.3 Anycast Forwarding

| ID         | Requirement                                                 | Status | Notes                                  |
| ---------- | ----------------------------------------------------------- | ------ | -------------------------------------- |
| FR-ORPL-15 | The module shall construct anycast link-layer addresses     | ✅      | `orpl_anycast_set_packetbuf_addr()`    |
| FR-ORPL-16 | Multiple forwarders shall be able to receive anycast frames | ✅      | Anycast address enables multi-receiver |
| FR-ORPL-17 | Forwarder selection shall be based on EDC comparison        | ✅      | Lower EDC = parent, higher EDC = child |
| FR-ORPL-18 | The module shall parse anycast 802.15.4 frames              | ✅      | `orpl_anycast_parse_802154()`          |

### 3.4 Blacklist & Retry

| ID         | Requirement                                                      | Status | Notes                                                |
| ---------- | ---------------------------------------------------------------- | ------ | ---------------------------------------------------- |
| FR-ORPL-19 | Failed forwarders shall be blacklisted for the current broadcast | ✅      | `orpl_blacklist_insert()`                            |
| FR-ORPL-20 | Blacklist shall be cleared after each broadcast cycle            | ✅      | `orpl_blacklist_clear()` via `orpl_broadcast_done()` |
| FR-ORPL-21 | Blacklist size shall be configurable                             | ✅      | `ORPL_CONF_BLACKLIST_SIZE`                           |
| FR-ORPL-22 | Blacklist membership shall be checked before forwarding          | ✅      | `orpl_blacklist_contains()`                          |

### 3.5 Acked-Down Tracking

| ID         | Requirement                                            | Status | Notes                        |
| ---------- | ------------------------------------------------------ | ------ | ---------------------------- |
| FR-ORPL-23 | Successfully ACKed downward neighbors shall be tracked | ✅      | `orpl_acked_down_insert()`   |
| FR-ORPL-24 | Acked-down history shall be queryable                  | ✅      | `orpl_acked_down_contains()` |
| FR-ORPL-25 | Acked-down list size shall be configurable             | ✅      | `ORPL_CONF_ACKED_DOWN_SIZE`  |

### 3.6 Duplicate Detection

| ID         | Requirement                                                   | Status | Notes                                    |
| ---------- | ------------------------------------------------------------- | ------ | ---------------------------------------- |
| FR-ORPL-26 | Duplicate packets shall be detected via (sender, seqno) pairs | ✅      | `orpl_seqno_is_duplicate()`              |
| FR-ORPL-27 | Seqno table size shall be configurable                        | ✅      | `ORPL_CONF_MAX_SEQNOS`                   |
| FR-ORPL-28 | Each node shall allocate unique sequence numbers              | ✅      | `orpl_get_new_seqno()` monotonic counter |

### 3.7 Broadcast ACK (Soft-ACK)

| ID         | Requirement                                         | Status | Notes                         |
| ---------- | --------------------------------------------------- | ------ | ----------------------------- |
| FR-ORPL-29 | Broadcast ACKs shall increment parent `bc_ackcount` | ✅      | `orpl_broadcast_acked()`      |
| FR-ORPL-30 | Soft-ACK callbacks shall be overridable by platform | ✅      | `__attribute__((weak))` stubs |

### 3.8 False-Positive Recovery

| ID         | Requirement                                   | Status | Notes                        |
| ---------- | --------------------------------------------- | ------ | ---------------------------- |
| FR-ORPL-31 | False-positive recovery shall be configurable | ✅      | `ORPL_CONF_WITH_FP_RECOVERY` |

### 3.9 Topology Freeze

| ID         | Requirement                                             | Status | Notes                            |
| ---------- | ------------------------------------------------------- | ------ | -------------------------------- |
| FR-ORPL-32 | Topology freeze after convergence shall be configurable | ✅      | `ORPL_CONF_FREEZE_TOPOLOGY`      |
| FR-ORPL-33 | Freeze time shall be configurable                       | ✅      | `ORPL_CONF_FREEZE_TOPOLOGY_TIME` |

---

## 4. Non-Functional Requirements

### 4.1 Namespace Isolation

| ID     | Requirement                                             | Status | Notes                       |
| ------ | ------------------------------------------------------- | ------ | --------------------------- |
| NFR-01 | All public APIs shall use the `orpl_` prefix            | ✅      | Verified across all headers |
| NFR-02 | No RPL namespace leakage (`rpl_*` calls) in ORPL source | ✅      | Verified via grep           |
| NFR-03 | ORPL shall be independently compilable from RPL         | ✅      | Separate `MODULES` entry    |

### 4.2 Memory Constraints

| ID     | Requirement                                              | Status | Notes                                                |
| ------ | -------------------------------------------------------- | ------ | ---------------------------------------------------- |
| NFR-04 | RAM usage shall fit Sky/Z1 platform constraints          | ✅      | Routing set = 64 bytes (512 bits), fixed-size arrays |
| NFR-05 | Static allocation only (no malloc)                       | ✅      | All arrays statically sized via `ORPL_CONF_*`        |
| NFR-06 | Routing set size shall be configurable for memory tuning | ✅      | `ORPL_CONF_ROUTING_SET_M`                            |

### 4.3 Configuration Flexibility

| ID     | Requirement                                                          | Status | Notes                             |
| ------ | -------------------------------------------------------------------- | ------ | --------------------------------- |
| NFR-07 | All tunable parameters shall follow `ORPL_CONF_*` → `ORPL_*` pattern | ✅      | 30+ knobs in `orpl-conf.h`        |
| NFR-08 | Defaults shall be provided for all configuration options             | ✅      | Every `ORPL_CONF_*` has a default |
| NFR-09 | Configuration shall be overridable via `project-conf.h`              | ✅      | Standard `#ifdef` guards          |

### 4.4 Build System

| ID     | Requirement                                            | Status | Notes                         |
| ------ | ------------------------------------------------------ | ------ | ----------------------------- |
| NFR-10 | ORPL shall be enableable via a single Makefile macro   | ✅      | `CONTIKI_WITH_ORPL=1`         |
| NFR-11 | ORPL shall be mutually exclusive with RPL and AODV-RPL | ✅      | `CONTIKI_WITH_RPL=0` required |
| NFR-12 | ORPL shall integrate with standard `Makefile.include`  | ✅      | Added to `Makefile.include`   |

### 4.5 Code Quality

| ID     | Requirement                                           | Status | Notes                                      |
| ------ | ----------------------------------------------------- | ------ | ------------------------------------------ |
| NFR-13 | All public functions shall have Doxygen documentation | ✅      | `@brief`, `@param`, `@return` in headers   |
| NFR-14 | Internal functions shall have descriptive comments    | ✅      | Block comments in `.c` files               |
| NFR-15 | Code shall follow Contiki coding conventions          | ✅      | 2-space indent, `/*---------*/` separators |

### 4.6 Documentation

| ID     | Requirement                                    | Status | Notes                                             |
| ------ | ---------------------------------------------- | ------ | ------------------------------------------------- |
| NFR-16 | A comprehensive README shall be provided       | ✅      | `core/net/orpl/README.md`                         |
| NFR-17 | A requirements document shall be provided      | ✅      | This file                                         |
| NFR-18 | Working example applications shall be provided | ✅      | `examples/orpl/full/` and `examples/orpl/simple/` |
