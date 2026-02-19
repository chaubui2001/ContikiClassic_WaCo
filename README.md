# WaCo: A Wake-Up Radio COOJA Extension for Simulating Ultra Low Power Radios

Radio communication remains the primary battery consuming activity in wireless systems. Advances in MAC protocols have enabled significant lifetime improvements, but in systems with low data rate, idle listening, and other communication artifacts can begin to dominate costs. One proposal to combat this is the addition of a second, extremely low power radio component that is always-on. As a consequence of the extremely low power, such radios are incapable of decoding general data, and thus are often delegated the task of listening for a trigger, leading to the terminology wake-up radio, as this extremely low power radio is used to wake up a higher power radio, which is then used for data communication. While wake-up technology has been steadily evolving over the last decade in the hardware arena, few protocols have been developed to exploit it. 

**WaCo**  is an extension to Contiki and COOJA and allows exploration of the capabilities of the wake-up radio from the desktop environment. It can be used with the standard data collection protocols such as Contiki Collect or RPL. WaCo also provides a straightforward MAC module, `core/net/mac/wurrdc.c`, which uses the WuR as a trigger for the standard CC2420 radio, and offers the same interface as other popular MAC protocols, allowing it to easily sit below standard routing protocols mentioned above.

# Getting Started

| Path | Purpose |
|------|---------|
| `examples/simulation/waco-srdcp/` | SRDCP data collection app running on the WaCo RDC (`wurrdc_driver`). Includes 5/15/30-node wrappers, SRDCP glue (`my_collect.*`, `routing_table.*`, `topology_report.*`), and ready-to-run COOJA scenarios under `sim/`. |
| `examples/simulation/contikimac-srdcp/` | Same SRDCP application bound to the stock `contikimac_driver` so you can contrast WaCo vs. ContikiMAC duty-cycling. |
| `examples/simulation/waco-rpl/`, `contikimac-rpl/`, `tsch-rpl/` | Companion RPL-focused examples useful when demonstrating non-SRDCP stacks. |
| `examples/simulation/scripts/` | Automation helpers: `run_scenario.sh` orchestrates headless Monte Carlo runs, `log_parser.py`/`energy_parser.py` convert COOJA logs into CSV files, and `aggregate_results.sh`/`agg_per_node.py` summarise results over many seeds. |
| `core/net/mac/wurrdc.c` | WaCo wake-up radio RDC driver used by the WaCo examples. Optional debug logging lives here. |
| `README-BUILDING.md`, `README-EXAMPLES.md`, `doc/` | Extra Contiki background material kept from upstream for reference. |

---

## Behaviour at a glance

* **Uplink SRDCP collection:** Sensor motes periodically send payloads to the sink. The sink prints
  `CSV,PDR_UL,...` rows capturing per-source PDR, sequence ranges, and the parent path.
* **Downlink source routing:** The sink rotates through the configurable `APP_NODES` set, builds SRDCP
  headers with `routing_table.c`, and nodes report `CSV,PDR_DL,...` statistics when packets arrive.
* **Neighbour & topology tracking:** `topology_report.c` maintains a per-node cache and emits
  `CSV,NEI,...` records plus `CSV,INFO...` heartbeats for easy reconstruction of routing trees.
* **Energy accounting:** Powertrace is enabled by default in the SRDCP apps; COOJA test scripts save
  `*_dc.txt` duty-cycle logs that are converted into radio-on/off CSV summaries by `energy_parser.py`.
* **WaCo diagnostics:** Setting `LOG_WUR=1` enables friendly `wurrdc:` traces to inspect wake-up
  interactions between the main radio and the WuR companion.

---

## Quickstart

### 1. Prerequisites (tested on Ubuntu 20.04+/Debian)

```bash
sudo apt update
sudo apt install build-essential git python3 python3-pip ant openjdk-11-jdk \
                 gcc-msp430 msp430mcu mspdebug
python3 -m pip install --user -r requirements.txt
```

The `requirements.txt` file collects the Python packages used by the automation scripts, including
`pandas`, `numpy`, `matplotlib`, `openpyxl`, and `requests`.

The SRDCP examples target MSP430X MCUs. Follow the Contiki wiki guide to install the MSP430X toolchain
if your distribution does not bundle it or if you prefer TI's compiler layout:
<https://github.com/contiki-os/contiki/wiki/MSP430X>.
The guide covers downloading the TI MSP430 GCC bundle, unpacking it, and adding its `bin/`
directory to your `PATH` before invoking `make`.

> **Note:** This repository is built on Contiki OS (classic), not Contiki-NG. Use Java 8/11 with
> COOJA (`ant run`) for the smoothest experience.

### 2. Clone the repository

```bash
git clone <repository-url>
cd waco-srdcp
```
To kickstart, go to 
```sh
$ waco/examples/waco
$ make 
```
This will compile the binaries for Tmote Sky. After this, you should be able to run the included COOJA simulation files to test WaCo e.g., runicast.csc.

# Supported Platform

WaCo currently only supports Tmote Sky and its CC2420 as the main (primary) radio for data transfer and a custom WuR module (secondary radio) for triggering the main node. WuR uses the Unit Disk Graph Medium (UDGM) with constant loss as its radio channel model.

WaCo also:
  - provides accurate power profiling of both the radios using COOJA's power tracker allowing to record, for each radio, the time spent in different states.
  - provides a visual representation of the network behaviour on a unified timeline showing events generated by both radio transceivers.

# WaCo Team
WaCo was developed in the [E3DA](https://e3da.fbk.eu/) group at the Fondazione Bruno Kessler and in collaboration with [D3S](d3s.disi.unitn.it) at University of Trento, Italy. The WaCo team consists of [Timofei Istomin](http://d3s.disi.unitn.it/people/list) (timofei.istomin@unitn.it), [Rajeev Piyare](http://www.rajeevpiyare.com/) (rajeev.piyare@hotmail.com), and [Amy Murphy](https://e3da.fbk.eu/people/profile/murphy). Please contact us with any queries or for more information.


# Cite

"**WaCo: A Wake-Up Radio COOJA Extension for Simulating Ultra Low Power Radios**", Rajeev Piyare, Timofei Istomin, Amy L. Murphy,
In Proceedings of the 14th International Conference on Embedded Wireless Systems and Networks (EWSN), Uppsala, Sweden, February 2017. * [PDF]

WaCo has also appeared in:

"**Plug into a Plant: Using a Plant Microbial Fuel Cell and a Wake-up Radio for an Energy Neutral Sensing System**", Rajeev Piyare, Amy L. Murphy, Pietro Tosato, and Davide Brunelli,
In Proceedings of the Local Computer Networks Workshops (LCN Workshops), IEEE 42nd Conference on., 9th-12th October, Singapore, 2017. * [PDF2]

"**Is Wake-Up Radio the Ultimate Solution to the Latency-Energy Tradeoff in Multi-hop Wireless Sensor Networks?**", 
Sebastian L. Sampayo, Julien Montavont, Fabien Pre ́galdiny, and Thomas Noel, In 2018 14th International Conference on Wireless and Mobile Computing, Networking and Communications (WiMob)., Cyprus, 2018. * [PDF3]


[PDF]: <http://www.rajeevpiyare.com/wp-content/uploads/2017/02/piyare.pdf>

[PDF2]: <http://www.rajeevpiyare.com/wp-content/uploads/2017/07/senseapp.pdf>

[PDF3]: <https://icube-publis.unistra.fr/docs/13326/SLSampayo-WakeUp-eXpress-passed.pdf>





