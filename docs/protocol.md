[Overview](../README.md) · [Build guide](build.md) · [Bluetooth](bluetooth.md)

# Telemetry and page selection

The bridge is the only OBD client in normal operation. It sends ASCII datagrams to the MMI over the car hotspot. The default destination is UDP 49162, with 49161 and 49160 as alternatives. The MMI replies to port 19841 on the ESP.

## From a page change to a fresh reading

The example follows a switch to SPORT. The session identifier ties the page request to the active bridge. Ordinary telemetry continues if the MMI stops sending page hints.

```mermaid
sequenceDiagram
    participant V as vLinker MC+
    participant E as ESP32-C3
    participant M as MIBDash
    E->>M: CMD1 · session 10
    M-->>E: PORT 49162
    M-->>E: PAGE 10 1 · SPORT
    loop While SPORT is visible
        E->>V: Grouped engine request
        V-->>E: RPM, pressure, speed, fuel
        E->>M: CMD1 · fresh values
        M-->>E: Renew page hint every second
    end
    Note over E,M: No renewal for 3.5 seconds
    E->>E: Resume background polling
```

## Messages

The following packets are synthetic examples. Each line represents one datagram.

```text
CMD1 sid=10 n=1 src=esp32c3-demo full=1 menu=on rpm=2200 spd=100 oil=91 bstc=32 fuel=86 lam=985
CMD1 sid=10 n=2 src=esp32c3-demo rpm=2210 oil=91@850 iat=-
TRIP1 id=5 src=esp32c3-demo sid=10 dist=50000 time=2100 fuel=5100
PORT 49162
PAGE 10 2
```

- **CMD1** carries live values. The source, session and sequence identify the stream. A full frame can repeat valid samples. The suffix `@850` means a sample is already 850 ms old. A dash invalidates a value. Zero is a measurement.
- **TRIP1** carries totals. Distance is in metres, time in seconds and fuel in millilitres. A full trip carries `fuel`. Partial estimates use the paired fields below.
- **PORT** confirms the listener on the configured host. The port must match the sender and be in the three-port range. After 65 seconds without confirmation the bridge resumes discovery.
- **PAGE** requests a polling profile for the active session. The MMI refreshes a visible page about once per second. Without renewal the request expires after 3.5 seconds.

## Polling intervals

Values are target periods in milliseconds. The fast request groups RPM, manifold pressure, rail pressure, speed and fuel rate. The temperature request groups oil, coolant, intake readings and voltage. Gearbox, differential and air suspension use separate controllers.

| Page | ID | Fast | Temperatures | Knock | Gearbox | Differential | Air |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Background | 0 | 1000 | 4000 | 1800 | 10000 | 18000 | 20000 |
| SPORT | 1 | 333 | 2600 | 1300 | 11500 | 21000 | 22000 |
| HIGHWAY | 2 | 500 | 2700 | 1500 | 8500 | 18000 | 12000 |
| TEMPS | 3 | 500 | 2300 | 1400 | 6500 | 10500 | 18000 |
| STAGE 2 | 4 | 500 | 2800 | 900 | 9000 | 18000 | 20000 |
| START | 5 | 900 | 2300 | 1700 | 5500 | 7500 | 18000 |

The engine returns all six timing corrections in one grouped read. The bridge publishes the same sample as both `knk` (worst signed correction) and `k1` through `k6` in cylinder order. An older bridge may send only `knk`. Missing individual readings must remain unavailable. Reservoir pressure and compressor temperature share a visit to the suspension controller. HIGHWAY displays both under the consumption scale. On TEMPS, the optional controller temperature (DID `2104`, one byte minus 40) is polled only after a successful fluid read (DID `1021`) with enough time left to restore the ECU header. A failed query invalidates the TCU value and backs off for 30 seconds. Check the module identification and scaling on the target controller. The ATF colour thresholds do not apply to the electronics.

SPORT schedules Mode 01 PID 34 separately. Before visiting a secondary ECU it checks the ages of motion, ignition and lambda samples. After two seconds of waiting, a secondary visit can proceed with a recent motion sample alone. The nominal interval is 1 s with 5 s retry delay after a failure. Single-query fallback omits this optional channel. Never infer mixture safety from a single sensor or a stale sample. The dial spans 0.50 to 1.50 with 1.00 at the centre. The number can still display 2.00 during overrun.

Two consecutive failures of a grouped request trigger a 15-second fallback to individual queries. Count unique sample times when measuring performance. Packet count and display animation rate can both exceed the sensor update rate.

## Warm-up indicator

START and TEMPS use the same weighted sum. Each contribution is scaled linearly from 0 °C to its target, capped at 100% and rounded down to a whole percent. The weighted result is rounded down again.

| Signal | Target | Weight |
| --- | ---: | ---: |
| Engine oil | 80 °C | 40% |
| Coolant | 80 °C | 25% |
| S tronic fluid | 50 °C | 20% |
| Sport differential | 35 °C | 15% |

A missing reading contributes zero without redistributing its weight. If all four are missing there is no percentage. A global warning or critical alert takes priority. A grey percentage with the engine off or RPM unavailable does not indicate readiness. Amber ATF is a local temperature indication, so it can coexist with 100% warm-up. The percentage only describes warm-up progress.

## Trip coverage

The ESP integrates speed and fuel rate between consecutive paired measurements using the trapezoidal rule. A gap over five seconds breaks the pair. A BLE reconnect breaks the interval but preserves accumulated totals. Powering the bridge back on starts a new trip. A new NVS installation gets a fresh source identifier independent of the MAC address.

| Report | HIGHWAY |
| --- | --- |
| `dist=2000 time=120 fuel=200` | TRIP AVG uses all 2,000 m and 200 ml |
| `dist=2000 time=120 pdist=1717 pml=172` | AVG EST. uses the measured 1,717 m and 172 ml. The distance at the top stays at 2.0 km |
| `dist=2000 time=120` | Distance only |

Both examples with fuel round to 10.0 l/100 km. A partial estimate requires at least 85% coverage by time and, from 50 m, by distance. Partial zero fuel is withheld. A measured zero over a complete trip remains valid. The cluster requires at least 500 measured metres for either average. A legacy receiver ignores the partial fields. After eight seconds without a report, or when the live CMD1 owner disappears, totals are hidden until fresh data arrives.

Current consumption updates at most twice per second. It switches to l/h below 5 km/h and returns to l/100 km at 6 km/h. A fresh display starts in distance mode at 5 km/h. Missing readings clear immediately.

## Link recovery

Six consecutive transport errors trigger a BLE reconnect. The bridge also restarts the session after 15 seconds without a valid primary motion reading. An unsupported optional PID alone does not trigger a restart. The opt-in USB `TRACE` command records query timings and trip coverage for two minutes. Keep traces private.

## TEMPS calculations on the MMI

The lower row pairs the two intake banks with ATF change and the sport differential. The ESP sends the higher of the two valid differential temperatures, or the one available value. If neither sensor reports, the last reading expires.

The MMI keeps a short in-memory history of accepted gearbox fluid temperatures. The number under ATF is the latest measured value minus its value 60 seconds earlier, rounded to whole degrees. If the earlier time falls between valid readings, it is interpolated. The session starts empty and all pages collect history. Missing or stale readings, a link timeout, a session change or a clock reversal restart the window. Until a minute is available the field shows two dashes. A zero is a valid change after rounding. This calculation does not use TCU temperature or change the polling schedule.

## Live values

| Keys | Wire units | Bridge expiry |
| --- | --- | ---: |
| `rpm`, `spd` | rpm, km/h | 3 s |
| `lam` | measured lambda × 1000, sensor 1 | 3 s |
| `bst`, `bstc` | 0.1 bar, 0.01 bar | 3 s |
| `rail`, `knk`, `k1` … `k6` | bar, 0.1° per correction | 4 s |
| `iat`, `iat2`, `fuel` | °C, °C, 0.1 L/h | 8 s |
| `oil`, `cool` | °C | 15 s |
| `gbx`, `tcu` | °C, transmission fluid and controller respectively | 22 s |
| `volt` | 0.01 V | 25 s |
| `diff`, `airp` | °C, 0.1 bar | 40 s |
| `airt` | °C | 50 s |

See [profile definitions](../firmware/audi_crec_esp32c3/crec_fast.h) and [signal encoding](../firmware/audi_crec_esp32c3/crec_protocol.h) for the implementation.
