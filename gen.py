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


def main(argv=None):
    ap = argparse.ArgumentParser(description="generate a random task set (CSV to stdout)")
    ap.add_argument("-n", type=int, default=20)
    ap.add_argument("--seed", type=int, default=0)
    ap.add_argument("--umax", type=float, default=0.3)
    ap.add_argument("--levels", default="", help="comma-separated, e.g. high,mid,low")
    a = ap.parse_args(argv)
    levels = [x for x in a.levels.split(",") if x] or None
    w = csv.DictWriter(sys.stdout, fieldnames=["name", "C", "T", "level"])
    w.writeheader()
    w.writerows(generate(a.n, a.seed, umax=a.umax, levels=levels))


if __name__ == "__main__":
    main()
