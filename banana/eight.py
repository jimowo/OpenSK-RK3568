"""Summarize phase eight paired render experiments, last complete session only."""
import argparse
from pathlib import Path
from statistics import median
from report import last_run

POSES = (64, 159, 165, 167, 169, 231)
MODES = "base static actor lod fx cut color discard half b16 b32 b128 hot1 hot2 hot3 repeat".split()


def fields(line):
    return dict(x.split("=") for x in line.split()[1:])


def samples(log, names=MODES):
    data = {}
    for line in log.splitlines():
        if not line.startswith("eight "):
            continue
        row = fields(line)
        key = int(row["pose"]), int(row["round"]), row["mode"]
        if key in data or int(row["miss"]) or not float(row["gpu"]) > 0:
            raise ValueError(key)
        if row["mode"] in ("base", "repeat") and int(row["pixels"]):
            raise ValueError(f"unstable reference {key}")
        data[key] = row
    if set(data) != {(p, r, m) for p in POSES for r in range(16) for m in names}:
        raise ValueError("incorrect coverage")
    return data


def summarize(log, poses):
    names = ("base whole s256 s512 s1024 extra measure repeat".split()
             if "mode=s256 gpu=" in log else MODES)
    if "mode=cutnear gpu=" in log:
        names = "base trees cutnear near cutfar far combo repeat".split()
    if "mode=posed gpu=" in log:
        names = "base side posed large medium joint all repeat".split()
    data = samples(log, names)
    print("pose mode GPU savedGPU savedCPU removedCalls removedTris maxRGBpixels")
    for p in poses:
        cut = [fields(line) for line in log.splitlines() if line.startswith(f"item8 pose={p} ") and "pass=1 " in line]
        if names == MODES:
            for k, name in enumerate(MODES[1:5], 1):
                items = [x for x in cut if int(x["kind"]) == k]
                for item_key, sample_key, scale in (("calls","draws",1),("indices","tris",3)):
                    expected = sum(int(x[item_key]) for x in items)
                    for r in range(16):
                        actual = int(data[p,r,"base"][sample_key])-int(data[p,r,name][sample_key])
                        if actual*scale != expected:
                            raise ValueError(f"{p} {name} {sample_key} mismatch")
        for m in names:
            a = [data[p, i, "base"] for i in range(16)]
            b = [data[p, i, m] for i in range(16)]
            delta = [median(float(x[k])-float(y[k]) for x,y in zip(a,b))
                     for k in ("gpu","cpu","draws","tris")]
            print(p, m, round(median(float(y["gpu"]) for y in b),3),
                  *(round(x,3) for x in delta),max(int(y["pixels"]) for y in b))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log",type=Path)
    parser.add_argument("--pose",type=int,choices=POSES,nargs="+",default=POSES)
    args = parser.parse_args()
    log = last_run(args.log)
    if "OpenSK status=0" not in log or "OpenSK: restored panfrost" not in log:
        raise ValueError("incomplete exit")
    summarize(log,args.pose)
