import unittest
from seven import pace, matrix, trials, POSES, MODES
from contextlib import redirect_stdout
from io import StringIO


class Seven(unittest.TestCase):
    def test_pace(self):
        log = ("scan events=4 clock=60000 htotal=1000 vtotal=1000\n"
               "flip 4294967295 0\nflip 0 16667\nflip 2 50000\nflip 3 66667\n")
        hz, n, lost, pct, p95, p99 = pace(log, 0, .05)
        self.assertEqual((hz, n, lost, p95, p99), (60, 2, 1, 33.333, 33.333))
        self.assertAlmostEqual(pct, 100/3)
        for data in (log.replace("events=4", "events=3"), log.replace("2 50000", "0 50000"),
                     log.replace("2 50000", "3 50000")):
            with self.assertRaises(ValueError):
                pace(data, 0, .05)

    def test_variants(self):
        for names in ("base box rigid depth combo repeat", "base box hint query both repeat"):
            log = "".join(f"test7 pose={p} round={r} mode={m} gpu=13.5 cpu=4.0 draws=620 tris=245207 "
                          "miss=0 pixels=0 rejected=55 hints=0 compressed=0 used=0 tail=71 answered=0 hidden=0\n"
                          for p in POSES for r in range(12) for m in names.split())
            out = StringIO()
            with redirect_stdout(out):
                trials(log)
            self.assertEqual(len(out.getvalue().splitlines()), 25)
            for bad in (log[1:], log+log, log.replace("miss=0", "miss=2", 1)):
                with self.assertRaises(ValueError):
                    trials(bad)

    def test_matrix(self):
        log = "".join(f"seven pose={p} round={r} mode={m} gpu=14.1 cpu=3.2 draws=640 tris=230000 miss=0\n"
                      for p in POSES for r in range(11) for m in MODES)
        out = StringIO()
        with redirect_stdout(out):
            matrix(log)
        self.assertEqual(len(out.getvalue().splitlines()), 28)
        for data in (log[2:], log+log, log.replace("miss=0", "miss=1", 1)):
            with self.assertRaises(ValueError):
                matrix(data)


if __name__ == "__main__":
    unittest.main()
