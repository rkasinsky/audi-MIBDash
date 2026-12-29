"""Extract only the CDUD measurement fields from a saved USB TRACE."""
import argparse
from pathlib import Path
import re

QUERIES = frozenset("010C 010D 0105 0142 010F 22111A 2211BE 221169 010B 0133 22113D".split())
ROW = re.compile(
    r"\[CDUD\] ms=(\d{1,10}) q=([0-9A-F]{4,6}) "
    r"(?:raw=([0-9A-F]{2}(?:[0-9A-F]{2})?) value=(-?\d{1,10}) result=(sent|trace|rejected)"
    r"|result=(unavailable))\s*$", re.ASCII
)


def extract(lines):
    for line in lines:
        m = ROW.search(line)
        if m and m[2] in QUERIES:
            yield m[0].rstrip()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    args = parser.parse_args()
    count = 0
    with args.log.open(encoding="utf-8", errors="replace") as stream:
        for count, row in enumerate(extract(stream), 1):
            print(row)
    if count == 0:
        parser.error("No CDUD rows. Check the profile and start TRACE after leaving setup.")
