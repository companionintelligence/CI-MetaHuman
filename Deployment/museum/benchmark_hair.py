"""Summarize Unreal museum hair wall-clock and GPU timing histories."""
import argparse
import csv
import json
import math
from pathlib import Path
import re
import statistics
import datetime
from zoneinfo import ZoneInfo


def distribution(ms):
    if len(ms) < 2 or not all(math.isfinite(v) and v > 0 for v in ms):
        raise ValueError("Missing or invalid frame intervals")
    ordered = sorted(ms)

    def p(i):
        return round(ordered[math.ceil(len(ordered) * i / 100) - 1], 3)

    return {
        "frames": len(ms), "mean_ms": round(statistics.mean(ms), 3),
        "p50_ms": p(50), "p95_ms": p(95), "p99_ms": p(99), "max_ms": p(100),
        "over_90hz": sum(v > 1000 / 90 for v in ms),
        "over_60hz": sum(v > 1000 / 60 for v in ms),
        "over_30hz": sum(v > 1000 / 30 for v in ms),
    }


def samples(path):
    with path.open() as file:
        header = file.readline().strip()
        if header != "milliseconds":
            raise ValueError("Unknown frame timing format")
        return [float(x) for x in file]


def read(folder, timezone):
    log = (folder / "run.log").read_text()

    def fields(pattern):
        match = re.search(pattern, log)
        if match is None:
            raise ValueError(f"Invalid benchmark or missing telemetry in {folder}")
        return match.groups()

    style, sim, spheres = fields(r"MUSEUM_HAIR (\w+) rods=1 simulation=(\d) spheres=(\d+).* spring=0")
    size, stamp = fields(r"MUSEUM_BENCH start=(\d+x\d+) fixed=0 pictures=2 time=([\d.]+)")
    count, secs, gpu_count = fields(r"MUSEUM_BENCH frames=(\d+) seconds=([\d.]+) gpu=(\d+) disjoint=0 saved=1")
    run = folder / "Saved/Hair"
    frame = samples(run / "frame.csv")
    gpu = samples(run / "gpu.csv")
    if (len(frame) != int(count) or len(gpu) != int(gpu_count) or abs(len(frame)-len(gpu))>8
            or abs(sum(frame) / 1000 - float(secs)) > .001):
        raise ValueError(f"Inconsistent wall or GPU timing in {folder}")
    if int(spheres) != int(sim)*7:
        raise ValueError("Expected no contacts on rigid hair and seven when enabled")
    if not all(x in log for x in ('guide=1 complete=1','r.VSync = "0"','t.MaxFPS = "0"','r.ScreenPercentage = "100"')):
        raise ValueError("Missing room, uncapped-frame or resolution checks")
    sensors = []
    with (folder / 'gpu.csv').open() as file:
        rows = csv.reader(file)
        next(rows)
        for row in rows:
            ts = datetime.datetime.strptime(row[0], "%Y/%m/%d %H:%M:%S.%f").replace(tzinfo=ZoneInfo(timezone))
            if float(stamp) <= ts.timestamp() <= float(stamp) + float(secs):
                sensors.append([float(n) for n in row[1:]])
    if not sensors:
        raise ValueError("No synchronized GPU telemetry, check host time zone")
    return {
        "run": folder.name, "style": style, "simulation": bool(int(sim)),
        "spheres": int(spheres), "size": size, "seconds": float(secs),
        "fps": round(len(frame) * 1000 / sum(frame), 2),
        "wall": distribution(frame), "gpu": distribution(gpu),
        "device": {
            "samples": len(sensors), "peak_used_mib": max(g[0] for g in sensors),
            "mean_utilization_pct": round(statistics.mean(g[1] for g in sensors), 2),
            "peak_power_w": max(g[2] for g in sensors),
            "peak_temp_c": max(g[3] for g in sensors),
            "median_clock_mhz": statistics.median(g[4] for g in sensors),
        }
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runs", type=Path, nargs="+")
    parser.add_argument("--timezone", required=True, help="Time zone on the GPU host, e.g. America/Los_Angeles")
    args = parser.parse_args()
    print(json.dumps([read(folder, args.timezone) for folder in args.runs], indent=2))
