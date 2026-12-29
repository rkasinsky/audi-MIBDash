#!/usr/bin/env python3
"""Offline CREC scheduling checks and optional ESP-to-Java virtual-time run."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
BOARD = ROOT / "firmware/audi_crec_esp32c3"
MMI = ROOT / "upstream/MIBDash/mmi"
SIM = MMI / "sim/out/MIBDash_Symulator"
SCENARIOS = ("normal", "airFlags", "airReject", "plainTrace", "airExpired", "scroll", "noInputs", "inputTemp", "inputReject", "inputRetry", "inputLost", "inputPartial", "inputDelay", "latePrompt", "headerRetry", "headerStuck", "noPrompt", "partial", "reject", "recover", "repeated", "stress", "slow", "fallback", "disconnect", "obd", "obdPartial", "obd4g", "cdud", "cdudTrace", "cdudPartial", "cdud4g")
COLUMNS = "page case seconds polls max_tick late restore reconnect force drops timeouts drive largest".split()
SIGNALS = "cmd motion oil knock atf diff tcu air level lambda clutch trip".split()
for signal in SIGNALS:
    COLUMNS.extend(signal + "_" + field for field in "n median p95 max over1s expired".split())
COLUMNS.extend(["diff_queries", "drive_queries"])


def compile_polls(temp, sanitizer):
    # Keep the running production functions intact. Only the clock, BLE and
    # transport boundary are mocked. Fail loudly if a boundary moves.
    sketch = (BOARD / "audi_crec_esp32c3.ino").read_text()
    bounds = [
        ("static constexpr uint32_t BARO_MAX_AGE_MS", "static constexpr uint32_t PORTAL_TIMEOUT_MS"),
        ("enum PollSlot", "static bool gTraceEnabled"),
        ("static void resetPollTimers()", "// ---- NVS Config"),
        ("static bool exchangeAtOk(", "static bool isVLinkerDevice("),
        ("static void flushMmiFrames(uint32_t expectedGen) {", "void setup()"),
    ]
    chunks = []
    for start, end in bounds:
        offset = sketch.index(start)
        chunks.append(sketch[offset:sketch.index(end, offset)])
    (temp / "sched.inc").write_text("\n".join(chunks))
    binary = temp / "poll"
    flags = ["-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"] if sanitizer else ["-O2"]
    subprocess.run(["c++", "-std=c++17", *flags, "-Wall", "-Wextra", "-Werror",
                    "-I", BOARD, "-I", temp, ROOT / "firmware/tests/polling.cpp",
                    "-o", binary], check=True)
    return binary


def simulate(binary, page, mode, seconds, args, output=None):
    cmd = [binary, str(page), mode, str(seconds), str(args.seed), str(args.group_ms)]
    if args.timings:
        cmd.append(args.timings)
    env = os.environ.copy()
    env.pop("WIRE", None)
    if output:
        env["WIRE"] = str(output)
    values = subprocess.check_output(cmd, text=True, env=env).strip().split(",")
    row = dict(zip(COLUMNS, values, strict=True))
    print(f"{mode:11} page={page} commands={row['polls']} motion_ms p50={row['motion_median']} "
          f"p95={row['motion_p95']} max={row['motion_max']} max_tick={row['max_tick']} "
          f"reconnect={row['reconnect']} drops={row['drops']} packet_max={row['largest']}", flush=True)


def replay(temp, captures):
    # The real parser and renderer use a virtual clock in disposable sources.
    # Do not touch the deployment JAR or read user settings and logs.
    java = []
    for name in ("Screen", "Obd", "Trip"):
        path = temp / (name + ".java")
        src = (MMI / "src/local/mibdash" / path.name).read_text()
        if "System.currentTimeMillis()" not in src:
            raise ValueError("Clock dependency changed in " + name)
        path.write_text(src.replace("System.currentTimeMillis()", "BenchTime.now"))
        java.append(path)
    cp = os.pathsep.join(map(str, (temp, MMI / "build/ClusterMapProbe.jar", SIM / "MIBDash_Symulator.jar")))
    data = Path("mnt/persist/mibdash")
    (temp / data).mkdir(parents=True)
    (temp / "tmp").mkdir()
    for asset in ("font.bin", "skin0.yuv.gz", "skin1.yuv.gz", "skin2.yuv.gz"):
        shutil.copyfile(SIM / "dane" / data / asset, temp / data / asset)
    subprocess.run(["javac", "-encoding", "UTF-8", "-cp", cp, "-d", temp, *java,
                    ROOT / "tools/soak/Soak.java"], check=True)
    for mode, wire in captures.items():
        subprocess.run(["java", "-Xms24m", "-Xmx48m", "-ea", "-Xverify:all",
                        "-Djava.awt.headless=true", "-Dmibdash.root=" + str(temp),
                        "-cp", cp, "local.mibdash.Soak", wire, mode], check=True)


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--hours", type=int, default=1, help="Virtual hours per profile (1–24)")
    cli.add_argument("--group-ms", type=int, default=245, help="Modelled group latency, +/-50 ms")
    cli.add_argument("--seed", type=int, default=492)
    cli.add_argument("--timings", type=Path, help="Optional local two-column command and duration (ms) file")
    cli.add_argument("--mmi", action="store_true", help="Also stream simulated packets to a built simulator")
    cli.add_argument("--sanitize", action="store_true", help="Enable ASan and UBSan")
    args = cli.parse_args()
    if not 1 <= args.hours <= 24 or not 100 <= args.group_ms <= 1000:
        cli.error("Use 1–24 hours and 100–1000 ms")
    seconds = args.hours * 3600
    with tempfile.TemporaryDirectory() as tmp:
        temp = Path(tmp)
        binary = compile_polls(temp, args.sanitize)
        for page in range(6):
            simulate(binary, page, "normal", seconds, args)
        captures = {}
        for mode in SCENARIOS:
            if args.mmi and mode.startswith(("obd", "cdud")):
                captures[mode] = temp / mode
            simulate(binary, 6, mode, seconds, args, captures.get(mode))
        if args.mmi:
            captures["soak"] = temp / "stream"
            simulate(binary, 6, "soak", seconds, args, captures["soak"])
            replay(temp, captures)


if __name__ == "__main__":
    main()
