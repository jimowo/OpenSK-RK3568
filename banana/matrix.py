"""Summarize a complete OSK_MATRIX session. All times in milliseconds."""
import argparse
import re
from pathlib import Path
from statistics import median

from report import last_run

POSES = (64, 159, 231)
MODES = "base flat discard texture lights actors statics lod terrain blend half".split()
ROW = re.compile(r"^matrix pose=(\d+) round=(\d+) mode=(\w+) gpu=([\d.]+) draws=(\d+) tris=(\d+) misses=(\d+)$", re.M)


def analyze(log):
    if "OpenSK status=0" not in log or "OpenSK: restored panfrost" not in log:
        raise ValueError("no clean exit and GPU restore")
    if "run mode=intro serial=1 capture=0 audio=1 test=1" not in log:
        raise ValueError("expected an isolated serial cart session")
    data = {}
    for p, r, mode, ms, draws, tris, misses in ROW.findall(log):
        key = (int(p), int(r), mode)
        if key in data or int(misses) or not 0 < float(ms) < 5000:
            raise ValueError(f"duplicate, texture miss or invalid timestamp at {key}")
        data[key] = (float(ms), int(draws), int(tris))
    expected = {(p, r, m) for p in POSES for r in range(11) for m in MODES}
    if set(data) != expected:
        raise ValueError(f"expected {len(expected)} samples, missing {len(expected - data.keys())}")
    for p in POSES:
        base = data[p, 0, "base"][1:]
        for m in MODES:
            geometry = {data[p, r, m][1:] for r in range(11)}
            if len(geometry) != 1 or (m in MODES[:5] + ["half"] and geometry != {base}):
                raise ValueError(f"geometry mismatch at {p} {m}")
    return data


def summary(data):
    print("pose mode       median_ms paired_saved_ms  draws triangles")
    for p in POSES:
        for m in MODES:
            t = [data[p, r, m][0] for r in range(11)]
            delta = [data[p, r, "base"][0] - x for r, x in enumerate(t)]
            draws, tris = data[p, 0, m][1:]
            print(f"{p:4} {m:10} {median(t):9.3f} {median(delta):+15.3f} {draws:6} {tris:9}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    args = parser.parse_args()
    try:
        summary(analyze(last_run(args.log)))
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
