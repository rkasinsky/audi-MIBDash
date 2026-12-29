[Overview](README.md) · [Build guide](docs/build.md) · [Roadmap](ROADMAP.md)

# Changelog

## Test branch · ESP 1.3.30-cdud1

- Add selectable engine profiles, independent CDUD reads and a filtered USB trace. The test branch includes the newer ESP polling, link recovery, suspension and history code. The MMI patch remains at 1.6.4.
- [Setup and test checklist](CDUD.md). Tested on simulated replies only.

The repository tag follows the MIBDash patch version. The ESP32-C3 firmware is versioned independently.

## MIBDash 1.6.4-rc.1 / ESP32-C3 1.3.23

**Known issue.** On the P3634 test unit, three launches reached the UDP listener without logging boot confirmation. The start-up fuse disabled MIBDash. The cause is still under investigation. The NAV compass can also return with CarPlay. Save status and logs before restarting.

- Reduce missing HIGHWAY level readings when one axle moves just outside the calibrated Normal range. Check both heights, selection history and fresh speed. Retry a previously working suspension group once after a failed read.

### Earlier 1.3.22 changes

- Retry a previously working supercharger clutch or HIGHWAY injection query once after a five-second pause. Base telemetry continues during the pause. Keep the two retry states independent.

### Earlier 1.6.4 / 1.3.21 changes

- Record boot flags before confirmation. Show reservoir pressure context without lowering the existing red or amber thresholds. Engine and transmission critical alerts take priority.
- Group differential sensors and optional transmission history reads with single-read fallback. Keep ATF independent. Prioritise fresh HIGHWAY data and expose raw suspension levels in opt-in USB traces.
- Add [offline endurance tests](docs/build.md#offline-endurance-tests) for the polling scheduler and Java display. Suspension transitions, pressure warnings and retry timing still need wider vehicle validation.

### Earlier 1.6.3 / 1.3.20 changes

Selected fixes from [upstream MIBDash 1.0.1](https://github.com/L0r3kp/MIBDash/releases/tag/MIBDash-1.0.1) are backported to the pinned CREC base.

- Discount earlier unconfirmed starts after a gap longer than three minutes when both clock readings are credible. A backwards clock, uptime or missing history cannot establish a long stop.
- Recognise one orderly shutdown before the ten-second confirmation when the menu has run successfully and no failure markers are present. A second short stop before confirmation retains the guard. This does not re-enable a paused integration.
- Avoid wrapping the navigation service repeatedly when another application already wraps the MIBDash filter. Keep the allroad badge and restore street and turn information on exit.
- Show connection hints on START after 20 seconds and two minutes without an initial connection. Once connected, link loss still shows NO LINK.
- Reject class literals unsupported by the head unit's J9 runtime during the build. Trip boundaries, ESP polling and page order are unchanged.

### Earlier 1.6.2 / 1.3.20 changes

- SPORT and STAGE 2 can show the supercharger clutch state. A rejected extended request falls back to the standard motion group. The combined request still needs an in-car check.
- The cluster can identify an air spring with persistently low reported pressure. This project advisory uses existing pressure samples. It does not read fault codes. [Thresholds and limitations](docs/protocol.md#air-spring-advisory)
- New [English](docs/build.md) and [Russian](docs/build.ru.md) build instructions distinguish the MMI application from the ESP firmware and explain the limits of source distribution.

### Earlier 1.6.1 / 1.3.19 changes

- HIGHWAY can estimate CURRENT from engine speed and a fast injection signal. This experimental calibration applies only to the live display. TRIP AVG and recorded history keep the original ECU fuel rate. See [the model and fallback conditions](docs/protocol.md#trip-coverage).
- HIGHWAY shows an experimental suspension level on a five-segment scale. Optional corner pressure samples are available in USB diagnostics.

- The black SPORT view puts boost on a linear scale with a zero marker with separate B1, B2 and target lambda values. The temperature strip uses larger numerals. Other skins retain the original gauges.
- START restores a fourth SPORTDIFF bar. Only oil, coolant and ATF contribute to warm-up. The black HIGHWAY, SPORT and STAGE 2 views share a larger temperature strip with an ATF label and smaller page tabs. START, TEMPS, HIGHWAY and STAGE 2 use larger numerals where space permits.
- ESP 1.3.17 records selector and drive program observations in CREC3 history without adding a field to the cluster display.
- Diagnostic tools can compare shorter fuel request groups and check the combined DL501 query against individual readings. Both still require validation on the vehicle.

- ESP 1.3.16 corrects DL501 fluid and controller readings to block 02 DIDs 2104 and 0301. Earlier gbx peaks came from 1021, whose meaning is unconfirmed. Do not use them to calibrate ATF warnings. The CSV exporter distinguishes legacy CREC1 logs from CREC2 by source DID.
- MIBDash 1.5.9 uses oil, coolant and S tronic for START and TEMPS warm-up. A cool or missing differential no longer delays completion. Its reading stays on TEMPS and high temperature alerts retain priority.
- ESP 1.3.15 shortens the fast polling period on HIGHWAY and STAGE 2, avoids unnecessary reads on page changes and resumes an interrupted header restore after confirmed commands. The changes still need an in-car test. Display temperature thresholds are unchanged.
- ESP 1.3.14 adds a rolling seven-minute RAM history and an experimental [Save logs export](docs/protocol.md#save-logs). A desktop test covers the Java receiver. The new CSV tool retains sample ages and rejects partial exports.
- The bridge refreshes due ignition corrections before slow controller visits and gives overdue fluid readings priority. Expiry intervals and warning thresholds are unchanged.
- HIGHWAY keeps the trip distance, current consumption and trip average. The factory cluster already shows remaining range, so the bridge no longer requests fuel level.
- HIGHWAY → TEMPS → SPORT → STAGE 2 is the new roller order. All four pages display trip distance unless a higher-priority status is active. Program codes stay off the display.

### Earlier 1.5.7 / 1.3.11 changes

- HIGHWAY displays remaining range next to the trip average, rounded down in 10 km steps. This profile assumes a 75 L tank.
- Fuel level comes from an independent, infrequent PID 2F request. A missing reading leaves range blank without interrupting the fast engine data.

### Earlier 1.5.6 / 1.3.10 changes

- Keep CYL steady when an older full snapshot repeats a recent set of cylinder corrections. Missing or expired data still clears the value.
- Refresh SPORT data around secondary controller reads. Leave the existing expiry limits in place.
- Reject implausible jumps to the maximum speed byte before updating the display and trip totals.

### Earlier 1.5.5 / 1.3.9 changes

- SPORT keeps the CYL caption stationary when the reading changes. OK indicates six fresh zero corrections. Missing readings show dashes.
- BOOST shows measured pressure. The blue TARGET field belongs to lambda.
- The bridge tries both banks and the mixture target together after sensor mapping. It skips repeated PID 70 probes when the ECU explicitly reports no commanded pressure A.

### Earlier 1.5.4 / 1.3.8 changes

- START shows the combined warm-up meter below the four temperature rows. TEMPS retains its meter.
- SPORT identifies the cylinder with the worst correction and adds optional B2S1, commanded boost and commanded lambda alongside the three main dials. All four temperature fields follow the HIGHWAY ordering.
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
- Thermal warning levels follow incoming measurements across page changes. CYL requires a complete, simultaneous set of readings.
- The bridge retries interrupted SPORT groups and rejects invalid ambient readings. Single-query fallback now waits briefly for the current fuel sample before reporting trip totals.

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
