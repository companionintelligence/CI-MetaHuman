"""Audit a complete -MuseumStride recording window from an Unreal game log."""

import argparse
import json
import math
from pathlib import Path
import re

# Samples use Unreal's FVector::ToString and centimetres. A window emits one
# sample per 60 game frames. Use the elapsed clock rather than assuming 60 fps.
TRIPLE = r"X=([-\d.]+) Y=([-\d.]+) Z=([-\d.]+)"
SAMPLE = re.compile(r"MUSEUM_STRIDE t=([.\d]+) eval=(\d+) tick=\d mesh=" + TRIPLE
                    + " head=" + TRIPLE + " foot=" + TRIPLE + " hair=" + TRIPLE)


def measure(lines, window):
    active = False
    samples = []
    for line in lines:
        if f"MUSEUM_STREAM start={window} " in line:
            active = True
        elif active and f"MUSEUM_STREAM end={window} " in line:
            break
        elif active and "MUSEUM_STRIDE t=" in line:
            sample = SAMPLE.search(line)
            if not sample:
                raise ValueError("Incomplete stride sample. Preserve full MUSEUM_STRIDE lines.")
            samples.append(tuple(map(float, sample.groups())))
    else:
        raise ValueError("Missing start or stop marker")
    if len(samples) < 5 or samples[0][0] > .1 or samples[-1][0] < 8:
        raise ValueError("Need at least five samples spanning the walk")
    last_eval = -1
    offsets = []
    hair_error = []
    for row in samples:
        t, count = row[:2]
        root, head, foot, hair = (row[i:i+3] for i in (2, 5, 8, 11))
        if count <= last_eval:
            raise ValueError("Stalled pose evaluation")
        last_eval = count
        if not 135 < head[2] < 175 or not 5 < foot[2] < 25:
            raise ValueError("Missing or implausible joint height")
        hair_error.append(math.dist(head, hair))
        if 1.15 <= t <= 7.55:
            # Project the ankle relative to the root along the aisle.
            angle = math.radians(153)
            offsets.append((foot[0] - root[0]) * math.cos(angle)
                           + (foot[1] - root[1]) * math.sin(angle))
    distance = math.dist(samples[0][2:5], samples[-1][2:5])
    if abs(distance - 324.) > 1:
        raise ValueError("Incomplete or incorrect guide travel")
    if max(hair_error) > 4:
        raise ValueError("Hair anchor left the head")
    if len(offsets) < 3 or max(offsets) - min(offsets) < 12.:
        raise ValueError("Insufficient relative foot movement or samples")
    return {"window": window, "samples": len(samples), "travel_cm": round(distance, 2),
            "ankle_forward_range_cm": round(max(offsets) - min(offsets), 2),
            "max_hair_anchor_error_cm": round(max(hair_error), 2)}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--window", type=int, default=1)
    args = parser.parse_args()
    with args.log.open(encoding="utf-8", errors="replace") as log:
        print(json.dumps(measure(log, args.window), indent=2))
