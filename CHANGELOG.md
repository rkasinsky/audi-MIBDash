[Overview](README.md) · [Build guide](docs/build.md) · [Roadmap](ROADMAP.md)

# Changelog

The repository tag follows the MIBDash patch version. The ESP32-C3 firmware is versioned independently.

## Unreleased · 1.5.4 candidate / ESP32-C3 1.3.8

- START shows the combined warm-up meter below the four temperature rows. TEMPS retains its meter.
- SPORT combines worst ignition retard, boost and measured lambda. All four temperature fields follow the HIGHWAY ordering.
- TEMPS groups engine oil and coolant on the left, transmission fluid and controller temperatures on the right. The lower row shows both intake banks, the signed ATF change over the latest minute and the warmer of the two sport differential readings.
- HIGHWAY places reservoir pressure, air compressor temperature (COMPR) and voltage below the consumption scale.
- STAGE 2 pairs the rail pressure bar with six cylinder corrections. Voltage stays in the lower row. The bridge publishes the individual values from the existing grouped read.
- The live RPM gauge is removed from the five telemetry pages. RPM-based status and alerts remain active.
- An early gearbox warning colours the value. Red thermal alerts identify the responsible signal when possible. As S tronic warms up, the display is white through 49 °C, blue from 50 to 99 °C, amber from 100 to 106 °C and red from 107 °C. On cooling, red clears at 103 °C and amber at 96 °C.
- The ESP requests measured lambda only on SPORT. Previous firmware leaves this field blank.
- HIGHWAY now distinguishes full trip averages from estimates based on paired samples. The receiver rejects incomplete or decreasing counters and negative sample ages.
- The bridge validates the intake presence bits in both query modes, handles a leading UDS read-pending reply and checks the ATF payload length.
- SPORT accounts for sample age before a controller switch. Recovery covers repeated transport errors, missing primary readings and listener changes.
- The simulator covers missing data, partial fuel coverage and engine-off voltage. The new pair still needs an in-car check.

## v1.5.3 · First public source release

| Component | Version | Contents |
| --- | --- | --- |
| MIBDash | 1.5.3 | [Patch](https://github.com/rkasinsky/audi-MIBDash/blob/v1.5.3/patches/crec-allroad.patch) against [ae48d86](https://github.com/L0r3kp/MIBDash/tree/ae48d86153704f53910bdff5484cee1267a16699) |
| ESP32-C3 | 1.3.7 | [Source and build scripts](https://github.com/rkasinsky/audi-MIBDash/tree/v1.5.3/firmware/audi_crec_esp32c3) |

### Cluster

- START shows warm-up progress. HIGHWAY compares current and average consumption. SPORT, ENGINE and STAGE 2 / AIR expose the remaining live signals.
- The active page controls the bridge’s polling priority. Missing page hints expire automatically.
- The black theme places the tab labels above the cluster’s own NAV box. Version 1.5.3 uses an `allroad` label and a compact accent beside the selected page.

### Bridge

- BLE connection to vLinker MC+, grouped engine queries and fallback to individual requests.
- Per-signal ageing and explicit invalidation. Trip fuel totals require sufficient measurement coverage.
- Local Wi-Fi setup portal with BLE status and a live RPM check.

### Verification and limits

The [build guide](docs/build.md) covers host checks and simulator tests. The [compatibility matrix](docs/compatibility.md) separates bench results from vehicle observations. SPORT targets three samples per second, with lower rates possible during secondary controller reads.

The source archive contains no installable SD image, private configuration or vehicle logs. Read the [component licenses](LICENSE.md) before redistribution.
