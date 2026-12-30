"""Small synthetic logs, no game assets or device required."""
import io
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path

import report


START = "OpenSK BananaOS unit\nrun mode=intro verify=0\n"
END = "OpenSK status=0\nOpenSK: restored panfrost powersave\n"


def frames():
    return "".join(f"f={n} fps=30.00 pos 0 0 0 draws=8 ui=0 time={t}\n"
                   for t, n in ((2, 60), (4, 120), (6, 180), (8, 240)))


class TestLogs(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.path = Path(folder.name) / "sample.log"
        self.out = io.StringIO()
        stream = redirect_stdout(self.out)
        stream.__enter__()
        self.addCleanup(stream.__exit__, None, None, None)

    def write(self, text):
        self.path.write_text(text, encoding="utf-8")

    def test_partial_endpoints_and_last_session(self):
        self.write(START + END + START + frames() + END)
        self.assertAlmostEqual(report.report(self.path, 3.25, 7), 30.)
        self.assertIn("1 full windows", self.out.getvalue())

    def test_gpu_windows(self):
        timing = ("gpu_ms upload=0.001 render=14.000 copy=0.400\n"
                  "gpu_ms upload=0.003 render=18.000 copy=0.300\n"
                  "sets writes=1 hits=3\nsets writes=0 hits=6\n")
        self.write(START + frames() + timing + END)
        report.report(self.path, 3, 7)
        self.assertIn("render 16.000  copy 0.350", self.out.getvalue())
        self.assertIn("hits 9 (90.00%)", self.out.getvalue())

    def test_no_extrapolation(self):
        self.write(START + frames() + END)
        with self.assertRaisesRegex(ValueError, "does not cover"):
            report.report(self.path, 2, 9)

    def test_non_monotonic(self):
        self.write(START + frames() + frames() + END)
        with self.assertRaisesRegex(ValueError, "non-monotonic"):
            report.report(self.path, 2, 8)

    def test_verify(self):
        log = START.replace("verify=0", "verify=1") + frames()
        sample = "verify f=120 draws=42->36 sun=25 changed=0 above_one=0 max_delta=0\n"
        self.write(log + sample + END)
        self.assertTrue(report.verify(self.path))
        with self.assertRaisesRegex(ValueError, "cannot measure"):
            report.report(self.path, 2, 8)
        self.write(log + sample.replace("=0", "=2") + END)
        self.assertFalse(report.verify(self.path))
        self.write(log + sample)
        with self.assertRaisesRegex(ValueError, "clean exit"):
            report.verify(self.path)


if __name__ == "__main__":
    unittest.main()
