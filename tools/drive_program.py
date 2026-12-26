"""Stationary DL501 program comparison. No gear selection or ECU writes.

Pass capture() a synchronous ELM query function already bound to 7E1 / 7E9
with headers off. Label each snapshot from the original instrument cluster.
The output of candidates() is evidence for review, never a firmware mapping.
"""

import re

# Previously observed short responses only. No identifier range scans.
ONE_BYTE = """
100F 1025 1026 1027 1028 1029 102B 102C 102D 102E 102F 1030 1034 1035 103A 103B
103C 1050 1051 1053 1054 1055 1058 1059 105D 1102 1103 1107 1108 1109 1115 1116
1117 1118 1119 111A 111B 111C 111D 1132 2108 210B 210C 210E 210F 2112 2113 2114
""".split()
TWO_BYTES = """
1031 1036 103E 1040 1047 1049 1052 1056 1057 105A 105C 105E 1060 1106 1135
1136 1138 2002 2103 2105 2106 2111
""".split()
WIDTH = {**dict.fromkeys(ONE_BYTE, 1), **dict.fromkeys(TWO_BYTES, 2)}
LABELS = frozenset("PRNDSEM")


def read(query, did, size):
    prefix = "62" + did
    raw = query("22" + did).strip().upper().replace(" ", "").replace("\t", "")
    if re.fullmatch(prefix + f"[0-9A-F]{{{2 * size}}}", raw):
        return raw[len(prefix):]
    return None


def stationary(query):
    if read(query, "F40D", 1) != "00":
        raise RuntimeError("Missing or nonzero TCU speed. Discard this capture.")


def capture(query, label, channels=None):
    """Stop instead of recording a partial snapshot if motion is detected."""
    ids = list(WIDTH if channels is None else channels)
    if label not in LABELS or not ids or not set(ids) <= WIDTH.keys():
        raise ValueError("Invalid program or channel list")
    result = {}
    for i, did in enumerate(ids):
        if i % 4 == 0:
            stationary(query)
        result[did] = read(query, did, WIDTH[did])
    stationary(query)
    return {"label": label, "values": result}


def candidates(records, *, require_efficiency=False):
    """Only keep stable, complete signals across D/S alternations and controls."""
    return _candidates(list(records), require_efficiency, forward_only=False)


def _candidates(records, require_efficiency, *, forward_only):
    labels = [r["label"] for r in records]
    if not set(labels) <= LABELS:
        raise ValueError("Unknown selector label")
    # D-S-D-S or S-D-S-D. Repeated reads in just one state are insufficient.
    order = [label for label in labels if label in ("D", "S")]
    if sum(a != b for a, b in zip(order, order[1:])) < 3:
        return {}
    # A drive select profile alone is not proof of E on the cluster.
    # For an efficiency comparison require repeated, separate visits to E.
    if require_efficiency:
        de = [label for label in labels if label in ("D", "E")]
        if sum(a != b for a, b in zip(de, de[1:])) < 3:
            return {}
    if "P" not in labels:
        return {}
    if forward_only:
        records = [r for r in records if r["label"] in ("D", "S", "E", "M")]
    result = {}
    for did, size in WIDTH.items():
        by_label = {}
        for record in records:
            label = record["label"]
            value = record["values"].get(did)
            if not isinstance(value, str) or not re.fullmatch(f"[0-9A-F]{{{2*size}}}", value):
                break
            if by_label.setdefault(label, value) != value:
                break
        else:
            # Exclude signals that indicate only the current ratio or lever position.
            if all(list(by_label.values()).count(by_label[k]) == 1
                   for k in ("D", "S", "E", "M") if k in by_label):
                result[did] = by_label
    return result


def forward_candidates(records, *, selector_did, forward_value, require_efficiency=False):
    """Compare only forward programs after independently checking the selector.

    A program byte may share its default code with Park, Reverse or Neutral.
    Accept that only when the separate selector signal distinguishes them.
    Keep the original D/S alternation and data validity requirements.
    """
    if selector_did not in WIDTH or not isinstance(forward_value, str) or not re.fullmatch(
        f"[0-9A-F]{{{2 * WIDTH[selector_did]}}}", forward_value
    ):
        raise ValueError("Invalid selector channel or value")
    records = list(records)
    for row in records:
        position = row["values"].get(selector_did)
        if not isinstance(position, str) or not re.fullmatch(
            f"[0-9A-F]{{{2 * WIDTH[selector_did]}}}", position
        ):
            return {}
        if (position == forward_value) != (row["label"] in ("D", "S", "E", "M")):
            return {}
    return _candidates(records, require_efficiency, forward_only=True)


# Only the three DIDs previously read individually for the history row.
PROGRAM_GROUP = "22210E1035103B"


def decode_program_group(frame):
    """Decode one reassembled, headerless positive response, with no padding."""
    if (len(frame) != 10 or frame[:3] != bytes.fromhex("62210E")
            or frame[4:6] != bytes.fromhex("1035") or frame[7:9] != bytes.fromhex("103B")):
        raise ValueError("Invalid or incomplete selector/profile/program response")
    return frame[3], frame[6], frame[9]


def compare_program_group(query, assemble, clock):
    """Time one group between two reference sets on a stationary TCU.

    The caller supplies an already selected 7E1 / 7E9 adapter, an ISO-TP
    reassembler, and a monotonic clock in seconds. No retries or writes.
    """
    def singles():
        values = [read(query, did, 1) for did in ("210E", "1035", "103B")]
        if None in values:
            raise ValueError("Missing reference reading")
        return tuple(int(value, 16) for value in values)

    stationary(query)
    t0 = clock()
    first = singles()
    t1 = clock()
    stationary(query)
    t2 = clock()
    frames = assemble(query(PROGRAM_GROUP))
    t3 = clock()
    if len(frames) != 1:
        raise ValueError("Expected one response")
    grouped = decode_program_group(frames[0])
    stationary(query)
    last = singles()
    stationary(query)
    if first != last or grouped != first:
        raise ValueError("Unstable or mismatched selector/profile/program")
    return {"codes": grouped, "singles_ms": round((t1-t0)*1000),
            "group_ms": round((t3-t2)*1000)}
