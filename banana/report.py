"""Compare fixed wall-clock intervals from BananaOS OpenSK logs. Standard library only."""
import argparse
import re
from pathlib import Path
from statistics import median


FRAME = re.compile(r"^f=(\d+) fps=([0-9.]+).*? draws=(\d+).*? ui=(\d+).*? time=([0-9.]+)", re.M)
TIMING = re.compile(r"^ms game=(\S+) record=(\S+) submit_wait=(\S+) present=(\S+)", re.M)


def count_at(points, t):
    for (a, n, *_), (b, m, *_) in zip(points, points[1:]):
        if a <= t <= b and b > a:
            return n + (m - n) * (t - a) / (b - a)
    raise ValueError("time outside sampled run")


def report(path, start, end):
    runs = path.read_text(encoding="utf-8", errors="replace").split("OpenSK BananaOS ")
    if len(runs) < 2:
        raise ValueError("no OpenSK session")
    log = runs[-1]
    pts = [(float(t), int(n), float(rate), int(draws), int(ui))
           for n, rate, draws, ui, t in FRAME.findall(log)]
    if not pts or start < pts[0][0] or end > pts[-1][0]:
        raise ValueError("last run does not cover requested interval")
    if any(a[0] >= b[0] or a[1] >= b[1] for a, b in zip(pts, pts[1:])):
        raise ValueError("non-monotonic log")
    selected = [i for i in range(1, len(pts)) if pts[i-1][0] >= start and pts[i][0] <= end]
    if not selected:
        raise ValueError("no complete reporting windows")
    if any(pts[i][4] for i in selected):
        print("Warning: menu activity during this interval")
    if "run mode=" in log and "run mode=intro " not in log:
        print("Warning: this run was not started at the cart")
    avg = (count_at(pts, end) - count_at(pts, start)) / (end - start)
    rates = sorted(pts[i][2] for i in selected)
    print(f"{path.name}  {log.splitlines()[0]}  {start:g}..{end:g} s")
    for line in log.splitlines():
        if line.startswith(("run mode=", "scanout:", "exit frames=", "OpenSK status=", "OpenSK: restored")):
            print(f"  {line}")
    print(f"  elapsed mean {avg:.2f} FPS, {len(selected)} full windows, "
          f"low {min(rates):.2f}, p10 {rates[len(rates)//10]:.2f}, "
          f"median {median(rates):.2f}, high {max(rates):.2f}")
    timings = TIMING.findall(log)
    if len(timings) == len(pts):
        numbers = [median(float(timings[i][j]) for i in selected) for j in range(4)]
        print("  median ms  game %.2f  record %.2f  submit/wait %.2f  present %.2f" % tuple(numbers))
    return avg


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("logs", type=Path, nargs="+")
    p.add_argument("--start", type=float, default=60)
    p.add_argument("--end", type=float, default=258)
    a = p.parse_args()
    if not 0 <= a.start < a.end:
        p.error("expected 0 <= start < end")
    try:
        results = [report(path, a.start, a.end) for path in a.logs]
    except (OSError, ValueError) as e:
        p.error(str(e))
    if len(results) == 2:
        print(f"Mean FPS change {100 * (results[1] / results[0] - 1):+.1f}%")


if __name__ == "__main__":
    main()
