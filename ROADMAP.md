[Overview](README.md) · [Current release](CHANGELOG.md) · [Contributing](CONTRIBUTING.md)

# Roadmap

The priority is reliable live data on the factory cluster. Items below are engineering goals with no promised release date.

## Shipped in the source tree

- [x] Five views with steering wheel navigation and a black theme
- [x] BLE bridge, local setup portal and per-page polling profiles
- [x] Freshness checks, trip fuel coverage and automated simulator tests

## Next measurements

- [ ] **SPORT latency.** Measure the median, 95th percentile and longest gap between fresh readings. Separate engine queries from controller switches and BLE retries.
- [ ] **Trip continuity.** Test ignition cycles and temporary adapter loss. Verify that gaps do not add distance or invent fuel consumption.
- [ ] **Cluster fit.** Check the 1.5.3 badge and footer across NAV layouts using anonymised measurements.
- [ ] **Compatibility reports.** Document repeatable results for more head units and adapters using the [hardware matrix](docs/compatibility.md).

## Under consideration

- [ ] A bounded on-device history for diagnosing intermittent dropouts, with explicit export and removal controls.
- [ ] Live link statistics and sample age in the setup portal.
- [ ] [Direct Bluetooth from MMI](docs/bluetooth.md) if a usable serial channel and acceptable UI latency can be demonstrated. The ESP32-C3 remains the reference path.
