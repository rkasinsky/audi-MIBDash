import unittest

from tools.drive_program import WIDTH, candidates, capture, forward_candidates


class ProgramTests(unittest.TestCase):
    def test_reads(self):
        def query(command):
            self.assertTrue(command.startswith("22"))
            did = command[2:]
            length = 1 if did == "F40D" else WIDTH[did]
            return "62 " + did + " 00" * length

        values = capture(query, "P")["values"]
        self.assertEqual(len(values), len(WIDTH))
        self.assertEqual(values["210C"], "00")
        self.assertEqual(values["2002"], "0000")

    def test_bad_speed_and_channels(self):
        for speed in ("", "NO DATA", "62F40D01", "62F40D00\r62F40D00", "62F40D0000"):
            with self.assertRaises(RuntimeError):
                capture(lambda _: speed, "D")
        replies = iter(["62F40D00", "62210C00", "62F40D02"])
        with self.assertRaises(RuntimeError):
            capture(lambda _: next(replies), "D", ["210C"])
        for label, ids in (("X", ["210C"]), ("S", ["F190"]), ("D", [])):
            with self.assertRaises(ValueError):
                capture(lambda _: self.fail("unexpected request"), label, ids)

    def test_strict_positive_reply(self):
        for reply in ("62210E02", "62210C0001", "62210C0", "7F2231", "62210C00\r62210C01"):
            row = capture(lambda cmd: "62F40D00" if cmd == "22F40D" else reply, "S", ["210C"])
            self.assertIsNone(row["values"]["210C"])

    def test_repeat_and_controls(self):
        # Fictional bytes for the host test. No production mapping.
        rows = [{"label": label, "values": {"210C": val, "210E": "05"}}
                for label, val in zip("PDSDSMP", ["F1", "F2", "F3", "F2", "F3", "F4", "F1"])]
        self.assertEqual(list(candidates(rows)), ["210C"])
        self.assertFalse(candidates(rows[:4]))
        self.assertFalse(candidates(rows[1:5]))
        for i, value in ((3, "F3"), (5, "F3"), (0, None), (6, "FF")):
            modified = rows.copy()
            modified[i] = dict(rows[i], values={"210C": value})
            self.assertFalse(candidates(modified))

    def test_efficiency_needs_distinct_repeated_observations(self):
        codes = dict(P="A0", D="A1", S="A2", E="A3", M="A4", N="A5")

        def rows(labels):
            return [{"label": k, "values": {"210C": codes[k]}} for k in labels]

        for labels in ("PDSDS", "PDSDSE", "PDSDSEED", "PDEDE"):
            self.assertFalse(candidates(rows(labels), require_efficiency=True))
        labels = "PDSDSEDEMN"
        self.assertEqual(candidates(rows(labels), require_efficiency=True), {"210C": codes})
        for other in "PDSMN":
            changed = rows(labels)
            for row in changed:
                if row["label"] == "E":
                    row["values"]["210C"] = codes[other]
            self.assertFalse(candidates(changed))

    def test_forward_program_requires_independent_selector(self):
        codes = dict(P="00", N="00", D="00", S="01", M="02", E="03")
        rows = [{"label": k, "values": {"210E": "00" if k in "PN" else "06",
                                        "103B": codes[k], "1035": "01" if k in "SM" else "00"}}
                for k in "PNDSDSMDEDE"]

        def compare(records):
            return forward_candidates(records, selector_did="210E", forward_value="06",
                                      require_efficiency=True)

        self.assertFalse(candidates(rows))
        self.assertEqual(compare(rows), {"103B": {k: codes[k] for k in "DSME"}})
        self.assertFalse(compare(rows[1:]))
        self.assertFalse(compare(rows[:-2]))
        for label, pos in (("P", "06"), ("M", "00"), ("S", None), ("N", "-")):
            self.assertFalse(compare(rows + [{"label": label, "values": {
                "103B": codes[label], "210E": pos}}]))
        for value in ("00", "02", "0001", None):
            self.assertFalse(compare(rows + [{"label": "S", "values": {
                "210E": "06", "103B": value}}]))


class GroupTimingTests(unittest.TestCase):
    def test_stationary_comparison(self):
        from tools.drive_program import compare_program_group, PROGRAM_GROUP
        self.assertEqual(PROGRAM_GROUP, "22210E1035103B")
        commands = {"22F40D": "62F40D00", "22210E": "62210E00", "221035": "62103501",
                    "22103B": "62103B01", PROGRAM_GROUP: "62210E00103501103B01"}

        def compare(**changed):
            ticks = iter([0, 0.51, 0.8, 1.04])
            return compare_program_group(lambda cmd: changed.get(cmd, commands[cmd]),
                                         lambda raw: [bytes.fromhex(raw)], ticks.__next__)

        self.assertEqual(compare(), {"codes": (0, 1, 1), "singles_ms": 510, "group_ms": 240})
        for raw in ("7F2231", "62210E00103500", "62210E00103B01103501",
                    "62210E00103501103B00", "62210E00103501103B0100"):
            with self.assertRaises(ValueError):
                compare(**{PROGRAM_GROUP: raw})
        with self.assertRaises(RuntimeError):
            compare(**{"22F40D": "62F40D01"})
