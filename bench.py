"""Benchmark: FFD vs lower bound on random task sets, and vs the true
optimum on small sets (exact branch-and-bound, only for checking quality).

    python3 bench.py            # prints the tables used in README.md
"""
from __future__ import annotations

import statistics
import sys
import time

from checker import check_placement
from gen import generate
from taskplace import (SearchLimit, Task, assign_offsets, ffd, lower_bound)


def optimum(tasks: list[Task], node_limit: int = 1_000_000) -> int:
    """Fewest cores, by branch-and-bound over groupings (small n only)."""
    order = sorted(tasks, key=lambda t: (-t.C, t.T))
    best = [len(tasks)]
    cache: dict = {}

    def ok(group):
        key = frozenset(t.name for t in group)
        if key not in cache:
            try:
                cache[key] = assign_offsets(group, node_limit=node_limit) is not None
            except SearchLimit:
                raise RuntimeError("optimum search too large")
        return cache[key]

    def rec(i, groups):
        if len(groups) >= best[0]:
            return
        if i == len(order):
            best[0] = len(groups)
            return
        t = order[i]
        for g in groups:
            g.append(t)
            if ok(g):
                rec(i + 1, groups)
            g.pop()
        groups.append([t])
        rec(i + 1, groups)
        groups.pop()

    rec(0, [])
    return best[0]


def to_tasks(rows):
    return [Task(r["name"], r["C"], r["T"], r["level"]) for r in rows]


def small_vs_optimum(n=9, trials=50, umax=0.3):
    hit = 0
    worse = []
    for seed in range(trials):
        ts = to_tasks(generate(n, seed, umax=umax))
        f = len(ffd(ts))
        o = optimum(ts)
        hit += f == o
        worse.append(f - o)
    return hit, trials, max(worse)


def large_vs_bound(n, trials=20, umax=0.3, levels=None, order="runtime"):
    gaps, ratios, times, bad = [], [], [], 0
    for seed in range(trials):
        ts = to_tasks(generate(n, 1000 + seed, umax=umax, levels=levels))
        t0 = time.perf_counter()
        cores = ffd(ts, order=order)
        times.append(time.perf_counter() - t0)
        lb = lower_bound(ts)["lower_bound"]
        gaps.append(len(cores) - lb)
        ratios.append(len(cores) / lb)
        bad += bool(check_placement(ts, cores))
    return (statistics.mean(ratios), max(gaps), sum(g == 0 for g in gaps),
            statistics.mean(times), bad)


def main():
    print("FFD vs optimum (random sets, n = 9, 50 seeds)")
    hit, trials, worst = small_vs_optimum()
    print(f"  FFD optimal in {hit}/{trials}, worst extra cores {worst}\n")

    print("FFD vs lower bound (20 seeds each)")
    print("| n | order | levels | avg cores / bound | max gap | gap 0 | avg time (s) | invalid |")
    print("|---|---|---|---|---|---|---|---|")
    for n in (20, 50, 100):
        for order in ("runtime", "util", "none"):
            for levels in (None, ["high", "mid", "low"]):
                r, g, z, t, bad = large_vs_bound(n, levels=levels, order=order)
                lv = "3" if levels else "-"
                print(f"| {n} | {order} | {lv} | {r:.3f} | {g} | {z}/20 | {t:.3f} | {bad} |")
        sys.stdout.flush()


if __name__ == "__main__" and len(sys.argv) == 1:
    main()


def car400_table(seeds=range(1, 11)):
    """FFD, then FFD + emptying cores (improve), on the car-like 400-task
    profile (gen.py --car), against the lower bound."""
    from gen import generate_car
    from taskplace import improve
    rows = []
    for seed in seeds:
        ts = to_tasks(generate_car(seed=seed))
        t0 = time.perf_counter()
        cores = ffd(ts)
        t_ffd = time.perf_counter() - t0
        better = improve(cores)
        t_all = time.perf_counter() - t0
        lb = lower_bound(ts)["lower_bound"]
        ok = not check_placement(ts, cores) and not check_placement(ts, better)
        rows.append((seed, len(cores), len(better), lb, t_ffd, t_all, ok))
    return rows


if __name__ == "__main__" and len(sys.argv) > 1 and sys.argv[1] == "car400":
    print("| seed | FFD | FFD + emptying | lower bound | optimum | FFD time (s) | total time (s) | check |")
    print("|---|---|---|---|---|---|---|---|")
    for s_, f, b, lb, tf, ta, ok in car400_table():
        opt = str(lb) if b == lb else f"{lb} or {b}" if b == lb + 1 else f"{lb}..{b}"
        print(f"| {s_} | {f} | {b} | {lb} | {opt} | {tf:.1f} | {ta:.1f} | {'ok' if ok else 'FAIL'} |")
