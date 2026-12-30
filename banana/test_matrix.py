import unittest

import matrix


class MatrixTest(unittest.TestCase):
    def setUp(self):
        self.log = "run mode=intro serial=1 capture=0 audio=1 test=1\n"
        for p in matrix.POSES:
            for r in range(11):
                for m in matrix.MODES:
                    self.log += f"matrix pose={p} round={r} mode={m} gpu=15.12345 draws=72 tris=1200 misses=0\n"
        self.log += "OpenSK status=0\nOpenSK: restored panfrost performance\n"

    def test_full(self):
        self.assertEqual(len(matrix.analyze(self.log)), 363)

    def test_invalid(self):
        for old, new in [("mode=flat", "mode=base"), ("draws=72", "draws=1"),
                         ("gpu=15.12345", "gpu=0"), ("misses=0", "misses=1"),
                         ("status=0", "status=4"), ("matrix pose", "incomplete")]:
            with self.subTest(change=old), self.assertRaises(ValueError):
                matrix.analyze(self.log.replace(old, new, 1))


if __name__ == "__main__":
    unittest.main()
