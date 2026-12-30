import unittest
from eight import samples, MODES, POSES


class Eight(unittest.TestCase):
    def test_rotation(self):
        log = "".join(f"eight pose={p} round={r} mode={m} gpu=15 cpu=4 draws=500 tris=200000 pixels=0 miss=0\n"
                      for p in POSES for r in range(16) for m in MODES)
        self.assertEqual(len(samples(log)), 1536)
        for bad in [log[1:], log+log, log.replace("miss=0","miss=1",1),
                    log.replace("pixels=0","pixels=1",1), log.replace("gpu=15","gpu=0",1)]:
            with self.assertRaises(ValueError):
                samples(bad)


if __name__ == "__main__":
    unittest.main()
