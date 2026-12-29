> **[CDUD test branch](../CDUD.md)** · The grouped engine requests below apply to the CREC profile. This branch exports ESP history as CREC4 with an optional paired pedal/throttle field. Use the matching tools/esp_log.py. USB CDUD samples are separate.

[Overview](../README.md) · [Build guide](build.md) · [Bluetooth](bluetooth.md)

# Telemetry and page selection

The bridge is the only OBD client in normal operation. It sends ASCII datagrams to the MMI over the car hotspot. The default destination is UDP 49162, with 49161 and 49160 as alternatives. The MMI replies to port 19841 on the ESP.

## Save logs

Since 1.3.14 the ESP keeps up to seven minutes of recent measurements in a RAM ring, capped at 420 rows. It copies at most one snapshot per one-second time bucket from the existing signals. Missing intervals stay missing. Starting with 1.3.17, a successful fluid reading during a normal transmission visit may be followed by three read-only requests within the existing time budget. No separate controller visit is scheduled. Losing power or restarting the board clears the ring. An export leaves it intact. There is no automatic event capture or flash storage.

On a compatible installation use **MIBDash → Save logs** in the green menu while parked, with a writable SD card and the bridge connected. Look for `MIBDash_logs/<number>/mibdash_esp.log` on the card. The Java receiver and bridge server have been tested together on desktop loopback. The complete transfer through the head unit still needs an in-car test.

The bridge accepts a TCP connection on port 19843 on its station address only after a recent PORT confirmation (under 65 seconds). The configured MMI address must match the Wi-Fi gateway and the connecting IP. This is an IP filter. The existing receiver has no authentication handshake or encryption. Use a trusted hotspot. To omit the feature, define `CREC_DISABLE_HISTORY` in the board's local `secrets.h` before compiling. USB STATUS reports whether the history worker started and the minimum free heap in bytes.

The worker streams a fixed snapshot to one client at a time with a four-second send budget. It receives samples via a one-element overwrite queue so slow clients cannot block OBD polling. The log contains the ten measurements below, an optional transmission observation, page, uptime and link flags. Treat the exported file as private driving data.

```text
[CREC3] rows=1 [ms,page,flags] value@age_ms spd,rpm,gbx,tcu,oil,cool,fuel,knk,bstc,rail,drive
[52000,3,7] 0@0,700@50,93@500,90@300,95@50,92@50,15@0,0@300,-57@0,51@0,600
[END] rows=1
```

The header names the columns in wire order. The bracketed prefix holds unsigned 32-bit uptime in milliseconds, the page number and a bit mask (1 BLE, 2 Wi-Fi, 4 MMI port confirmed). Each numeric measurement carries its age in milliseconds. Use `-` for missing or stale fields. Zero is a valid measurement. Each line starts with a bracket so the existing SD copy filter preserves the first data row. The total stays under the Java reader's 64 KiB limit even with maximal field widths.

In CREC3, the final field is either `-` or the three hexadecimal digits from block 02 in order `210E`, `1035`, `103B`. The bridge accepts a complete sequence within one second and emits it once, no more than 2.5 seconds after the first request, in the same BLE session. Missing observations remain blank. The stored codes never enter the display packet. The CSV exporter keeps the digits and adds a tentative mode based on the tested DL501. Selector codes 0, 2 and 4 take priority for P, R and N. With forward position 6, observations were 600 for D, 611 for S, 612 or 622 for M and 620 for E. Other combinations have no classification. A transition can occur between the individual reads. Compare only stable intervals. These are vehicle-specific observations, not a universal decoder or a way to identify every drive select profile.

Validate the file with [the CSV exporter](../tools/esp_log.py). It checks the header, row count, ages, timestamp order including rollover and the final marker before emitting CSV. Output includes units, ages and the source identifiers gbx_did and tcu_did. CREC1 files from 1.3.14–15 store 1021 and 2104 respectively. CREC2 and CREC3 files from 1.3.16 onward store 2104 and 0301. Do not compare numeric fields across versions without checking these identifiers. The collector does not measure between snapshots. A peak shorter than a second may be missed.

```sh
python3 tools/esp_log.py /path/to/mibdash_esp.log > trip.csv
```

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
| HIGHWAY | 2 | 350 | 2700 | 1500 | 8000 | 18000 | 10500 |
| TEMPS | 3 | 500 | 2300 | 1400 | 6500 | 10500 | 18000 |
| STAGE 2 | 4 | 400 | 2800 | 900 | 9000 | 18000 | 20000 |
| START | 5 | 900 | 2300 | 1700 | 5500 | 7500 | 18000 |

The engine returns all six timing corrections in one grouped read. The bridge publishes the same sample as both `knk` (worst signed correction) and `k1` through `k6` in cylinder order. An older bridge may send only `knk`. Missing individual readings must remain unavailable. Reservoir pressure and compressor temperature share a visit to the suspension controller. HIGHWAY displays both under the consumption scale.

The tested DL501 controller identifies block 02 DID `2104` as transmission fluid temperature and `0301` as control module temperature in OBDeleven. Each response contains one unsigned byte after the echoed DID. Subtract 40 to obtain °C. Firmware 1.3.16 and later sends the former as `gbx` for warm-up, trip maximum, trend and alerts. On TEMPS it reads `0301` as `tcu` only after a successful fluid read with time left to restore the engine header. An optional failure clears the TCU value and backs off for 30 seconds. The MMI uses the same field names.

Earlier bridge firmware reported `1021` as `gbx` and `2104` as `tcu`. Historical `gbx` values cannot be used as confirmed ATF. Check the labels and scaling for each controller before relying on its readings. See the [DL501 session plan](dl501-session-plan.md).

### Secondary requests in 1.3.21

- The bridge still reads `2104` separately, before any optional history request. With history enabled, it tries `22210E1035103B` in place of three program queries. An incomplete, invalid or timed-out group leaves that observation empty. The next visit resumes single requests for this BLE session.
- The differential query `222B032B04` expects an exact seven-byte positive response. Both readings must be valid. The short request and response need no custom multi-frame flow control. On rejection, use the remaining budget for the original individual reads, then use the original header setup on following visits. Keep the warmer valid value. Do not use a partial group as a single reply.
- Group support is re-evaluated after a new connection. These two groups were tested with simulated responses. Confirm them on the actual controllers. Serial `TRACE` includes `[LEVEL]` with the selected level, front and rear raw values and derived segment count. A value of -1 indicates an unconfirmed position. The seven-minute export format stays unchanged.

### SPORT readings and targets

On the black skin, HIGHWAY, SPORT and STAGE 2 share the same IAT, OIL, COOL and ATF row above the compact page tabs. ATF is the S tronic fluid temperature. No additional requests are needed. In the black SPORT view a linear gauge spans −1.00 to +1.60 bar. The marker animates while the number uses the latest valid reading. B1, B2 and the target occupy independent columns. The other two skins retain the three dials. The blue TARGET value under lambda is the ECU mixture request. BOOST shows measured pressure only. The two measured banks have one shared commanded lambda reading. The cluster applies no mixture or boost-deviation alarm to these additional values. Only compare readings from the same time interval. Missing values appear as dashes.

| Field | Source | Display |
| --- | --- | --- |
| CYL | Six current corrections already used by STAGE 2 | Fixed caption, OK for six fresh zeros, a cylinder number for the worst correction, MULTI for ties and dashes for missing data |
| `lam` | Mode 01 PID 34 | Measured B1, with a 0.50 to 1.50 arc on the dial skins |
| `lam2` | PID 38 with the PID 13 sensor map, or PID 36 with the PID 1D map | B2 reading only if the location is declared present |
| `lreq` | PID 44 | Commanded lambda |
| `breq` | PID 70, commanded pressure A | Optional wire field for earlier receivers. Not shown in 1.5.5 |

PID 70 must supply the complete ten-byte payload with support bit A0 set. The bridge takes B,C in units of 1/32 kPa, assumes absolute pressure and subtracts BARO. It rejects zero and 255 kPa as unusable ambient references and waits for BARO before probing PID 70. It omits missing, zero, faulted or unreferenced targets. The reading location may differ from measured manifold pressure. Verify the reference and the actual availability of all three optional channels on the target ECU. The [J1979 tables](https://yabb.autonerdz.com/yabbfiles/Attachments/1979v3.pdf#page=133) describe the generic encoding. The simulator uses synthetic values.

SPORT samples B1 on a nominal one-second schedule. After learning the oxygen sensor locations, the bridge tries both measured banks and the mixture target in one request. If that fails it discovers the fields separately. A complete PID 70 reply without the commanded A support bit stops those probes until the next BLE session. Timeouts still allow a retry. A previously working group gets a second attempt after an isolated failure. The bridge can switch from Mode 01 to UDS F4xx, then to individual reads. It rechecks grouping after 60 seconds of individual polling. The short expiry remains in effect, so slower links can show gaps. Unsupported probes back off for 60 seconds. Page changes clear the SPORT readings and the single-query engine fallback skips optional requests.

Two consecutive failures of a grouped request trigger a 15-second fallback to individual queries. Count unique sample times when measuring performance. Packet count and display animation rate can both exceed the sensor update rate.

HIGHWAY targets its engine group every 350 ms and STAGE 2 every 400 ms. The transmission takes priority when its reading is at least 16 seconds old. On HIGHWAY a due suspension visit can take the next slot at 12 seconds to limit level expiry. They also refresh motion before a slow controller visit when the sample is already 300 ms old. Page switches take sample age into account when bringing a controller visit forward. A due module reading can still trigger a transmission visit on entry to TEMPS. The consumption display retains its existing update limit.

Returning to the engine involves multiple adapter commands. When the tick runs out of time before a command starts, the bridge can resume at that command in the same BLE session for less than a second. A rejected or timed-out command discards progress. The recovery path must confirm the complete restore before polling resumes.

On SPORT the bridge refreshes short-lived signals before switching controllers, with a priority visit for transmission fluid approaching expiry. After the switch it considers the ages of motion, mixture and ignition data before choosing the next request. The sensor expiry limits are unchanged. An older repeat of a coherent correction set keeps the original CYL validity deadline. A partial new set still clears attribution.

## Warm-up indicator

START and TEMPS use the same weighted sum. Each contribution is scaled linearly from 0 °C to its target, capped at 100% and rounded down to a whole percent. The original relative weights are retained. Divide the weighted sum by 17 and round down.

| Signal | Target | Weight |
| --- | ---: | ---: |
| Engine oil | 80 °C | 8 |
| Coolant | 80 °C | 5 |
| S tronic fluid | 50 °C | 4 |

A missing reading contributes zero without redistributing its weight. If all three are missing there is no percentage. The differential has its own bar on START and a temperature reading on TEMPS. The 35 °C scale is a visual reference only. High temperature alerts still apply. It has no weight in WARMUP or START page selection. A global warning or critical alert takes priority. A grey percentage with the engine off or RPM unavailable does not indicate readiness. Amber ATF is a local temperature indication, so it can coexist with 100% warm-up. The percentage only describes warm-up progress.

## Transmission program

MIBDash 1.6.0 accepts the legacy `prog` field for compatibility but never displays it. Drive observations stay in ESP history. HIGHWAY ignores the legacy `tank` field.

## Vehicle page order and distance

The roller order is HIGHWAY → TEMPS → SPORT → STAGE 2. The existing page IDs for polling and saved state are unchanged. START keeps the intake temperature in the header. All four regular pages use the total distance from a fresh TRIP1 report for the active device and session. Zero metres displays as `0.0 km`. A missing or expired report displays as `-- km`. Alerts and NO LINK take precedence. Fuel coverage only affects the average.

## Trip coverage

The ESP integrates speed and fuel rate between consecutive paired measurements using the trapezoidal rule. A gap over five seconds breaks the pair. During single-query fallback the bridge reads fuel near the speed sample. It defers a pending trip report until the pair arrives or four seconds have elapsed since the previous report. Live sensor packets keep their own schedule. A BLE reconnect breaks the interval but preserves accumulated totals. Powering the bridge back on starts a new trip. A new NVS installation gets a fresh source identifier independent of the MAC address.

| Report | HIGHWAY |
| --- | --- |
| `dist=2000 time=120 fuel=200` | TRIP AVG uses all 2,000 m and 200 ml |
| `dist=2000 time=120 pdist=1717 pml=172` | AVG EST. uses the measured 1,717 m and 172 ml. The distance at the top stays at 2.0 km |
| `dist=2000 time=120` | Distance only |

Both examples with fuel round to 10.0 l/100 km. A partial estimate requires at least 85% coverage by time and, from 50 m, by distance. Partial zero fuel is withheld. A measured zero over a complete trip remains valid. The cluster requires at least 500 measured metres for either average. A legacy receiver ignores the partial fields. After eight seconds without a report, or when the live CMD1 owner disappears, totals are hidden until fresh data arrives.

The speed byte can saturate at 255. The bridge rejects that value without a recent baseline or when the increase exceeds 5 km/h plus 50 km/h per elapsed second. This is a display plausibility check. Rejected values do not refresh the speed timestamp, peak or distance. A following valid reading can bridge a gap up to five seconds.

ESP 1.3.18 adds an experimental HIGHWAY display estimate. For that page only, the engine group appends DID `2097`. A missing, malformed or rejected group restores the original five-field request on the next polling turn. Through 1.3.21 that fallback lasts until BLE reconnects. The retry policy below applies from 1.3.22.

At 6–250 km/h the bridge can send a faster `CMD1 fuel` estimate from a single accepted group. Its empirical model is `rpm × raw_2097 × 0.00022` L/h, rounded to tenths. The model accepts 500–7500 rpm and raw values 1–150. Its calibration is provisional and engine-specific. Zero or unknown injection data, missing support and low speeds retain the original `204C` source. Do not interpret that fallback as a reliable indication of fuel cut. The cluster has no separate indicator for the estimate. The bridge keeps measured `204C` for trip integration, history and other pages.

The reported fuel rate may respond slowly to changes in load. Its scale was checked at idle. Transient accuracy and absolute trip fuel volume still require independent checks. Current consumption updates at most twice per second. It switches to l/h below 5 km/h and returns to l/100 km at 6 km/h. A fresh display starts in distance mode at 5 km/h. Missing readings clear immediately.

## Link recovery

Six consecutive transport errors trigger a BLE reconnect. The bridge also restarts the session after 15 seconds without a valid primary motion reading. An unsupported optional PID alone does not trigger a restart. The opt-in USB `TRACE` command records query timings and trip coverage for two minutes. Keep traces private.

## TEMPS calculations on the MMI

The receiver updates thermal warning levels for each accepted sensor sample, including when another page is visible. Each intake bank has independent hysteresis. The combined warning uses the highest active level. A missing or expired channel starts fresh on the next reading. SPORT attributes CYL only to a full set of six corrections and a matching maximum from the same observation.

The lower row pairs the two intake banks with ATF change and the sport differential. The ESP sends the higher of the two valid differential temperatures, or the one available value. If neither sensor reports, the last reading expires.

The MMI keeps a short in-memory history of accepted gearbox fluid temperatures. The number under ATF is the latest measured value minus its value 60 seconds earlier, rounded to whole degrees. If the earlier time falls between valid readings, it is interpolated. The session starts empty and all pages collect history. Missing or stale readings, a link timeout, a session change or a clock reversal restart the window. Until a minute is available the field shows two dashes. A zero is a valid change after rounding. This calculation does not use TCU temperature or change the polling schedule.

## Optional MMI 1.6.1 fields

The black skin accepts three additional CMD1 keys. Missing or expired readings show dashes. ESP 1.3.19 introduced suspension level reporting. ESP 1.3.20 adds clutch telemetry.

On a scheduled visit to module 34 the bridge requests reservoir pressure, compressor temperature, level selection and two height signals together. The empirical five-segment mapping accepts selections 1, 2, 3 and 4 as 1, 2, 4 and 5 respectively only inside matching [height windows](../firmware/audi_crec_esp32c3/crec_fast.h). The level may stay stale until the next poll. Position 3/5 is unverified. Validate this mapping before use on other vehicles.

In 1.3.23 a repeated Normal selection within 30 s also permits a bounded average of the two fresh heights. The mean must be 182–191 in raw units, each axle 176–196, and the difference at most 12. Below 6 km/h both must be 180–193 and within two counts of their previous readings at least three seconds earlier. Missing or stale speed, the first sample and a selection change keep the strict windows. Invalid readings still clear the field. A rejected suspension group uses separate pressure and temperature reads. If the group previously worked, one retry is allowed at the next scheduled visit after five seconds. A failed first attempt or failed retry keeps separate reads until BLE reconnects.

The optional group 2BB0–2BB3 reads the last reported corner pressures during the same visit, at least 20 seconds apart and only with time left in the polling budget. USB TRACE and STATUS can report the cached readings in decibar with age in milliseconds for up to 60 seconds. No per-corner fault is inferred.

| Key | Accepted values | Receiver expiry |
| --- | --- | ---: |
| `clutch` | Supercharger clutch, 0 open (Op), 1 closed (Cl) | 3 s |
| `lvl` | Estimated settled suspension level, one-based integer from 1 to 9 | 15 s |
| `lvlmax` | Optional number of levels, 1 to 9 | 15 s |

### Supercharger clutch

SPORT and STAGE 2 append engine DID `46E3` to the existing motion request. The six-DID query is `22F40C202AF423F40D204C46E3`. Assume a single status byte. Raw 00 maps to `clutch=0` (Op) and 01 maps to `clutch=1` (Cl). Observed 02 and 03 occurred during transitions. They and any other unrecognized values clear the display. No inference from boost or transmission program is made.

The combined request returned both 00 and 01 on the test CREC. One failed request on 1.3.21 disabled the extension for the rest of the BLE session. MMI 1.6.1 already understands the clutch field.

### Optional motion requests in 1.3.22

The bridge tracks support for `46E3` and `2097` independently. If a previously successful group fails, the next motion poll uses the base request. The bridge retries the extended group on its next eligible page poll after at least five seconds. A valid reply restores normal polling. A failed first request or a failed retry disables that extension until BLE reconnects. No extra round trip is scheduled. An unknown clutch byte in a valid reply clears the indication and polling continues.

## Air spring advisory

ESP 1.3.20 sends the optional `airlow` mask in CMD1 to MMI 1.6.2. It uses the existing `2BB0`–`2BB3` request in the suspension polling slot. The corner values are the controller's **last reported** pressures. Repeated reads may return the same stored measurements. A long wait between polls is possible. This advisory does not detect a leak, determine the health of a component or replace the car's warnings.

| Bit value | Corner |
| --- | --- |
| 1 | Front left (FL) |
| 2 | Front right (FR) |
| 4 | Rear left (RL) |
| 8 | Rear right (RR) |

- The [monitor](../firmware/audi_crec_esp32c3/crec_fast.h) checks each corner independently. Two consecutive accepted reports at or below 3.0 bar on the same corner activate an amber advisory. A later value at or above 3.5 bar clears it. A difference between sides alone never activates it. These are experimental project thresholds, without manufacturer validation.
- Polls are at least 20 seconds apart. If the group fails, a complete zero snapshot arrives, or the last report expires after 45 seconds, the indication clears. Missing data cannot establish that the pressure recovered.
- `airlow=4` displays `AIR RL LOW` in place of trip distance. Multiple bits identify an axle, two corners, or a general multi-corner warning. A cleared mask is sent as `airlow=-` or omitted from a full snapshot. Other alerts take priority, including reservoir pressure alerts. There is no new DTC query, fault-code display or controller write.

### Reservoir messages in 1.6.4

The receiver keeps the existing project thresholds for the reservoir. Values at or below 10.0 bar remain red, and readings above 10.0 through 11.0 bar remain amber. `TANK LOW!` and `TANK LOW` distinguish this pressure from the four air springs. Critical engine and transmission alerts take priority.

With two consecutive pressure measurements, a rise of at least 0.3 bar while still low shows `TANK RISING`. A drop coinciding with a confirmed rise to 4/5 or 5/5 at rest can show the pressure itself, for example `TANK 6.9 bar`. Neither indication changes the warning colour. Context expires after 20 seconds at most and resets on link loss. A repeated old sample cannot extend it. The display does not determine the cause or replace factory warnings.

### Startup evidence in 1.6.4

Before confirmation can clear failure markers, the app writes one `BOOT1` line to the existing rotating probe log. It records flags and a clock category only. A previous unconfirmed start can also result from an interruption. A missing record cannot establish the cause. Keep logs private.

## Live values

| Keys | Wire units | Bridge expiry |
| --- | --- | ---: |
| `rpm`, `spd` | rpm, km/h | 3 s |
| `lam`, `lam2`, `lreq` | B1, B2 and commanded lambda × 1000 | 3 s |
| `breq` | commanded gauge pressure, 0.01 bar | 3 s |
| `bst`, `bstc` | 0.1 bar, 0.01 bar | 3 s |
| `prog` | transmission program (optional) | 3 s |
| `rail`, `knk`, `k1` … `k6` | bar, 0.1° per correction | 4 s |
| `iat`, `iat2`, `fuel` | °C, °C, 0.1 L/h | 8 s |
| `oil`, `cool` | °C | 15 s |
| `gbx`, `tcu` | °C, transmission fluid and controller respectively | 22 s |
| `volt` | 0.01 V | 25 s |
| `diff`, `airp` | °C, 0.1 bar | 40 s |
| `airt` | °C | 50 s |

See [profile definitions](../firmware/audi_crec_esp32c3/crec_fast.h) and [signal encoding](../firmware/audi_crec_esp32c3/crec_protocol.h) for the implementation.

### Comparing drive programs on a stationary vehicle

[`tools/drive_program.py`](../tools/drive_program.py) is a host diagnostic helper. Its `capture(query, label)` function expects a synchronous ELM query callable with echo and headers off, addressed to the transmission controller (7E1 / 7E9). It only reads a fixed set of previously observed short responses. An invalid or nonzero speed sample aborts the capture. These spot checks cannot guarantee that the car is stationary.

Use a separate operator to label each complete capture from the factory cluster. Keep the vehicle secured and discard any sample that spans a change. `candidates(records)` looks for stable codes through repeated D/S alternations and a P control. Include the other supported states as negative controls. Check results in a second session and against a named diagnostic channel before integrating any signal. Profiles, selector position, gear number and the active shift program can differ.
