import unittest

from tools.fuel_response import QUERY, decode


class FuelResponseTests(unittest.TestCase):
    sample = bytes.fromhex("62 F40C 0AE8 F40D 00 F449 26 2097 0006 2032 000B 204C 0070")

    def test_stationary(self):
        self.assertEqual(QUERY, "22F40CF40DF44920972032204C")
        self.assertEqual(decode(self.sample), {
            "rpm": 698.0, "speed_kmh": 0, "pedal_d_pct": 14.9,
            "raw_2097": 6, "raw_2032": 11, "flow_204c_lph": 1.12, "current_l100": None,
        })

    def test_road_units_and_unchanged_reference(self):
        frame = bytearray(self.sample)
        frame[7] = 79
        frame[-2:] = (700).to_bytes(2, "big")
        self.assertEqual(decode(frame)["current_l100"], 8.9)
        frame[13:15] = bytes.fromhex("FFFF")
        self.assertEqual(decode(frame)["current_l100"], 8.9)
        frame[7] = 5
        self.assertIsNone(decode(frame)["current_l100"])

    def test_reject_mixed_short_extra_and_negative(self):
        for bad in (b"", bytes.fromhex("7F2231"), self.sample[:-1], self.sample + b"!",
                    self.sample.replace(bytes.fromhex("2097"), bytes.fromhex("2032"))):
            with self.assertRaises(ValueError):
                decode(bad)

    def test_shorter_groups_keep_four_reference_fields_and_missing_channel(self):
        groups = [
            ("22F40CF40DF4492097204C", "2032000B", "raw_2032", "raw_2097", 6),
            ("22F40CF40DF4492032204C", "20970006", "raw_2097", "raw_2032", 11),
        ]
        for command, skipped, missing, kept, value in groups:
            payload = self.sample.replace(bytes.fromhex(skipped), b"")
            rec = decode(payload, command)
            self.assertIsNone(rec[missing])
            self.assertEqual((rec[kept], rec["flow_204c_lph"]), (value, 1.12))
            with self.assertRaises(ValueError):
                decode(payload)
            with self.assertRaises(ValueError):
                decode(self.sample, command)
