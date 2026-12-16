"""Summarize a local BT2 report without printing raw logs or identifiers."""

from argparse import ArgumentParser
from pathlib import Path
import re
from statistics import mean

PROCESSES = ("j9", "stream-player", "btstack", "bluetooth", "connectionmanager")


def seconds(value):
    match = re.fullmatch(r"(?:(\d+)h)?(?:(\d+)m)?(\d+(?:\.\d+)?)s?", value)
    if not match:
        raise ValueError("Unsupported pidin CPU time")
    hours, minutes, sec = match.groups()
    return int(hours or 0) * 3600 + int(minutes or 0) * 60 + float(sec)


def loads(text):
    """Approximate percent of one CPU per nominal three-second interval."""
    samples = []
    lines = text.strip().splitlines()
    if not lines or lines[-1] != "END CREC BT2":
        raise ValueError("Incomplete BT2 report")
    for line in lines:
        if line.startswith("SAMPLE "):
            if line != f"SAMPLE {len(samples)}":
                raise ValueError("Invalid sample order")
            samples.append({})
        elif line.startswith("cpu "):
            _, name, pid, user, system = line.split()
            if name not in PROCESSES:
                continue
            if not samples or name in samples[-1]:
                raise ValueError("Ambiguous process sample")
            samples[-1][name] = (pid, seconds(user) + seconds(system))
    if len(samples) != 5:
        raise ValueError("Expected five samples")
    for name in PROCESSES:
        if not all(name in s for s in samples):
            continue
        ids, cpu = zip(*(s[name] for s in samples))
        if len(set(ids)) != 1:
            continue
        deltas = [y - x for x, y in zip(cpu, cpu[1:])]
        if min(deltas) < 0:
            raise ValueError("CPU counter went backwards")
        yield name, [100 * d / 3 for d in deltas]


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("report", type=Path)
    args = parser.parse_args()
    for process, values in loads(args.report.read_text()):
        print(f"{process}   mean {mean(values):.2f}%   peak interval {max(values):.2f}%")
