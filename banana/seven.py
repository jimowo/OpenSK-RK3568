"""Summarize one matrix7 session or DRM page-flip completion events."""
import argparse
import math
import re
from statistics import median
from pathlib import Path
from report import last_run

POSES = (64, 159, 168, 231)
MODES = "base cloud palette blend cut solid repeat".split()


def matrix(log):
    samples = {}
    for p, r, mode, gpu, cpu, calls, tris, miss in re.findall(
            r"^seven pose=(\d+) round=(\d+) mode=(\w+) gpu=([\d.]+) cpu=([\d.]+) draws=(\d+) tris=(\d+) miss=(\d+)$",
            log, re.M):
        key = int(p), int(r), mode
        if key in samples or int(miss) or float(gpu) <= 0:
            raise ValueError(key)
        samples[key] = float(gpu), float(cpu), int(calls), int(tris)
    if set(samples) != {(p, r, m) for p in POSES for r in range(11) for m in MODES}:
        raise ValueError("missing or unexpected samples")
    for p in POSES:
        for m in MODES:
            a = [samples[p, r, "base"] for r in range(11)]
            b = [samples[p, r, m] for r in range(11)]
            delta = [median(x[i] - y[i] for x, y in zip(a, b)) for i in range(4)]
            print(p, m, *(f"{v:.3f}" for v in (median(x[0] for x in b), *delta[:2])), *delta[2:])


def trials(log):
    samples = {}
    modes = ("base box rigid depth combo repeat" if "mode=rigid gpu=" in log
             else "base box hint query both repeat").split()
    for line in log.splitlines():
        if not line.startswith("test7 "):
            continue
        data = dict(entry.split("=") for entry in line.split()[1:])
        key = int(data["pose"]), int(data["round"]), data["mode"]
        if key in samples or int(data["miss"]) or float(data["gpu"]) <= 0:
            raise ValueError(key)
        samples[key] = data
    if set(samples) != {(p, r, m) for p in POSES for r in range(12) for m in modes}:
        raise ValueError("missing or unexpected trial")
    print("pose mode savedGPU savedRecord removedCalls removedTris maxChanged rejected hints ASTC used tail answered hidden")
    for p in POSES:
        for m in modes:
            rows = [samples[p, r, m] for r in range(12)]
            delta = [median(float(samples[p, r, "base"][k]) - float(row[k])
                            for r, row in enumerate(rows)) for k in ("gpu", "cpu", "draws", "tris")]
            print(p, m, *(round(x, 3) for x in delta), max(int(row["pixels"]) for row in rows),
                  *(int(median(int(row[k]) for row in rows))
                    for k in ("rejected", "hints", "compressed", "used", "tail", "answered", "hidden")))


def pace(log, start, end):
    head = re.search(r"^scan events=(\d+) clock=(\d+) htotal=(\d+) vtotal=(\d+)$", log, re.M)
    events = [(int(s), int(t)) for s, t in re.findall(r"^flip (\d+) (-?\d+)$", log, re.M)]
    if not head or len(events) != int(head[1]) or not 2 <= len(events) < 20000:
        raise ValueError("missing or truncated flip session")
    hz = 1000 * int(head[2]) / (int(head[3]) * int(head[4]))
    if not events[0][1] <= start * 1e6 < end * 1e6 <= events[-1][1]:
        raise ValueError("interval outside scanout")
    gaps, refresh = [], 0
    for (prev, t0), (seq, t) in zip(events, events[1:]):
        if start * 1e6 <= t0 and t <= end * 1e6:
            n = (seq - prev) & 0xffffffff
            if not 1 <= n <= 120 or t <= t0 or abs((t-t0) * hz / 1e6 - n) > .5:
                raise ValueError(f"discontinuous sequence or wrong mode at {seq}: {n}, {t-t0} us, {hz} Hz")
            gaps.append((t-t0)/1000)
            refresh += n
    if not gaps:
        raise ValueError("no complete flip intervals")
    gaps.sort()
    return (hz, len(gaps), refresh - len(gaps), 100*(1-len(gaps)/refresh),
            *(gaps[math.ceil(q*len(gaps))-1] for q in (.95, .99)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="+", type=Path)
    parser.add_argument("--start", default=60, type=float)
    parser.add_argument("--end", default=258, type=float)
    opts = parser.parse_args()
    for path in opts.paths:
        session = last_run(path)
        if "OpenSK status=0" not in session or "OpenSK: restored panfrost" not in session:
            raise ValueError("no clean exit")
        if "\ntest7 pose=" in session:
            trials(session)
        elif "\nseven pose=" in session:
            print("pose mode GPUms savedGPU savedRecord removedCalls removedTris")
            matrix(session)
        else:
            print(path.name, "Hz %.3f intervals %d repeats %d (%.3f%%) P95 %.3f P99 %.3f ms" %
                  pace(session, opts.start, opts.end))
