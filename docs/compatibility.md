[Overview](../README.md) · [Installation](../INSTALL.md) · [Build](build.md) · [Telemetry](protocol.md)

# Compatibility

The reference setup uses the colour instrument cluster’s NAV window. Check the entire signal path before ordering hardware. A compatible adapter alone does not establish MMI or ECU support.

| Component | Reference configuration | Scope |
| --- | --- | --- |
| Head unit | Harman MIB2 High on the Audi C7.5 platform | One A6 configuration field-tested. Other software trains and A7 variants require verification. |
| Instrument cluster | Colour display with the NAV map view | The cluster draws the native street label separately. Other layouts may crop the footer. |
| Engine | 3.0 TFSI CREC, Simos 16 | Grouped UDS reads tested. Different engines may use different identifiers, units or addressing. |
| Transmission | S tronic DL501 | Oil temperature depends on the responding controller. |
| Optional controllers | Sport differential and air suspension | Values require the corresponding hardware. Unavailable readings may show dashes. |
| OBD adapter | Vgate vLinker MC+ using BLE | Tested with a single active client. Similar names do not guarantee the same GATT services. |
| Bridge | Nologo ESP32-C3 Super Mini, 4 MB | USB CDC, BLE and 2.4 GHz Wi-Fi. See the [board configuration](build.md#esp32-c3-bridge). |
| MMI connection | Local Wi-Fi hotspot and UDP | Direct serial Bluetooth access from MMI remains unverified. |

## What has been verified

- **On the bench** · C++ protocol tests, the portal UI, J9 bytecode checks and 20 Java simulator suites. The gallery shows the application frame without the car’s own overlays.
- **In a vehicle** · ECU telemetry through the ESP32-C3, all five polling profiles, steering wheel page changes and the raised footer. The 1.6.1 receiver and 1.3.19 bridge exchanged telemetry. The 1.3.21 bridge received both clutch states in a combined query on one CREC. The 1.3.22 bridge received a START page request from the MMI. Automatic retry after a failed query has been tested in simulation. Confirm the clutch indication, suspension transitions and pressure advisory on your hardware.
- **Outside this release** · Factory firmware, boot changes, an SD installer and CarPlay integration patches. Compiling the JAR does not add these components.

## Troubleshooting

| Symptom | First check |
| --- | --- |
| START shows NO OBD DATA | No initial link for two minutes. Check ESP power, Wi-Fi, BLE and UDP confirmation using STATUS. A previously connected session shows NO LINK instead. |
| The ESP connects but NAV has no MIBDash menu | [Verify the MMI application](../INSTALL.md#start-here) separately. |
| The portal opens, but RPM shows a dash | Check BLE status and whether another client is holding the adapter. |
| The bridge has BLE and no Wi-Fi | Verify the 2.4 GHz hotspot settings using the setup portal. |
| The screen shows NO LINK | Inspect the bridge status for MMI port confirmation and check the local UDP path. |
| The trip average shows dashes | Wait for sufficient distance and valid fuel coverage. See [trip totals](protocol.md#messages). |
| A gauge updates more slowly than expected | Compare fresh samples with the [target periods](protocol.md#polling-intervals). A repeated snapshot does not represent a new measurement. |
| CL or CLUTCH stays blank | Check for a rejected extended request in USB TRACE. Only 00 and 01 produce a value. |
| LVL is unavailable | Check the height window and data age. The bridge does not assume a height from reservoir pressure. |
| AIR RL LOW appears | See the [pressure advisory](protocol.md#air-spring-advisory) and verify actual pressure separately. |

When reporting a result, include the platform family and test type. Leave out identifiers, photos of the vehicle and raw logs. See [contributing](../CONTRIBUTING.md).
