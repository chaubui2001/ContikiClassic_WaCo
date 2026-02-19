# AODV-RPL Requirements Specification

## Overview

This document lists all functional and non-functional requirements for the AODV-RPL routing protocol implementation (RFC 9854) in Contiki OS. Functional requirements are derived from RFC 9854 sections. Non-functional requirements cover code quality, integration, and developer standards.

---

## Table of Contents

- [AODV-RPL Requirements Specification](#aodv-rpl-requirements-specification)
  - [Overview](#overview)
  - [Table of Contents](#table-of-contents)
  - [Functional Requirements](#functional-requirements)
    - [FR-01: Message Format — RREQ Option (0x0B)](#fr-01-message-format--rreq-option-0x0b)
    - [FR-02: Message Format — RREP Option (0x0C)](#fr-02-message-format--rrep-option-0x0c)
    - [FR-03: Message Format — ART Option (0x0D)](#fr-03-message-format--art-option-0x0d)
    - [FR-04: Generating RREQ](#fr-04-generating-rreq)
    - [FR-05: RREQ Reception and Processing](#fr-05-rreq-reception-and-processing)
    - [FR-06: RREP Generation at TargNode](#fr-06-rrep-generation-at-targnode)
    - [FR-07: RREP Reception and Forwarding](#fr-07-rrep-reception-and-forwarding)
    - [FR-08: Symmetric and Asymmetric Routes](#fr-08-symmetric-and-asymmetric-routes)
    - [FR-09: Gratuitous RREP](#fr-09-gratuitous-rrep)
    - [FR-10: Trickle Timer Operation](#fr-10-trickle-timer-operation)
    - [FR-11: Instance and DAG Management](#fr-11-instance-and-dag-management)
    - [FR-12: Route Table Management](#fr-12-route-table-management)
    - [FR-13: Extension Header Processing](#fr-13-extension-header-processing)
    - [FR-14: Objective Function Support](#fr-14-objective-function-support)
  - [Non-Functional Requirements](#non-functional-requirements)
    - [NFR-01: Namespace Isolation](#nfr-01-namespace-isolation)
    - [NFR-02: Code Quality](#nfr-02-code-quality)
    - [NFR-03: Build System Integration](#nfr-03-build-system-integration)
    - [NFR-04: Configurability](#nfr-04-configurability)
    - [NFR-05: Memory Constraints](#nfr-05-memory-constraints)
    - [NFR-06: Interoperability](#nfr-06-interoperability)
  - [Compliance Status](#compliance-status)
    - [Requires Runtime Testing ⚠️](#requires-runtime-testing-️)

---

## Functional Requirements

### FR-01: Message Format — RREQ Option (0x0B)

**RFC Reference**: Section 4.1 (Figure 1)

| ID       | Requirement                                                                 | Status |
| -------- | --------------------------------------------------------------------------- | ------ |
| FR-01.01 | Option Type MUST be 0x0B                                                    | ✅      |
| FR-01.02 | S bit indicates symmetric route from OrigNode to sender                     | ✅      |
| FR-01.03 | H bit: 1 = hop-by-hop, 0 = source routing                                   | ✅      |
| FR-01.04 | X bit MUST be initialized to 0 and ignored upon reception                   | ✅      |
| FR-01.05 | Compr: 4-bit, prefix octets elided (H=0 only; MUST be 0 for H=1)            | ✅      |
| FR-01.06 | L field: 2-bit lifetime code (0x00=no limit, 0x01=16s, 0x02=64s, 0x03=256s) | ✅      |
| FR-01.07 | RankLimit: 8-bit upper limit on integer Rank; 0 = infinity                  | ✅      |
| FR-01.08 | Orig SeqNo: 8-bit lollipop sequence number                                  | ✅      |
| FR-01.09 | Address Vector present only when H=0                                        | ✅      |
| FR-01.10 | Exactly one RREQ option MUST be present per RREQ-DIO                        | ✅      |

---

### FR-02: Message Format — RREP Option (0x0C)

**RFC Reference**: Section 4.2 (Figure 2)

| ID       | Requirement                                             | Status |
| -------- | ------------------------------------------------------- | ------ |
| FR-02.01 | Option Type MUST be 0x0C                                | ✅      |
| FR-02.02 | G bit: Gratuitous RREP flag                             | ✅      |
| FR-02.03 | H bit MUST match the H bit from associated RREQ         | ✅      |
| FR-02.04 | L field lifetime SHOULD NOT exceed paired RREQ-Instance | ✅      |
| FR-02.05 | RankLimit: 8-bit upper limit; 0 = infinity              | ✅      |
| FR-02.06 | Delta: 6-bit field for RPLInstanceID pairing            | ✅      |
| FR-02.07 | XX reserved bits MUST be 0 on send, ignored on receive  | ✅      |
| FR-02.08 | Address Vector present only when H=0                    | ✅      |
| FR-02.09 | Exactly one RREP option MUST be present per RREP-DIO    | ✅      |

---

### FR-03: Message Format — ART Option (0x0D)

**RFC Reference**: Section 4.3 (Figure 3)

| ID       | Requirement                                             | Status |
| -------- | ------------------------------------------------------- | ------ |
| FR-03.01 | Option Type MUST be 0x0D                                | ✅      |
| FR-03.02 | Dest SeqNo: 8-bit; 0 when unknown                       | ✅      |
| FR-03.03 | X bit MUST be 0 on send, ignored on receive             | ✅      |
| FR-03.04 | Prefix Length: 7-bit (0-127); 0 = full 128-bit address  | ✅      |
| FR-03.05 | RREQ-DIO MUST carry at least one ART option             | ✅      |
| FR-03.06 | RREP-DIO MUST carry exactly one ART option              | ✅      |
| FR-03.07 | Multiple ART options in RREQ for multi-target discovery | ✅      |

---

### FR-04: Generating RREQ

**RFC Reference**: Section 6.1

| ID       | Requirement                                                   | Status |
| -------- | ------------------------------------------------------------- | ------ |
| FR-04.01 | OrigNode builds local RPL Instance and DODAG rooted at itself | ✅      |
| FR-04.02 | RREQ-DIO transmitted to multicast group all-AODV-RPL-nodes    | ✅      |
| FR-04.03 | S bit set to 1 by OrigNode                                    | ✅      |
| FR-04.04 | OrigNode MUST increase Sequence Number per discovery          | ✅      |
| FR-04.05 | RREQ-DIO obeys Trickle timer (RFC 6206)                       | ✅      |
| FR-04.06 | OrigNode MUST leave DODAG when L-field duration elapsed       | ✅      |
| FR-04.07 | MOP MUST be 4 (P2P Route Discovery)                           | ✅      |

---

### FR-05: RREQ Reception and Processing

**RFC Reference**: Section 6.2 (Steps 1-6)

| ID       | Requirement                                                         | Status |
| -------- | ------------------------------------------------------------------- | ------ |
| FR-05.01 | Step 1 (6.2.1): Validate RREQ, check resources                      | ✅      |
| FR-05.02 | Step 1: H=0 → MUST drop if own address in Address Vector            | ✅      |
| FR-05.03 | Step 1: H=1 → MUST drop if Orig SeqNo older than stored             | ✅      |
| FR-05.04 | Step 1: MUST drop if Rank exceeds MaxUsefulRank / RankLimit         | ✅      |
| FR-05.05 | Step 1: MUST join RREQ-Instance if OF satisfied                     | ✅      |
| FR-05.06 | Step 1: Select sender as preferred parent                           | ✅      |
| FR-05.07 | Step 2 (6.2.2): Determine TargNode or intermediate router           | ✅      |
| FR-05.08 | Step 2: Multi-target intersection of ART lists                      | ✅      |
| FR-05.09 | Step 3 (6.2.3): Build/update upward route entry to OrigNode         | ✅      |
| FR-05.10 | Step 4 (6.2.4): S bit propagation (0 if asymmetric, 1 if symmetric) | ✅      |
| FR-05.11 | Step 4: Store S bit of RREQ-Instance for later RREP processing      | ✅      |
| FR-05.12 | Step 5 (6.2.5): Propagate RREQ-DIO to all-AODV-RPL-nodes            | ✅      |
| FR-05.13 | Step 5: H=0 → append interface address to Address Vector            | ✅      |
| FR-05.14 | Step 6 (6.2.6): If already in RREQ-Instance, no action              | ✅      |

---

### FR-06: RREP Generation at TargNode

**RFC Reference**: Section 6.3

| ID       | Requirement                                                    | Status |
| -------- | -------------------------------------------------------------- | ------ |
| FR-06.01 | TargNode MAY delay RREP by RREP_WAIT_TIME (L_dur / 4)          | ✅      |
| FR-06.02 | RREP_WAIT_TIME = 0 when L=0                                    | ✅      |
| FR-06.03 | OrigNode address MUST be in ART option of RREP-DIO             | ✅      |
| FR-06.04 | Symmetric (S=1): Unicast RREP to next hop                      | ✅      |
| FR-06.05 | Symmetric (S=1, H=0): Include Address Vector from RREQ         | ✅      |
| FR-06.06 | Asymmetric (S=0): Build RREP-Instance DODAG rooted at TargNode | ✅      |
| FR-06.07 | Asymmetric: Multicast RREP-DIO to all-AODV-RPL-nodes           | ✅      |
| FR-06.08 | RPLInstanceID pairing via Delta field (Section 6.3.3)          | ✅      |
| FR-06.09 | Collision avoidance: MUST NOT reuse active RREP-InstanceID     | ✅      |

---

### FR-07: RREP Reception and Forwarding

**RFC Reference**: Section 6.4

| ID       | Requirement                                                  | Status |
| -------- | ------------------------------------------------------------ | ------ |
| FR-07.01 | Step 1 (6.4.1): Drop if OF not satisfied                     | ✅      |
| FR-07.02 | Step 1: Drop if own address in Address Vector                | ✅      |
| FR-07.03 | Step 1: S=1 → proceed to Step 2; S=0 → verify OF + RankLimit | ✅      |
| FR-07.04 | Step 2 (6.4.2): Update TargNode SeqNo from ART option        | ✅      |
| FR-07.05 | Step 2: Identify OrigNode vs intermediate router via ART     | ✅      |
| FR-07.06 | Step 3 (6.4.3): H=1 → build downward route entry to TargNode | ✅      |
| FR-07.07 | Step 3: RPLInstanceID = RREQ-InstanceID (subtract Delta)     | ✅      |
| FR-07.08 | Step 3: Stale SeqNo route MUST be deleted                    | ✅      |
| FR-07.09 | Step 4 (6.4.4): OrigNode → start data transmission           | ✅      |
| FR-07.10 | Step 4: H=0 → append receive interface to Address Vector     | ✅      |
| FR-07.11 | Step 4: H=1 symmetric → unicast RREP via route entry         | ✅      |
| FR-07.12 | Step 4: H=1 asymmetric → multicast RREP                      | ✅      |

---

### FR-08: Symmetric and Asymmetric Routes

**RFC Reference**: Section 5

| ID       | Requirement                                        | Status |
| -------- | -------------------------------------------------- | ------ |
| FR-08.01 | Links assumed symmetric until proven otherwise     | ✅      |
| FR-08.02 | S=1 received + symmetric link → S=1 propagated     | ✅      |
| FR-08.03 | S=0 received → S=0 always propagated               | ✅      |
| FR-08.04 | S=1 received + asymmetric link → S=0 propagated    | ✅      |
| FR-08.05 | Link symmetry detection is implementation-specific | ✅      |
| FR-08.06 | Paired Instances for asymmetric routes             | ✅      |

---

### FR-09: Gratuitous RREP

**RFC Reference**: Section 7

| ID       | Requirement                                                   | Status |
| -------- | ------------------------------------------------------------- | ------ |
| FR-09.01 | G-RREP MAY be sent if intermediate node has route to TargNode | ✅      |
| FR-09.02 | G bit = 1 to distinguish G-RREP from normal RREP              | ✅      |
| FR-09.03 | After G-RREP, intermediate router unicasts RREQ to TargNode   | ✅      |
| FR-09.04 | Upstream routers MUST also generate G-RREP upstream           | ✅      |
| FR-09.05 | H=0: Include Address Vector in G-RREP                         | ✅      |
| FR-09.06 | Configurable via `AODV_RPL_WITH_GRATUITOUS_RREP`              | ✅      |

---

### FR-10: Trickle Timer Operation

**RFC Reference**: Section 8 + RFC 6206

| ID       | Requirement                                                    | Status |
| -------- | -------------------------------------------------------------- | ------ |
| FR-10.01 | RREQ-DIO and RREP-DIO multicast use Trickle timers (RFC 6206)  | ✅      |
| FR-10.02 | DIO transmission follows RFC 6550 Section 8.3 procedures       | ✅      |
| FR-10.03 | Configurable Imin, Imax (doublings), and redundancy constant k | ✅      |
| FR-10.04 | Consistent DIO suppression when counter ≥ k                    | ✅      |

---

### FR-11: Instance and DAG Management

**RFC Reference**: Sections 3, 6.1, 6.3

| ID       | Requirement                                                 | Status |
| -------- | ----------------------------------------------------------- | ------ |
| FR-11.01 | RREQ-Instance: temporary DAG rooted at OrigNode             | ✅      |
| FR-11.02 | RREP-Instance: DAG rooted at TargNode (asymmetric only)     | ✅      |
| FR-11.03 | Instance ID allocated locally by OrigNode/TargNode          | ✅      |
| FR-11.04 | L-field controls membership time in instance                | ✅      |
| FR-11.05 | Node MUST NOT rejoin same RREQ-Instance for REJOIN_REENABLE | ✅      |
| FR-11.06 | REJOIN_REENABLE default = 15 minutes (configurable)         | ✅      |
| FR-11.07 | Multiple simultaneous route discoveries supported           | ✅      |

---

### FR-12: Route Table Management

| ID       | Requirement                                                   | Status |
| -------- | ------------------------------------------------------------- | ------ |
| FR-12.01 | P2P routes stored with destination, next-hop, lifetime, SeqNo | ✅      |
| FR-12.02 | Route lookup checks both P2P and DAG routes                   | ✅      |
| FR-12.03 | Expired routes purged during periodic maintenance             | ✅      |
| FR-12.04 | Route lifetime refreshed on active use                        | ✅      |
| FR-12.05 | Stale SeqNo routes deleted on update                          | ✅      |

---

### FR-13: Extension Header Processing

**RFC Reference**: RFC 6550 + RFC 9854

| ID       | Requirement                                | Status |
| -------- | ------------------------------------------ | ------ |
| FR-13.01 | RPL Hop-by-Hop option for rank enforcement | ✅      |
| FR-13.02 | Source Routing Header (SRH) for H=0 mode   | ✅      |
| FR-13.03 | Address Vector compression/decompression   | ✅      |
| FR-13.04 | Headers removed at destination             | ✅      |

---

### FR-14: Objective Function Support

**RFC Reference**: RFC 6552 (OF0), RFC 6719 (MRHOF)

| ID       | Requirement                                            | Status |
| -------- | ------------------------------------------------------ | ------ |
| FR-14.01 | OF0 (hop-count based) support                          | ✅      |
| FR-14.02 | MRHOF (ETX-based with hysteresis) support              | ✅      |
| FR-14.03 | OF selected via `AODV_RPL_CONF_OF_OCP` at compile time | ✅      |
| FR-14.04 | Rank calculation through selected OF                   | ✅      |
| FR-14.05 | Best parent selection through selected OF              | ✅      |

---

## Non-Functional Requirements

### NFR-01: Namespace Isolation

| ID        | Requirement                                                 | Status |
| --------- | ----------------------------------------------------------- | ------ |
| NFR-01.01 | All public symbols MUST use `aodv_rpl_` prefix              | ✅      |
| NFR-01.02 | MUST NOT depend on `core/net/rpl/*` at compile or link time | ✅      |
| NFR-01.03 | No `rpl_` symbol leakage (without `aodv_rpl_` prefix)       | ✅      |
| NFR-01.04 | Configuration macros use `AODV_RPL_` prefix                 | ✅      |

### NFR-02: Code Quality

| ID        | Requirement                                                    | Status |
| --------- | -------------------------------------------------------------- | ------ |
| NFR-02.01 | All public APIs documented with Doxygen-style comments         | ✅      |
| NFR-02.02 | All functions have `@brief`, `@param`, `@return` documentation | ✅      |
| NFR-02.03 | RFC section references in implementation comments              | ✅      |
| NFR-02.04 | File-level headers with `@file`, `@brief`, `@see`              | ✅      |
| NFR-02.05 | Clear distinction between internal and public APIs             | ✅      |

### NFR-03: Build System Integration

| ID        | Requirement                                               | Status |
| --------- | --------------------------------------------------------- | ------ |
| NFR-03.01 | Module included via `CONTIKI_WITH_AODV_RPL=1` in Makefile | ✅      |
| NFR-03.02 | `UIP_CONF_IPV6_AODV_RPL` macro defined at compile time    | ✅      |
| NFR-03.03 | Compatible with existing Contiki build infrastructure     | ✅      |
| NFR-03.04 | Mutual exclusion with standard RPL documented             | ✅      |

### NFR-04: Configurability

| ID        | Requirement                                                     | Status |
| --------- | --------------------------------------------------------------- | ------ |
| NFR-04.01 | All parameters overridable via `project-conf.h`                 | ✅      |
| NFR-04.02 | `AODV_RPL_CONF_*` pattern for compile-time configuration        | ✅      |
| NFR-04.03 | Sensible defaults for all parameters                            | ✅      |
| NFR-04.04 | Feature flags for optional capabilities (G-RREP, probing, etc.) | ✅      |

### NFR-05: Memory Constraints

| ID        | Requirement                                               | Status |
| --------- | --------------------------------------------------------- | ------ |
| NFR-05.01 | Fits within Sky mote constraints (~10KB RAM, ~48KB Flash) | ✅      |
| NFR-05.02 | Configurable table sizes (instances, routes, parents)     | ✅      |
| NFR-05.03 | Static allocation (no `malloc`/`free`)                    | ✅      |

### NFR-06: Interoperability

| ID        | Requirement                                                   | Status |
| --------- | ------------------------------------------------------------- | ------ |
| NFR-06.01 | Can replace standard RPL as drop-in routing module            | ✅      |
| NFR-06.02 | Works with existing Contiki network stack (uIP, 6LoWPAN, MAC) | ✅      |
| NFR-06.03 | Compatible with powertrace, Orchestra, and other APPS         | ✅      |

---

## Compliance Status

### Requires Runtime Testing ⚠️

These items have been statically verified but need Cooja simulation to fully validate:

- ⚠️ L-field instance lifetime expiry behavior under real timing
- ⚠️ REJOIN_REENABLE enforcement across multiple discoveries
- ⚠️ Multi-target ART list intersection (when using >1 ART option)
- ⚠️ RPL security framework integration
- ⚠️ Address Vector cache behavior under memory pressure
- ⚠️ Large-scale network performance (>30 nodes)
- ⚠️ Asymmetric route establishment end-to-end
- ⚠️ G-RREP shortcut behavior with real traffic

---

**Document Version**: 1.1  
**Last Updated**: 2026-02-18  
**Based on**: RFC 9854 (October 2025)
