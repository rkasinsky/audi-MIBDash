import unittest
from tools import esp_log, ride_log


def bundle(line, tail=b"[ESP] error=timeout\n"):
    return ("[RIDE1] rows=1 period_ms=5000\n" + line + "\n[RIDEEND] rows=1\n").encode() + tail


ROW = ("[514802,1] 41,1460,73,86,71,68,10,35,34,-6,97,1127,1102,1068,"
       "1455,42,144,13,2,0,-,2052,-30,29,1399,0,0,0,0,-30,0")
SHORT = ("[CREC4] rows=0 " + esp_log.HEADER + ",drive,inputs\n[END] rows=0\n").encode()


class RideTest(unittest.TestCase):
    def test_standalone_and_combined(self):
        with self.assertRaises(ValueError):
            esp_log.decode(bundle(ROW))
        for tail in (b"", b"[ESP] error=timeout\n", SHORT, b"[CREC4] rows=4"):
            rows, rest = ride_log.split_export(bundle(ROW, tail))
            self.assertEqual(rest, tail)
            self.assertEqual(len(rows[0]), 2 + len(ride_log.COLUMNS))
            r = dict(zip(ride_log.COLUMNS, rows[0][2:], strict=True))
            self.assertEqual((r["boost_bar"], r["voltage_v"], r["air_low_mask"]), (-.06, 14.55, ""))
            self.assertEqual((r["peak_ms"], r["peak_knock_deg"], r["k5_deg"]), (512052, -3, -3))
            self.assertEqual((r["peak_rpm"], r["rpm"]), (1399, 1460))
        self.assertEqual(esp_log.decode(bundle(ROW, SHORT)), [])
        self.assertEqual(esp_log.decode(bundle(ROW, SHORT).replace(b"\n", b"\r\n")), [])

    def test_missing(self):
        row = "[15,1] " + ",".join(["-"] * len(ride_log.COLUMNS))
        self.assertEqual(ride_log.split_export(bundle(row))[0][0][2:], [""] * 31)
        for bad in (b"\n", SHORT, bundle(ROW)[:80], bundle(ROW + ",1"),
                    bundle(ROW[:-1]), bundle(ROW.replace("2052", "4999")),
                    bundle(ROW.replace("2052", "-")), bundle(ROW.replace("-30,29", "-31,29")),
                    bundle(ROW.replace("41,1460", "40000,1460")),
                    bundle(ROW).replace(b"RIDEEND", b"MISS"), bundle(ROW).replace(b"rows=1",b"rows=2890")):
            with self.assertRaises(ValueError):
                ride_log.split_export(bad)
