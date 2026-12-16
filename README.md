<div align="center">

# Audi MIBDash · CREC

**Live engine and trip data on the factory Audi A6 / A7 C7.5 instrument cluster**

MIB2 High &nbsp; · &nbsp; ESP32-C3 &nbsp; · &nbsp; vLinker MC+

[Русский](docs/README.md) &nbsp; / &nbsp; [Build guide](docs/build.md) &nbsp; / &nbsp; [Telemetry](docs/protocol.md) &nbsp; / &nbsp; [Contributing](CONTRIBUTING.md)

<img src="docs/screens/sport.png" alt="Sport view with engine oil, boost and RPM dials" width="48%"> <img src="docs/screens/highway.png" alt="Highway view comparing current fuel consumption to the trip average" width="48%">

<sub>Actual MIBDash simulator frames with synthetic readings. The factory NAV overlay is drawn separately by the car.</sub>

</div>

This adaptation of [MIBDash](https://github.com/L0r3kp/MIBDash) targets the 3.0 TFSI CREC. It puts five views in the cluster’s **NAV** tab. The steering wheel roller changes pages. Once configured, the ESP32-C3 handles the diagnostic connection without a phone.

**Source release** · MIBDash patch 1.5.3 and ESP32-C3 firmware 1.3.7. The repository contains code, tests and build tools. It does not include an Audi firmware image, an SD installer or a CarPlay modification.

## On the cluster

| View | What you see |
| --- | --- |
| **START** | Warm-up progress for the engine, transmission and sport differential |
| **HIGHWAY** | Current consumption, trip average and a moving gauge. At low speed it switches to litres per hour. |
| **SPORT** | Oil temperature, boost and RPM, with coolant, intake temperature and rail pressure below |
| **ENGINE** | Engine oil, coolant, S tronic temperature, both intake banks and supply voltage |
| **STAGE 2 / AIR** | Sport differential, ignition correction, air reservoir pressure and compressor temperature |

<details>
<summary><b>See START, ENGINE and STAGE 2 / AIR</b></summary>

<p align="center">
<img src="docs/screens/start.png" alt="START warm-up indicators" width="480"><br>
<img src="docs/screens/engine.png" alt="ENGINE thermal overview" width="480"><br>
<img src="docs/screens/air.png" alt="STAGE 2 and air suspension details" width="480">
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

The bridge groups engine readings into two requests. The current page determines how often each group runs. SPORT prioritises RPM and boost. START checks the transmission and differential more often. Without a page hint the bridge returns to a slower background schedule.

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

- The reference hardware is a CREC engine, a colour cluster with the NAV map view, a Harman MIB2 High head unit, a vLinker MC+ and a 4 MB ESP32-C3 Super Mini. Support varies by ECU and software version.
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
