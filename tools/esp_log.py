"""Validate CREC1–CREC4 Save logs captures and export CSV with source DIDs."""

import argparse
import csv
from pathlib import Path
import re
import sys

if __package__:
    from . import ride_log
else:
    import ride_log

# Column order follows crec_history.h. Ages are measured at the sample, not export.
COLUMNS = ("spd", "rpm", "gbx", "tcu", "oil", "cool", "fuel", "knk", "bstc", "rail")
NAMES = ("speed_kmh", "rpm", "gbx_c", "tcu_c", "oil_c", "coolant_c",
         "fuel_lph", "knock_deg", "boost_bar", "rail_bar")
DIVISORS = (1, 1, 1, 1, 1, 1, 10, 10, 100, 1)
TTL = (3000, 3000, 22000, 22000, 15000, 15000, 8000, 4000, 3000, 4000)
PAGES = ("BACKGROUND", "SPORT", "HIGHWAY", "TEMPS", "STAGE 2", "START")
HEADER = "[ms,page,flags] value@age_ms " + ",".join(COLUMNS)
MAX_BYTES = 65536


def decode(raw):
    """Reject partial files before emitting any rows. Preserve actual time gaps."""
    if raw.startswith(b"[RIDE1]"):
        _, raw = ride_log.split_export(raw)
    if raw.startswith(b"[ESP] error=") or not raw.strip():
        raise ValueError("ESP history unavailable. Use tools/ride_log.py for RIDE1 exports.")
    if len(raw) > MAX_BYTES or not raw.endswith(b"\n"):
        raise ValueError("oversized or truncated file")
    lines = raw.decode("ascii").splitlines()
    head = re.fullmatch(r"\[(CREC[1234])\] rows=(\d{1,3}) " + re.escape(HEADER) + r"(,drive(?:,inputs)?)?", lines[0])
    if not head or head[3] != {"CREC3": ",drive", "CREC4": ",drive,inputs"}.get(head[1]):
        raise ValueError("invalid CREC history header (check ESP firmware and Wi-Fi)")
    dids = ("0x1021", "0x2104") if head[1] == "CREC1" else ("0x2104", "0x0301")
    count = int(head[2])
    if count > 420 or len(lines) != count + 2 or lines[-1] != f"[END] rows={count}":
        raise ValueError("incomplete export or inconsistent row count")
    rows = []
    previous = None
    elapsed = 0
    for i, line in enumerate(lines[1:-1], 2):
        prefix = re.fullmatch(r"\[(\d{1,10}),([0-5]),([0-7])\] (.+)", line)
        if not prefix:
            raise ValueError(f"line {i}: invalid prefix")
        ms, page, flags = map(int, prefix.groups()[:3])
        fields = prefix[4].split(",")
        if head[1] == "CREC4" and len(fields) != len(COLUMNS) + 2:
            raise ValueError(f"line {i}: invalid CREC4 field count")
        inputs = fields.pop() if head[1] == "CREC4" else "-"
        drive = fields.pop() if head[1] in ("CREC3", "CREC4") else "-"
        if drive != "-" and (not flags & 1 or not re.fullmatch("[0246][012][012]", drive)):
            raise ValueError(f"line {i}: invalid drive observation")
        if ms >= 2**32 or len(fields) != len(COLUMNS) or (flags & 4 and not flags & 2):
            raise ValueError(f"line {i}: invalid metadata")
        if previous is not None:
            delta = (ms - previous) % 2**32
            elapsed += delta
            if not delta or elapsed >= 420000:
                raise ValueError(f"line {i}: unordered or out-of-window time")
        previous = ms
        row = [elapsed, ms, PAGES[page], flags & 1, (flags >> 1) & 1, (flags >> 2) & 1]
        for k, item in enumerate(fields):
            if item == "-":
                row.extend(("", ""))
                continue
            match = re.fullmatch(r"(-?\d{1,5})@(\d{1,5})", item)
            if not match or not flags & 1:
                raise ValueError(f"line {i}: invalid {COLUMNS[k]}")
            value, age = map(int, match.groups())
            if not -32768 <= value <= 32767 or age > TTL[k]:
                raise ValueError(f"line {i}: invalid or stale {COLUMNS[k]}")
            row.extend((value if DIVISORS[k] == 1 else value / DIVISORS[k], age))
        # A program byte of zero also occurs in P, R, N and Efficiency.
        # Retain all three raw nibbles for re-analysis of transitions.
        if drive == "-":
            row.extend(("", "", "", ""))
        else:
            state = {"0": "P", "2": "R", "4": "N"}.get(drive[0])
            if state is None:
                state = {"600": "D", "611": "S", "612": "M", "622": "M",
                         "620": "E"}.get(drive, "")
            row.extend((state, *drive))
        row.extend(dids)
        if head[1] == "CREC4":
            if inputs == "-":
                row.extend(("", "", ""))
            else:
                pair = re.fullmatch(r"([0-9A-F]{2})([0-9A-F]{2})@(\d{1,4})", inputs)
                if not pair or not flags & 1 or int(pair[3]) > 3000:
                    raise ValueError(f"line {i}: invalid or stale pedal/throttle pair")
                row.extend(round(int(byte, 16) * 100 / 255, 2) for byte in pair.groups()[:2])
                row.append(int(pair[3]))
        rows.append(row)
    return rows


def write_csv(rows, stream):
    writer = csv.writer(stream, lineterminator="\n")
    header = ["elapsed_ms", "uptime_ms", "page", "ble", "wifi", "mmi_port_confirmed"]
    for name, key in zip(NAMES, COLUMNS):
        header.extend((name, key + "_age_ms"))
    header.extend(("drive", "selector_210e", "profile_1035", "program_103b", "gbx_did", "tcu_did"))
    if rows and len(rows[0]) > len(header):
        header.extend(("pedal_d_pct", "throttle_pct", "inputs_age_ms"))
    writer.writerow(header)
    writer.writerows(rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    args = parser.parse_args()
    try:
        with args.log.open("rb") as stream:
            rows = decode(stream.read(ride_log.MAX_BYTES + 1))
    except (OSError, ValueError) as error:
        parser.error(str(error))
    write_csv(rows, sys.stdout)


if __name__ == "__main__":
    main()
