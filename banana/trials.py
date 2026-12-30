"""Summarize the last completed trial6 session. Positive deltas are savings."""
import re
import sys
from pathlib import Path
from statistics import median
from report import last_run

MODES = "base ranges order bones short lod21 lod24 combo".split()
POSES = (64, 159, 231)
ROW = re.compile(r"^trial pose=(\d+) round=(\d+) mode=(\w+) gpu=([\d.]+) cpu=([\d.]+)"
                 r" draws=(\d+) tris=(\d+) skin=(\d+) bytes=(\d+) reuse=(\d+) miss=(\d+) pixels=(\d+)$", re.M)


def modes(log):
    return MODES[:-1] + ["occ"] if "\nprobe pose=" in log else MODES


def parse(log):
    if "OpenSK status=0" not in log or "OpenSK: restored panfrost" not in log:
        raise ValueError("incomplete exit")
    data = {}
    for p, r, m, gpu, cpu, *counts in ROW.findall(log):
        key = int(p), int(r), m
        row = float(gpu), float(cpu), *map(int, counts)
        if key in data or row[0] <= 0 or row[-2] or (m == "base" and row[-1]):
            raise ValueError(f"invalid sample {key}: {row}")
        data[key] = row
    if set(data) != {(p, r, m) for p in POSES for r in range(16) for m in modes(log)}:
        raise ValueError("unexpected trial coverage")
    return data


def summarize(data):
    print("pose mode     gpu   saveGPU saveCPU draws tris skin bytes reuse maxRGBpixels")
    for p in POSES:
        for m in MODES + ["occ"]:
            if (p, 0, m) not in data:
                continue
            rows = [data[p, r, m] for r in range(16)]
            savings = [median(data[p, r, "base"][i] - row[i] for r, row in enumerate(rows))
                       for i in (0, 1)]
            print(f"{p:4} {m:7} {median(x[0] for x in rows):6.3f}",
                  *(f"{x:+7.3f}" for x in savings),
                  *(median(x[i] for x in rows) for i in range(2, 7)), max(x[-1] for x in rows))


if __name__ == "__main__":
    summarize(parse(last_run(Path(sys.argv[1]))))
