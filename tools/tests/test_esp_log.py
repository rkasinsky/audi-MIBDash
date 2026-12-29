import csv
from io import StringIO
import unittest

from tools.esp_log import HEADER, decode, write_csv


def packet(*lines):
    return (f"[CREC1] rows={len(lines)} {HEADER}\n" + "".join(v + "\n" for v in lines)
            + f"[END] rows={len(lines)}\n").encode()


SAMPLE = "[4294967050,3,7] 0@0,700@50,111@700,91@400,96@13,93@13,21@7,-38@25,-57@12,50@50"
GAP = "[1000,0,2] -,-,-,-,-,-,-,-,-,-"


class EspLogTests(unittest.TestCase):
    def test_scale_and_wrap(self):
        rows = decode(packet(SAMPLE, GAP))
        target = StringIO()
        write_csv(rows, target)
        a, b = list(csv.DictReader(StringIO(target.getvalue())))
        self.assertEqual(a["speed_kmh"], "0")
        self.assertEqual(a["gbx_age_ms"], "700")
        self.assertEqual((a["gbx_did"], a["tcu_did"]), ("0x1021", "0x2104"))
        self.assertEqual(a["fuel_lph"], "2.1")
        self.assertEqual(a["boost_bar"], "-0.57")
        self.assertEqual(a["knock_deg"], "-3.8")
        self.assertEqual(b["speed_kmh"], "")
        self.assertEqual(b["elapsed_ms"], "1246")
        self.assertEqual(b["ble"], "0")
        self.assertEqual(b["wifi"], "1")
        self.assertEqual(b["mmi_port_confirmed"], "0")

    def test_temperature_sources(self):
        raw = packet(SAMPLE)
        self.assertEqual(decode(raw.replace(b"CREC1", b"CREC2"))[0][-2:], ["0x2104", "0x0301"])
        with self.assertRaises(ValueError):
            decode(raw.replace(b"CREC1", b"CREC3"))

    def test_integrity(self):
        self.assertEqual(decode(packet()), [])
        for bad in (b"", b"\n", b"error\n", packet(SAMPLE)[:-1], packet(SAMPLE)[:-13],
                    packet(GAP, GAP), packet(GAP, SAMPLE), packet(SAMPLE + ",1@2"),
                    packet(SAMPLE.replace(",3,7]", ",3,6]")), packet(SAMPLE.replace("111@700", "111@22001")),
                    packet(SAMPLE).replace(b"rows=1", b"rows=2", 1), b"x" * 65536 + b"\n"):
            with self.assertRaises(ValueError):
                decode(bad)

    def test_history_drive_observations(self):
        def log(code):
            raw = packet(SAMPLE + "," + code)
            return raw.replace(b"CREC1", b"CREC3").replace(b"rail\n", b"rail,drive\n")

        for code, expected in {"600": "D", "611": "S", "612": "M", "622": "M",
                               "620": "E", "011": "P", "220": "R", "400": "N",
                               "601": "", "-": ""}.items():
            stream = StringIO()
            write_csv(decode(log(code)), stream)
            rec = next(csv.DictReader(StringIO(stream.getvalue())))
            self.assertEqual(rec["drive"], expected)
            self.assertEqual(rec["program_103b"], code[-1] if code != "-" else "")
            self.assertEqual(rec["gbx_did"], "0x2104")
        for bad in ("0", "ab0", "630", "700", "6100", "600@999", ""):
            with self.assertRaises(ValueError):
                decode(log(bad))
        with self.assertRaises(ValueError):
            decode(log("600").replace(b",3,7]", b",3,2]"))

    def test_driver_inputs(self):
        def log(pair, row=SAMPLE):
            return packet(row + ",-," + pair).replace(b"CREC1", b"CREC4").replace(
                b"rail\n", b"rail,drive,inputs\n")
        for item, expected in (("2620@50", ("14.9", "12.55", "50")),
                               ("00FF@3000", ("0.0", "100.0", "3000")), ("-", ("", "", ""))):
            stream = StringIO()
            write_csv(decode(log(item)), stream)
            rec = next(csv.DictReader(StringIO(stream.getvalue())))
            self.assertEqual((rec["pedal_d_pct"], rec["throttle_pct"], rec["inputs_age_ms"]), expected)
        for bad in ("262@0", "2620@3001", "zz00@0", "", "2620", "2620@-1"):
            with self.assertRaises(ValueError):
                decode(log(bad))
        for bad in (log("2620@0", GAP), log("-").replace(b"CREC4", b"CREC3"),
                    log("-").replace(b",inputs", b""), log("-").replace(b",-,-\n", b",-\n")):
            with self.assertRaises(ValueError):
                decode(bad)
