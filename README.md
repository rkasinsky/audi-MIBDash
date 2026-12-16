<div align="center">

<img src="docs/art/mibdash.svg" width="100%" alt="Audi MIBDash · CREC — MIB2 High, ESP32-C3 and OBD-II">

**Live telemetry on the factory Audi A6 / A7 C7.5 cluster**

<a href="CHANGELOG.md"><img src="docs/art/mmi.svg" alt="MMI patch 1.5.4"></a> <a href="firmware/audi_crec_esp32c3/"><img src="docs/art/esp.svg" alt="ESP32 firmware 1.3.8"></a> <a href="LICENSE.md"><img src="docs/art/terms.svg" alt="Separate component licenses"></a>

[Русский](docs/README.md) · [Build](docs/build.md) · [Compatibility](docs/compatibility.md) · [Roadmap](ROADMAP.md)

<img src="docs/screens/sport.png" width="480" alt="SPORT · ignition correction, boost and measured lambda">

</div>

Simulator frame with synthetic readings. [Previous 1.5.3 animation](docs/screens/tour.gif). [View still frames](#on-the-cluster).

This adaptation of [MIBDash](https://github.com/L0r3kp/MIBDash) targets the 3.0 TFSI CREC. It puts five views in the cluster’s **NAV** tab. The steering wheel roller changes pages. Once configured, the ESP32-C3 handles the diagnostic connection without a phone.

[**Unreleased on main**](CHANGELOG.md) · MIBDash patch 1.5.4 and ESP32-C3 firmware 1.3.8. The repository contains code, tests and build tools. It does not include an Audi firmware image, an SD installer or a CarPlay modification.

[Hardware matrix](docs/compatibility.md) · [Wire format](docs/protocol.md) · [Contributing](CONTRIBUTING.md)

## On the cluster

| View | What you see |
| --- | --- |
| [**START**](docs/screens/start.png) | Four temperature rows and a combined warm-up meter below them |
| [**HIGHWAY**](docs/screens/highway.png) | Current and average consumption, air reservoir pressure, compressor temperature, voltage and four temperatures |
| [**SPORT**](docs/screens/sport.png) | Worst ignition correction, boost and measured lambda above four temperatures |
| [**TEMPS**](docs/screens/engine.png) | Engine oil and coolant beside S tronic fluid (ATF) and controller (TCU) temperatures, with intake banks, one-minute ATF change and the warmer sport differential reading below |
| [**STAGE 2**](docs/screens/air.png) | Fuel rail pressure, ignition retard for each cylinder, S tronic temperature, fuel rate and voltage |

<details>
<summary><b>All five screens · static simulator gallery</b></summary>

<p align="center">
<img src="docs/screens/start.png" alt="START warm-up indicators" width="480"><br>
<img src="docs/screens/highway.png" alt="HIGHWAY consumption and temperatures" width="480"><br>
<img src="docs/screens/sport.png" alt="SPORT ignition correction, boost and lambda" width="480"><br>
<img src="docs/screens/engine.png" alt="TEMPS thermal overview" width="480"><br>
<img src="docs/screens/air.png" alt="STAGE 2 rail pressure and ignition correction by cylinder" width="480">
</p>
</details>

## How it works

```mermaid
flowchart LR
    ECU["Vehicle ECUs"] <-->|OBD| OBD["vLinker MC+"]
    OBD <-->|BLE| ESP["ESP32-C3"]
    ESP -->|Wi-Fi · UDP| MMI["MIBDash"]
    MMI -.->|Page| ESP
    MMI -->|NAV| FIS(["Cluster"])
    classDef vehicle fill:#202631,stroke:#738197,color:#f2f5fa
    classDef bridge fill:#102e40,stroke:#55bef8,color:#d6f1ff,stroke-width:2px
    classDef display fill:#32171e,stroke:#f54a55,color:#fff0f1,stroke-width:2px
    class ECU,OBD vehicle
    class ESP bridge
    class MMI,FIS display
```

The bridge groups engine readings into two requests. The current page determines how often each group runs. SPORT also requests measured lambda. RPM stays available internally for engine state and alerts. START checks the transmission and differential more often. Without a page hint the bridge returns to a slower background schedule.

### Reading the trip display

HIGHWAY shows total measured distance at the top right. **TRIP AVG** uses the whole measured trip. **AVG EST.** uses only intervals with both speed and fuel measurements. Dashes indicate insufficient data. A BLE reconnect keeps the counters, while a power cycle starts a new trip. See [coverage and timing](docs/protocol.md#trip-coverage).

## Try the code

Run the desktop checks from a fresh checkout with Bash, a C++17 compiler, Node.js 18+ and Python 3.10+.

```sh
./tools/check.sh
```

| Next step | Requirements |
| --- | --- |
| [Build the MMI application](docs/build.md#mmi-application) | Git, JDK 17 and the pinned upstream source fetched by the script |
| [Build the bridge](docs/build.md#esp32-c3-bridge) | Arduino CLI and the Espressif ESP32 core |
| [Run the simulator tests](docs/build.md#simulator) | Local MIBDash font and skin assets |
| [Understand the wire format](docs/protocol.md) | Sample messages, field units and expiry times |

## Compatibility and limits

- Check the [hardware matrix](docs/compatibility.md) before buying parts. Available signals depend on the ECU and equipment.
- Three fast samples per second in SPORT is a scheduling target. Bluetooth latency and time spent reading other control units can reduce the actual rate.
- [Direct Bluetooth from the MMI](docs/bluetooth.md) remains unverified. The working data path uses the ESP32-C3.
- The dashboard is supplementary. The warm-up and warning logic is project-specific. Follow the vehicle’s own warnings and verify readings independently. Configure and test while parked.

## Licensing

| Component | Use and redistribution |
| --- | --- |
| [ESP32-C3 firmware](firmware/LICENSE.md) | PolyForm Noncommercial 1.0.0. Retain the [project notice](firmware/NOTICE) when sharing. Commercial use requires separate permission. |
| [MIBDash patch](patches/LICENSE) | GPLv3. Commercial distribution is allowed under the GPL terms. |

[License scope and commercial inquiries](LICENSE.md)

## Credits

The [Java patch](patches/crec-allroad.patch) builds on [L0r3kp/MIBDash at ae48d86](https://github.com/L0r3kp/MIBDash/tree/ae48d86153704f53910bdff5484cee1267a16699) and is distributed under [GPLv3](patches/LICENSE). See the upstream [third-party credits](https://github.com/L0r3kp/MIBDash/blob/ae48d86153704f53910bdff5484cee1267a16699/THIRD_PARTY.md) for the simulator, fonts and cluster display components.

Independent community project. No affiliation with Audi AG.
