"""Random task-set generator.

Periods are drawn from a harmonic-ish automotive set (ms); runtimes are
integers in [1, max(1, floor(umax * T))]."""
from __future__ import annotations

import argparse
import csv
import random
import sys

PERIODS = [5, 10, 20, 40, 50, 100, 200]


def generate(n: int, seed: int = 0, periods=PERIODS, umax: float = 0.3,
             levels=None):
    rng = random.Random(seed)
    out = []
    for i in range(n):
        T = rng.choice(periods)
        C = rng.randint(1, max(1, int(umax * T)))
        lvl = rng.choice(levels) if levels else ""
        out.append({"name": f"t{i + 1}", "C": C, "T": T, "level": lvl})
    return out


# Car-like profile: subsystems grouped by criticality level, periods in ms
# (at most 40 ms, as discussed in class), integer runtimes.
CAR_PROFILE = {
    "high": (["brake", "abs", "steering", "airbag", "radar", "camera", "crash_check", "esc"],
             [5, 10, 20], 0.25),
    "mid": (["engine", "transmission", "lane_keep", "cruise", "lidar", "battery", "parking", "speed"],
            [10, 15, 20, 30, 40], 0.2),
    "low": (["media", "navigation", "climate", "seat", "lights", "logging", "diagnostics", "telematics"],
            [20, 30, 40], 0.2),
}


def generate_car(n_per_level=None, seed: int = 0):
    """n_per_level: dict level -> count (default 120/140/140 = 400 tasks)."""
    n_per_level = n_per_level or {"high": 120, "mid": 140, "low": 140}
    rng = random.Random(seed)
    out = []
    for lvl, n in n_per_level.items():
        names, periods, umax = CAR_PROFILE[lvl]
        count: dict = {}
        for _ in range(n):
            sub = rng.choice(names)
            count[sub] = count.get(sub, 0) + 1
            T = rng.choice(periods)
            C = rng.randint(1, max(1, int(umax * T)))
            out.append({"name": f"{sub}_{count[sub]:02d}", "C": C, "T": T, "level": lvl})
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description="generate a random task set (CSV to stdout)")
    ap.add_argument("-n", type=int, default=20)
    ap.add_argument("--seed", type=int, default=0)
    ap.add_argument("--umax", type=float, default=0.3)
    ap.add_argument("--levels", default="", help="comma-separated, e.g. high,mid,low")
    ap.add_argument("--car", action="store_true",
                    help="car-like profile (ignores -n/--umax/--levels): 400 tasks in 3 levels")
    a = ap.parse_args(argv)
    if a.car:
        w = csv.DictWriter(sys.stdout, fieldnames=["name", "C", "T", "level"])
        w.writeheader()
        w.writerows(generate_car(seed=a.seed))
        return
    levels = [x for x in a.levels.split(",") if x] or None
    w = csv.DictWriter(sys.stdout, fieldnames=["name", "C", "T", "level"])
    w.writeheader()
    w.writerows(generate(a.n, a.seed, umax=a.umax, levels=levels))


if __name__ == "__main__":
    main()
