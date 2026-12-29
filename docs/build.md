> **[CDUD test instructions](../CDUD.md)** · On this test branch the ESP bridge is 1.3.30-cdud1. Keep the existing MMI installation.

[Overview](../README.md) · [Installation](../INSTALL.md) · [Protocol](protocol.md) · [Сборка на русском](build.ru.md)

# Build and test

Run commands from the root of a clean checkout on macOS or Linux. The ESP bridge and MMI application build independently. Only the optional flash command writes to hardware.

## Start with both sources

Flashing the ESP32-C3 does not install software on the MMI. Use one checkout for both components. Start with Git, Bash, JDK 17, a C++17 compiler, Node.js 18+ and Python 3.10+.

```sh
git clone --branch test/cdud https://github.com/rkasinsky/audi-MIBDash.git
cd audi-MIBDash
git rev-parse --short HEAD
java -version
javac -version
```

Save the commit ID with your build. Corner pressure messages require MIBDash 1.6.2 or newer with ESP 1.3.20. The clutch field is also understood by MIBDash 1.6.1.

## Desktop checks

Install a C++17 compiler, Bash, Node.js 18+ and Python 3.10+. No Python packages are needed.

```sh
./tools/check.sh
```

This runs the C++ parser and telemetry tests, exercises the JavaScript embedded in the setup portal, tests the BT2 report parser and checks shell syntax. The tests use local fixtures and open no connection to the car.

## MMI application

Use Git and **JDK 17**. Both `java` and `javac` must be on PATH.

```sh
./tools/build-mmi.sh
```

The script fetches [MIBDash ae48d86](https://github.com/L0r3kp/MIBDash/tree/ae48d86153704f53910bdff5484cee1267a16699) into `upstream/MIBDash`, checks and applies [the patch](../patches/crec-allroad.patch), then runs the upstream J9 build. An existing checkout is left untouched. To rebuild an already patched tree, run `sh upstream/MIBDash/mmi/build.sh`.

The output is `upstream/MIBDash/mmi/build/ClusterMapProbe.jar`. The upstream build checks class-file version 46 and disallowed bytecode. The default build omits optional CarDiag listeners. Verify the application entry in the built JAR.

```sh
jar tf upstream/MIBDash/mmi/build/ClusterMapProbe.jar | grep 'local/mibdash/Screen.class'
```

If you update the patch, use a fresh checkout. Pulling this repository leaves an existing nested MIBDash checkout unchanged.

The patch includes selected start-up and navigation fixes from [upstream 1.0.1](https://github.com/L0r3kp/MIBDash/releases/tag/MIBDash-1.0.1). Apply it to the pinned revision above. The upstream release and this project have independent version numbers.

### Installation boundary

Use the [installation guide](../INSTALL.md) to identify the correct package, check the result and plan a rollback.

Copying the JAR onto an SD card will not install MIBDash. The JAR contains the application. Installation also requires compatible display assets, a deployment method and a rollback plan specific to the head unit. The [pinned upstream project](https://github.com/L0r3kp/MIBDash/tree/ae48d86153704f53910bdff5484cee1267a16699) lists **MHI2_ER_AU57x_K3663_1 only** for its own installer. Match the exact software train before considering any package. An MMI application version alone cannot establish compatibility. See the [upstream manual](https://github.com/L0r3kp/MIBDash/blob/ae48d86153704f53910bdff5484cee1267a16699/INSTRUKCJA.md) and [asset requirements](https://github.com/L0r3kp/MIBDash/blob/ae48d86153704f53910bdff5484cee1267a16699/THIRD_PARTY.md). No factory image, SD installer, boot changes or CarPlay modification are distributed here.

## Simulator

The simulator needs `zip` and four assets from a compatible MIBDash simulator distribution or your own asset build. Point `P6` at the directory containing `font.bin`, `skin0.yuv.gz`, `skin1.yuv.gz` and `skin2.yuv.gz`. These assets are separate from the Git checkout.

After the MMI build, run the following with your own asset path.

```sh
P6=/path/to/simulator/dane/mnt/persist/mibdash ./tools/test-mmi.sh
```

This builds the simulator, then runs the Java tests with disposable settings. The UDP test uses loopback port 19841. Close any other simulator instance first. The upstream simulator build replaces its own `sim/build` and `sim/out` directories, so keep the input assets elsewhere.

To regenerate the five views and an air pressure warning example in `docs/screens/` from synthetic values, run `./tools/preview/render.sh`. The renderer copies only the font and skins to a temporary directory. It reads no trip logs.

To rebuild the README tour, install FFmpeg and run `./tools/preview/tour.sh` after the simulator tests. The script captures five simulated pages and their transitions, adds illustrated dials and writes both GIFs and a still frame for reduced motion. It uses synthetic data only.

### Offline endurance tests

Run `python3 tools/test-soak.py` to exercise the actual ESP polling functions against synthetic adapter responses. Each profile runs for one virtual hour by default. The test covers counter rollover, page changes, incomplete groups, single-request fallback, slow responses, timeouts and BLE reconnections. Use `--sanitize` with a compiler supporting ASan and UBSan.

After building the simulator, add `--mmi` to feed synthetic CMD1 and TRIP1 packets to disposable copies of the receiver and renderer with a virtual clock. Wi-Fi loss is simulated by dropping packets. For a longer run, use `python3 tools/test-soak.py --hours 24 --mmi`. The default response times and group support are model assumptions. Real-world latency and hardware stability require a vehicle test. No board or network connection is used.

## ESP32-C3 bridge

The tested board is the Nologo ESP32-C3 Super Mini with 4 MB flash, USB CDC and the `huge_app` partition scheme. Use Arduino CLI with the Espressif board index configured. The build was tested with core 3.3.5.

```sh
arduino-cli core install esp32:esp32@3.3.5 --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
./firmware/audi_crec_esp32c3/build.sh
```

The application image is `firmware/audi_crec_esp32c3/build/audi_crec_esp32c3.ino.bin`. For a local board, confirm the serial port with `arduino-cli board list`. The following optional command rebuilds and writes the image. Replace the example port with your board’s port.

```sh
./firmware/audi_crec_esp32c3/flash.sh /dev/ttyACM0
```

### First connection

1. Open USB serial at 115200 baud. A board with no stored Wi-Fi network starts the setup portal. To reopen it, hold BOOT for three seconds **after** startup.
2. Join `AudiCREC-Setup` using the password shown over USB. Open `http://192.168.4.1/`. The portal shows BLE state and live RPM when an adapter responds.
3. Enter the 2.4 GHz MMI hotspot credentials. Leave the adapter address empty for automatic discovery. Save, then wait for the bridge to restart.
4. Use the serial command `STATUS` to check Wi-Fi, BLE and MMI port confirmation separately. A connected adapter does not guarantee that the MMI is receiving packets.

Use a trusted hotspot. The telemetry protocol does not encrypt or authenticate packets independently of Wi-Fi. Keep the USB output private. A local [secrets.h example](../firmware/audi_crec_esp32c3/secrets.h.example) is provided for development. Credentials compiled into a build remain in its binary.
