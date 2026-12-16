import unittest

from scripts.bt_load import loads, seconds


def sample():
    return "".join(
        f"SAMPLE {i}\ncpu j9 7 {i * 0.25} {i * 0.125}\n" for i in range(5)
    ) + "END CREC BT2\n"


class ReportTests(unittest.TestCase):
    def test_one_core_percent(self):
        self.assertEqual(dict(loads(sample())), {"j9": [12.5] * 4})
        self.assertEqual(seconds("1h2m3.5s"), 3723.5)

    def test_restarted_process(self):
        self.assertEqual(list(loads(sample().replace("j9 7", "j9 8", 1))), [])

    def test_invalid_samples(self):
        for data in (
            sample()[:20],
            sample().replace("SAMPLE 3", "SAMPLE 4"),
            sample().replace("0.25 0.125", "5 0.125"),
        ):
            with self.assertRaises(ValueError):
                list(loads(data))
