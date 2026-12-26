[Overview](README.md) · **[Установка на русском](docs/install.ru.md)** · [Build from source](docs/build.md) · [Hardware](docs/compatibility.md)

# Installing MIBDash CREC

**Flashing the ESP32-C3 alone will not add a menu to the cluster.** MIBDash runs on the MMI and draws the screens in NAV. The ESP32-C3 reads the car through a vLinker MC+ and sends telemetry over Wi-Fi. You can check whether the menu opens before connecting the bridge.

This repository supplies the [MMI source patch](patches/crec-allroad.patch), [ESP firmware source](firmware/audi_crec_esp32c3/) and build tools. Obtain a compatible MMI deployment package separately. No ready-to-install SD card, Audi firmware or CarPlay modification is included.

## Start here

| What you have | Next step |
| --- | --- |
| A green engineering menu (GEM), but no MIBDash | Check the exact MMI software train, then follow [First installation](#first-installation). GEM access alone is insufficient. |
| MIBDash already opens in NAV | Record its version and original installation method. See [Updating MIBDash](#updating-mibdash). |
| The CREC screens open with dashes or NO LINK | Go to [Connect the bridge](#connect-the-bridge) before reinstalling anything. |
| An unknown train or a package intended for a different unit | Stop before writing. Confirm compatibility with the package maintainer. |

### Before you write anything

1. Park the car. Use stable power for the entire update and restart. Keep the media in place until the installer finishes.
2. Copy the **full software train and MU version** from MMI version information. The car model, model year and GEM version alone cannot identify a compatible installer.
3. Check the [hardware matrix](docs/compatibility.md). The reference setup uses Harman MIB2 High, the colour cluster with the NAV map, a CREC engine, an ESP32-C3 Super Mini and vLinker MC+. Optional sensors depend on the equipment.
4. Keep your previous package, settings, backups and recovery instructions off the installation card. Know how to restore the old application or remove a first installation before starting.

| MMI software | What is documented |
| --- | --- |
| `MHI2_ER_AU57x_K3663_1` | The [pinned upstream installer][manual] lists this train. That describes its package. The original release does not contain this fork's CREC changes. |
| `MHI2_ER_AU57x_P3634` · MU 0910 | A separate update card was used with an existing CREC installation. Its GEM actions are specific to that card. There is no public first-install package for this train here. |
| Anything else | This project has no verified installation procedure for it. Do not reuse a package based on a partial name match. |

## First installation

### 1. Build the application and identify the package

Follow the [clean build guide](docs/build.md#mmi-application). The output is `upstream/MIBDash/mmi/build/ClusterMapProbe.jar`. The JAR contains the application only. Double-clicking it, copying it to the root of an SD card or connecting an ESP will not install it.

The deployment package must support **both your exact train and the CREC application**. If you are assembling it from source, the pinned upstream tree contains its [packaging script][builder] and [external asset list][assets]. The packager expects the built JAR, `font.bin`, three skin files, `stream-player` and `libdmdt_flush.so`. The application is named `MIBDash.jar` inside the package. Use a package prepared for your build with its own integrity checks and recovery procedure. Do not substitute files on a finished card.

**Only have the repository and a JAR?** You still need a compatible package. A stock upstream download alone will not reproduce the CREC screens.

If you prepared a card from your own build, compare its application with the build output before use. From the repository root, replace `/path/to/card` with the card root.

```sh
cmp upstream/MIBDash/mmi/build/ClusterMapProbe.jar /path/to/card/MIBDash/files/MIBDash.jar
```

A successful comparison is silent. It verifies only that these two files match. It cannot establish package integrity or head unit compatibility.

### 2. Install a compatible package

The following applies only to a package following the [upstream K3663_1 procedure][manual]. Use the instructions supplied with that exact package. **Skip these steps on P3634.**

1. Extract the complete package to an empty FAT32 card. Check the layout at its root, without an extra enclosing directory.

   ```text
   SD1/
   ├── metainfo2.txt
   └── MIBDash/
       ├── files/MIBDash.jar
       ├── final/
       └── GEM/
   ```

2. Insert the card in SD1. On the documented C7 FL controls, hold the upper-left key by the rotary knob and BACK to open the red engineering menu (REM). Select **Software update → Update → SD1 → MIBDash**. If the item is missing or the package rejects the unit, stop.
3. Wait for **OK** in the module list. Choose **Continue**, then cancel the search for further updates. After the MMI has fully started, the upstream guide calls for holding MENU, the centre knob and the upper-right key together until the screen goes dark.
4. Check `MIBDash/install_result.txt` on the card. The [pinned installer][result] writes `MIBDASH_INSTALL_OK` and then `DONE` or `GOTOWE` on success. Keep the entire `MIBDash_backup/` folder, including the first numbered backup.
5. Verify the application in NAV before working on telemetry. An upstream menu without the five CREC views is a reason to check which JAR was packaged.

## Updating MIBDash

Use the update path supplied with your existing installation. Record the installed version, intended new version and restore target. For the upstream package, follow its documented update procedure. For a compatible **update-only** card that actually provides **Check only / Install / Restore** in GEM, use the following sequence.

1. Run **Check only**. Confirm the supported train, installed application and target version. Stop if a check fails or the restore target is missing.
2. Select **Install** for the intended application version. Wait for an explicit success message, then restart as directed.
3. Verify NAV and retain the card that contains the matching restore action. Do not use a card for a different version pair.

The GEM entry shown in community screenshots belongs to the update card. It does not appear automatically when the ESP connects. This repository does not ship that card.

## Connect the bridge

1. Follow [ESP build and USB flashing](docs/build.md#esp32-c3-bridge). The upstream **Update MIBDash OBD** option is for a different module. Use USB for this ESP32-C3.
2. Turn on the MMI's 2.4 GHz hotspot. Connect the vLinker MC+ to OBD and close other apps connected to it. Use the [ESP setup portal](docs/build.md#first-connection) to save the hotspot settings.
3. Open USB serial at 115200 baud and send `STATUS`. In this firmware, `ble=1` means the adapter link is up, `wifi=3` means Wi-Fi is connected, and `conf=1` means the MMI confirmed the UDP port. Check live values separately.
4. On the cluster, select **NAV**. If the menu does not start automatically, press the left steering wheel roller. Open the vehicle data view. START is conditional. The regular pages cycle **HIGHWAY → TEMPS → SPORT → STAGE 2**. Hold the roller to return to the map.

### If NAV switches to a compass

While parked, check the factory map and MIBDash before connecting the phone. Connect the phone once and check NAV again. If unplugging it brings the map and dashboard back, record that sequence. Before restarting, check **GEM → MIBDash → Status** and use **Save logs** if available. Keep the logs private. This symptom alone does not establish that the ESP disconnected. See [troubleshooting](docs/compatibility.md#troubleshooting).

## Rollback and removal

| Situation | Action |
| --- | --- |
| A preflight check failed | Keep the original installation. Save the error text and check the train and package versions. |
| A compatible update-only card offers **Restore** | Use the restore action matching your earlier application and verified backup. Wait for confirmation, restart as instructed and verify the previous version. |
| You want to remove an upstream installation | Follow [section 6 of the upstream manual][manual]. In its GEM uninstall menu, arm removal and confirm within 60 seconds. This removes the application. Returning to an older CREC build requires its own rollback path. |
| MMI fails to start normally or the expected recovery option is missing | Stop further writes. Follow the original package's recovery procedure or contact its maintainer. Preserve the backups and boot protection. |

Check the factory NAV view and normal MMI startup after recovery. Keep raw logs, backups, identifiers and credentials private. See [how to report a problem](CONTRIBUTING.md).

[manual]: https://github.com/L0r3kp/MIBDash/blob/ae48d86153704f53910bdff5484cee1267a16699/INSTRUKCJA.md
[builder]: https://github.com/L0r3kp/MIBDash/blob/ae48d86153704f53910bdff5484cee1267a16699/installer/build_sd.sh
[assets]: https://github.com/L0r3kp/MIBDash/blob/ae48d86153704f53910bdff5484cee1267a16699/THIRD_PARTY.md
[result]: https://github.com/L0r3kp/MIBDash/blob/ae48d86153704f53910bdff5484cee1267a16699/installer/sd/update_run.sh
