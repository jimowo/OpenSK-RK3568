import unittest
from trials import parse, POSES, MODES


def session(probe=False):
    rows = ["probe pose=64" if probe else "trial6"]
    for p in POSES:
        for r in range(16):
            for m in MODES:
                if probe and m == "combo":
                    m = "occ"
                rows.append(f"trial pose={p} round={r} mode={m} gpu=15.0 cpu=4.0 draws=500 tris=123456 "
                            "skin=120 bytes=5000 reuse=0 miss=0 pixels=0")
    return "\n" + "\n".join(rows + ["OpenSK status=0", "OpenSK: restored panfrost"])


class Trials(unittest.TestCase):
    def test_both_sets(self):
        self.assertEqual(len(parse(session())), 384)
        self.assertIn((231, 15, "occ"), parse(session(True)))

    def test_incomplete(self):
        log = session()
        for bad in [log[:-1], log.replace("round=2 ", "round=1 ", 1),
                    log.replace("miss=0", "miss=1", 1), log.replace("pixels=0", "pixels=1", 1),
                    log.replace("mode=base", "mode=other", 1)]:
            with self.assertRaises(ValueError):
                parse(bad)


if __name__ == "__main__":
    unittest.main()
