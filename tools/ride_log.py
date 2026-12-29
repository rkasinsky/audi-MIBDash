"""Read the local MMI history from one GEM Save logs export (MIBDash CREC 1.6.6+)."""
import argparse
import csv
from pathlib import Path
import re
import sys

MAX_BYTES = 1024 * 1024
COLUMNS = (
    "speed_kmh", "rpm", "oil_c", "coolant_c", "atf_c", "tcu_c", "diff_c",
    "iat1_c", "iat2_c", "boost_bar", "rail_bar", "lambda1", "lambda2",
    "lambda_target", "voltage_v", "display_fuel_lph", "tank_bar", "compressor_c",
    "level", "clutch", "air_low_mask", "peak_ms", "peak_knock_deg", "peak_speed_kmh",
    "peak_rpm", "k1_deg", "k2_deg", "k3_deg", "k4_deg", "k5_deg", "k6_deg",
)
SCALE = (1, 1, 1, 1, 1, 1, 1, 1, 1, 100, 1, 1000, 1000, 1000, 100, 10, 10, 1,
         1, 1, 1, 1, 10, 1, 1, 10, 10, 10, 10, 10, 10)


def split_export(raw):
    """Validate the MMI section independently of the optional ESP response."""
    if len(raw) > MAX_BYTES:
        raise ValueError("oversized export")
    raw = raw.replace(b"\r\n", b"\n")
    header, _, payload = raw.partition(b"\n")
    m = re.fullmatch(rb"\[RIDE1\] rows=(\d{1,4}) period_ms=5000", header)
    if not m or int(m[1]) > 2880:
        raise ValueError("missing RIDE1 header or invalid row count")
    count = int(m[1])
    parts = payload.split(b"\n", count + 1)
    if len(parts) != count + 2 or parts[-2] != b"[RIDEEND] rows=" + m[1]:
        raise ValueError("truncated MMI log or mismatched trailer")
    rows = []
    prev_time = prev_segment = -1
    for i, line in enumerate(parts[:count], 2):
        match = re.fullmatch(rb"\[(\d{1,10}),(\d{1,10})\] ([-\d,]+)", line)
        if not match:
            raise ValueError(f"line {i}: invalid sample")
        ms, segment = int(match[1]), int(match[2])
        if (not 0 < segment <= 2147483647 or not prev_time <= ms <= 2147483647 or
                segment < prev_segment or (segment == prev_segment and ms//5000 == prev_time//5000)):
            raise ValueError(f"line {i}: inconsistent time or segment")
        fields = match[3].split(b",")
        if len(fields) != len(COLUMNS):
            raise ValueError(f"line {i}: invalid field count")
        row = []
        for name, div, field in zip(COLUMNS, SCALE, fields, strict=True):
            if field == b"-":
                row.append("")
                continue
            if not re.fullmatch(rb"-?\d{1,5}", field) or not -32767 <= int(field) <= 32767:
                raise ValueError(f"line {i}: invalid {name}")
            row.append(int(field) if div == 1 else int(field) / div)
        if row[21] == "":
            if any(x != "" for x in row[22:]):
                raise ValueError(f"line {i}: missing peak time")
        else:
            if not 0 <= row[21] <= ms % 5000:
                raise ValueError(f"line {i}: inconsistent peak time")
            row[21] += ms // 5000 * 5000
            if any(x == "" or x > 0 for x in row[25:]) or min(row[25:]) != row[22]:
                raise ValueError(f"line {i}: inconsistent peak corrections")
        rows.append([ms, segment, *row])
        prev_time, prev_segment = ms, segment
    return rows, parts[-1]


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("log", type=Path)
    args = cli.parse_args()
    try:
        with args.log.open("rb") as f:
            rows, _ = split_export(f.read(MAX_BYTES + 1))
    except (ValueError, OSError) as exc:
        cli.error(str(exc))
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(["elapsed_ms", "segment", *COLUMNS])
    writer.writerows(rows)


if __name__ == "__main__":
    main()
