import unittest
from tools.cdud_trace import extract


class CDUDTrace(unittest.TestCase):
    def test_only_measurements(self):
        keep = [
            "[CDUD] ms=9 q=010D raw=00 value=0 result=sent",
            "[CDUD] ms=90 q=221169 raw=0BB8 value=3000 result=trace",
            "[CDUD] ms=135 q=22111A raw=FF9C value=-100 result=rejected",
            "[CDUD] ms=180 q=2211BE result=unavailable",
        ]
        noise = [
            "[PORTAL] PASS=private", "[STATUS] fw=test ip=example",
            keep[0] + " extra data", keep[1].replace("221169", "22FFFF"),
            "[CDUD] ms=0 q=010C result=unavailable private",
        ]
        lines = noise + ["00:00:01 prefix " + line + "\r\n" for line in keep]
        self.assertEqual(list(extract(lines)), keep)
