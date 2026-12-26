[Overview](README.md) · [Current release](CHANGELOG.md) · [Contributing](CONTRIBUTING.md)

# Roadmap

The priority is reliable live data on the factory cluster. Items below are engineering goals with no promised release date.

## Shipped in the source tree

- [x] Five views with steering wheel navigation and a black theme
- [x] BLE bridge, local setup portal and per-page polling profiles
- [x] Freshness checks, trip fuel coverage and automated simulator tests

## Next measurements

- [ ] **Suspension.** Compare time-aligned level selection, both height readings and stable MMI segments during automatic changes. Verify the missing 3/5 indication. Validate pressure thresholds independently.
- [ ] **Clutch.** Compare the six-DID group with standalone 46E3 readings and an independent status reference. Verify recovery when the ECU rejects a group.
- [ ] **Save logs on the head unit.** Verify that a complete CREC2 log reaches SD, inspect minimum free heap and compare polling gaps before and during export.
- [ ] **DL501 on the current bridge.** Keep the separate ESP32-C3 and vLinker MC+ for the [next in-car session](docs/dl501-session-plan.md). Verify the temperature channels and distinguish selector position, shift program and gear. Compare fresh sample intervals on all pages before changing the polling schedule.
- [ ] **Fuel response.** Compare the reported fuel rate with an independent reading during changes in load. Check both instantaneous consumption and trip totals.
- [ ] **SPORT latency.** Measure the median, 95th percentile and longest gap between fresh readings. Separate engine queries from controller switches and BLE retries.
- [ ] **Trip continuity.** Test ignition cycles and temporary adapter loss. Verify that gaps do not add distance or invent fuel consumption.
- [ ] **Cluster fit.** Check the NAV badge, air pressure advisory and footer across NAV layouts using anonymised measurements.
- [ ] **Compatibility reports.** Document repeatable results for more head units and adapters using the [hardware matrix](docs/compatibility.md).

## Under consideration

- [ ] An integrated OBD device with direct CAN, USB-C and optional microSD logging. Defer hardware work until the current bridge has been validated. Verify bus termination, protected power, sleep current and wake behaviour on the chosen board.
- [ ] Preserve event windows across power loss after measuring flash usage and write cost.
- [ ] Live link statistics and sample age in the setup portal.
- [ ] [Direct Bluetooth from MMI](docs/bluetooth.md) if a usable serial channel and acceptable UI latency can be demonstrated. The ESP32-C3 remains the reference path.
