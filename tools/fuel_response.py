"""Offline CREC fuel comparison. Only 204C has a calibrated fuel scale.

Use one assembled UDS payload per observation. The engine can still refresh
the individual fields at different rates internally. Preserve the unverified
injection and air channels in raw units and keep them out of trip integration.
"""

FIELDS = (("F40C", 2), ("F40D", 1), ("F449", 1), ("2097", 2), ("2032", 2), ("204C", 2))
QUERY = "22" + "".join(did for did, _ in FIELDS)


# Some controllers accept five DIDs but reject the six-DID request.
# Keep pedal, speed, RPM and 204C together even when comparing fewer fields.
INJECTION = FIELDS[:4] + FIELDS[-1:]
AIR = FIELDS[:3] + FIELDS[4:]
SCHEMAS = {"22" + "".join(d for d, _ in group): group for group in (FIELDS, INJECTION, AIR)}


def decode(payload, query=QUERY):
    """Return a complete observation or reject the entire response."""
    if query not in SCHEMAS:
        raise ValueError("Unsupported comparison group")
    fields = SCHEMAS[query]
    if len(payload) != 1 + sum(2 + size for _, size in fields) or payload[0] != 0x62:
        raise ValueError("Expected one complete positive fuel comparison response")
    pos = 1
    data = {}
    for did, size in fields:
        if payload[pos:pos + 2] != bytes.fromhex(did):
            raise ValueError(f"Expected {did} at offset {pos}")
        pos += 2
        data[did] = int.from_bytes(payload[pos:pos + size], "big")
        pos += size

    speed = data["F40D"]
    flow = data["204C"]
    # Mirror the bridge's rounding to tenths of L/h, then Screen.tripCurrent.
    # Exclude the 5 km/h hysteresis boundary from the offline L/100 km series.
    tenths = (flow + 5) // 10
    return {
        "rpm": data["F40C"] / 4,
        "speed_kmh": speed,
        "pedal_d_pct": round(data["F449"] * 100 / 255, 2),
        "raw_2097": data.get("2097"),
        "raw_2032": data.get("2032"),
        "flow_204c_lph": flow / 100,
        "current_l100": (tenths * 100 + speed // 2) // speed / 10 if speed > 5 else None,
    }
