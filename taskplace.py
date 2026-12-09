"""Task placement on a multi-core car computer (CSED331 PBL2, Team 8).

Near-best answer: First-Fit Decreasing (FFD) with start-offset search.

Model
-----
* Task i: runtime C_i, period T_i (integers, same time unit, e.g. ms),
  optional criticality level. A job of task i starts at s_i + k*T_i
  (k = 0, 1, 2, ...) and runs for C_i without interruption.
* No preemption: two tasks may share a core only if their execution
  intervals never overlap, for all k.
* Tasks of different levels never share a core.
* Goal: place every task on a core and choose its offset s_i in [0, T_i)
  so that the number of cores is as small as possible.

Pairwise collision rule (exact)
-------------------------------
For tasks A, B with offsets s_A, s_B, let g = gcd(T_A, T_B) and
r = (s_A - s_B) mod g. Then A and B never overlap  <=>  C_B <= r <= g - C_A.
So some pair of offsets works  <=>  C_A + C_B <= g.

With the offsets fixed, a core is collision-free exactly when every pair on
it passes this test (overlap is a pairwise relation). What is NOT enough is
"C_A + C_B <= g for every pair": the offsets must be chosen jointly. That is
why placing a task means searching for one offset that fits all tasks
already on the core.
"""
from __future__ import annotations

import argparse
import csv
import json
import math
import sys
import time
from dataclasses import dataclass, field, asdict
from typing import Optional


# --------------------------------------------------------------------------
# Data
# --------------------------------------------------------------------------
@dataclass(frozen=True)
class Task:
    name: str
    C: int          # runtime
    T: int          # period
    level: str = ""  # criticality level ("" = no level constraint)

    @property
    def util(self) -> float:
        return self.C / self.T


@dataclass
class Core:
    level: str
    tasks: list = field(default_factory=list)    # list[Task]
    offsets: list = field(default_factory=list)  # list[int], same order

    @property
    def util(self) -> float:
        return sum(t.util for t in self.tasks)


def validate_tasks(tasks: list[Task]) -> None:
    names = set()
    for t in tasks:
        if not (isinstance(t.C, int) and isinstance(t.T, int)):
            raise ValueError(f"{t.name}: C and T must be integers")
        if t.C <= 0 or t.T <= 0:
            raise ValueError(f"{t.name}: C and T must be positive")
        if t.C > t.T:
            raise ValueError(f"{t.name}: runtime {t.C} > period {t.T}, "
                             "cannot run without overlapping itself")
        if t.name in names:
            raise ValueError(f"duplicate task name {t.name}")
        names.add(t.name)


# --------------------------------------------------------------------------
# Collision rule
# --------------------------------------------------------------------------
def pair_ok(Ca: int, Ta: int, sa: int, Cb: int, Tb: int, sb: int) -> bool:
    """True iff A (offset sa) and B (offset sb) never overlap."""
    g = math.gcd(Ta, Tb)
    r = (sa - sb) % g
    return Cb <= r <= g - Ca


def pair_compatible(a: Task, b: Task) -> bool:
    """True iff A and B can share a core for some choice of offsets."""
    return a.level == b.level and a.C + b.C <= math.gcd(a.T, b.T)


def find_offset(core: Core, t: Task) -> Optional[int]:
    """Smallest offset s in [0, T_t) that keeps the core collision-free.

    Only s mod g_j matters for task j on the core (g_j = gcd(T_t, T_j)), and
    every g_j divides T_t, so it is enough to search s in [0, L) with
    L = lcm(g_j) <= T_t. When s fails for task j we jump straight to the next
    value that j allows, so the search skips whole blocked ranges.
    Returns None if no offset works.
    """
    if not core.tasks:
        return 0
    if core.level != t.level:
        return None
    gs = []
    for j in core.tasks:
        g = math.gcd(t.T, j.T)
        if t.C + j.C > g:          # pair can never fit
            return None
        gs.append(g)
    L = 1
    for g in gs:
        L = L * g // math.gcd(L, g)
    s = 0
    while s < L:
        for j, sj, g in zip(core.tasks, core.offsets, gs):
            r = (s - sj) % g
            if not (j.C <= r <= g - t.C):
                s += (j.C - r) % g   # distance to the next allowed residue
                break
        else:
            return s
    return None


class SearchLimit(Exception):
    pass


def assign_offsets(tasks: list[Task], node_limit: int = 20_000):
    """Exact test: can all these tasks share ONE core for some offsets?

    Returns a list of offsets (same order as tasks), None if they provably
    cannot, or raises SearchLimit if the search gave up.

    Backtracking: tasks go in order of period (short first, then long
    runtime first), the first task gets offset 0 (shifting every offset by
    the same amount changes nothing), and each next task tries every offset
    that fits the tasks placed so far. For task i only s mod G_i matters,
    G_i = lcm over the other tasks j of gcd(T_i, T_j), so offsets are
    searched in [0, G_i) only.
    """
    from fractions import Fraction
    n = len(tasks)
    if n == 0:
        return []
    if len({t.level for t in tasks}) > 1:
        return None
    if sum(Fraction(t.C, t.T) for t in tasks) > 1:
        return None
    for i in range(n):
        for j in range(i + 1, n):
            if not pair_compatible(tasks[i], tasks[j]):
                return None
    G = []
    for i in range(n):
        L = 1
        for j in range(n):
            if j != i:
                g = math.gcd(tasks[i].T, tasks[j].T)
                L = L * g // math.gcd(L, g)
        G.append(L)
    order = sorted(range(n), key=lambda i: (tasks[i].T, -tasks[i].C, i))
    offs: list = [None] * n
    nodes = 0

    def rec(k: int) -> bool:
        nonlocal nodes
        if k == n:
            return True
        i = order[k]
        ti = tasks[i]
        if k == 0:
            offs[i] = 0
            return rec(1)
        placed = order[:k]
        s = 0
        while s < G[i]:
            for j in placed:
                tj = tasks[j]
                g = math.gcd(ti.T, tj.T)
                r = (s - offs[j]) % g
                if not (tj.C <= r <= g - ti.C):
                    s += (tj.C - r) % g
                    break
            else:
                nodes += 1
                if nodes > node_limit:
                    raise SearchLimit
                offs[i] = s
                if rec(k + 1):
                    return True
                s += 1
        offs[i] = None
        return False

    return offs if rec(0) else None


# --------------------------------------------------------------------------
# FFD
# --------------------------------------------------------------------------
SORT_KEYS = {
    # longest runtime first: the pair test C_A + C_B <= gcd depends on
    # runtimes, so long tasks are the hardest to fit and go first.
    "runtime": lambda t: (-t.C, -t.util, t.T, t.name),
    # classic bin-packing order: largest utilization first
    "util": lambda t: (-t.util, -t.C, t.T, t.name),
    # input order (plain First-Fit, for comparison)
    "none": None,
}


def ffd(tasks: list[Task], order: str = "runtime", fit: str = "first",
        stats: Optional[dict] = None) -> list[Core]:
    """Place tasks on as few cores as possible.

    order: "runtime" (default), "util" or "none".
    fit:   "first" = first open core that fits (FFD),
           "best"  = fitting core with the highest utilization (BFD).
    """
    validate_tasks(tasks)
    key = SORT_KEYS[order]
    seq = list(tasks) if key is None else sorted(tasks, key=key)
    cores: list[Core] = []
    for t in seq:
        chosen, chosen_offs = None, None
        for c in cores:
            new_offsets = fits(c, t, stats)
            if new_offsets is None:
                continue
            if fit == "first":
                chosen, chosen_offs = c, new_offsets
                break
            if chosen is None or c.util > chosen.util:
                chosen, chosen_offs = c, new_offsets
        if chosen is None:
            chosen, chosen_offs = Core(level=t.level), [0]
            cores.append(chosen)
        chosen.tasks.append(t)
        chosen.offsets = chosen_offs
    if stats is not None:
        stats["cores"] = len(cores)
    return cores


def fits(core: Core, t: Task, stats: Optional[dict] = None):
    """Offsets for core.tasks + [t] if t can join the core, else None.

    1. Quick path: keep the offsets already chosen and look for one offset
       for t (find_offset).
    2. If that fails, re-choose every offset on the core with the exact
       search (assign_offsets). A search that hits its limit counts as
       "does not fit", so every accepted placement is still verified.
    """
    if core.level != t.level:
        return None
    s = find_offset(core, t)
    if s is not None:
        if stats is not None:
            stats["quick"] = stats.get("quick", 0) + 1
        return core.offsets + [s]
    if any(not pair_compatible(t, j) for j in core.tasks):
        return None
    try:
        offs = assign_offsets(core.tasks + [t])
    except SearchLimit:
        if stats is not None:
            stats["gave_up"] = stats.get("gave_up", 0) + 1
        return None
    if offs is not None and stats is not None:
        stats["repacked"] = stats.get("repacked", 0) + 1
    return offs


def improve(cores: list[Core], stats: Optional[dict] = None) -> list[Core]:
    """Optional second pass after FFD: try to empty whole cores.

    Take the least loaded core and move each of its tasks (longest runtime
    first) into another core of the same level, fullest core first, using
    the same exact fits() test. If every task finds a place, the core is
    dropped and the pass starts again; if not, nothing changes and the next
    least loaded core is tried. Stops when no core can be emptied.

    Every move goes through fits(), so the result is always a valid
    placement, and it never uses more cores than the input.
    """
    cores = [Core(c.level, list(c.tasks), list(c.offsets)) for c in cores]
    removed = 0
    while True:
        for i in sorted(range(len(cores)), key=lambda k: cores[k].util):
            work = [Core(c.level, list(c.tasks), list(c.offsets))
                    for k, c in enumerate(cores) if k != i]
            ok = True
            for t in sorted(cores[i].tasks, key=lambda t: (-t.C, -t.util, t.name)):
                for c in sorted((c for c in work if c.level == t.level),
                                key=lambda c: -c.util):
                    offs = fits(c, t)
                    if offs is not None:
                        c.tasks.append(t)
                        c.offsets = offs
                        break
                else:
                    ok = False
                    break
            if ok:
                cores = work
                removed += 1
                break
        else:
            break
    if stats is not None:
        stats["emptied"] = removed
    return cores


# --------------------------------------------------------------------------
# Lower bounds
# --------------------------------------------------------------------------
def util_bound(tasks: list[Task]) -> int:
    """Per level, the busy time of all tasks must fit in the cores' time:
    cores >= sum over levels of ceil(sum C_i / T_i). Exact rational sum."""
    from fractions import Fraction
    per_level: dict[str, Fraction] = {}
    for t in tasks:
        per_level[t.level] = per_level.get(t.level, Fraction(0)) + Fraction(t.C, t.T)
    return sum(math.ceil(u) for u in per_level.values())


def clique_bound(tasks: list[Task], node_limit: int = 200_000) -> tuple[int, list[str], bool]:
    """Largest set of tasks that pairwise cannot share a core
    (C_A + C_B > gcd(T_A, T_B)); call it on one level at a time. Each of them needs its
    own core, so its size is a lower bound.

    Bron-Kerbosch with pivoting. If the search hits node_limit it stops and
    returns the best clique found so far, which is still a valid bound.
    Returns (size, task names, exact?).
    """
    n = len(tasks)
    adj = [set() for _ in range(n)]
    for i in range(n):
        for j in range(i + 1, n):
            if not pair_compatible(tasks[i], tasks[j]):
                adj[i].add(j)
                adj[j].add(i)
    best: list[int] = []
    nodes = 0
    exact = True

    def bk(R, P, X):
        nonlocal best, nodes, exact
        nodes += 1
        if nodes > node_limit:
            exact = False
            return
        if not P and not X:
            if len(R) > len(best):
                best = R[:]
            return
        if len(R) + len(P) <= len(best):
            return
        u = max(P | X, key=lambda v: len(adj[v] & P))
        for v in list(P - adj[u]):
            bk(R + [v], P & adj[v], X & adj[v])
            P = P - {v}
            X = X | {v}
            if not exact:
                return

    bk([], set(range(n)), set())
    return len(best), [tasks[i].name for i in best], exact


def lower_bound(tasks: list[Task]) -> dict:
    """Cores of different levels are separate, so the bound is taken per
    level and summed: sum over levels of max(utilization bound, largest
    incompatible group). "per_level" lists both numbers for every level."""
    from fractions import Fraction
    levels = sorted({t.level for t in tasks})
    total, ub_sum, cb_sum, members, exact = 0, 0, 0, [], True
    per_level = []
    for lv in levels:
        ts = [t for t in tasks if t.level == lv]
        u = sum(Fraction(t.C, t.T) for t in ts)
        ub = util_bound(ts)
        cb, mem, ex = clique_bound(ts)
        total += max(ub, cb)
        ub_sum += ub
        cb_sum += cb
        members += mem
        exact &= ex
        per_level.append({"level": lv, "tasks": len(ts), "utilization": round(float(u), 4),
                          "util_bound": ub, "clique_bound": cb, "bound": max(ub, cb)})
    return {"util_bound": ub_sum, "clique_bound": cb_sum, "clique": members,
            "clique_exact": exact, "lower_bound": total, "per_level": per_level}


# --------------------------------------------------------------------------
# I/O
# --------------------------------------------------------------------------
ALIASES = {
    "name": {"name", "task", "id"},
    "C": {"c", "runtime", "exec", "execution", "wcet", "time"},
    "T": {"t", "period"},
    "level": {"level", "criticality", "priority"},
}


def load_tasks(path: str) -> list[Task]:
    """Read tasks from CSV (header: name,C,T[,level]) or JSON
    (list of {"name","C","T"[,"level"]}). Column names are case-insensitive
    and a few aliases are accepted (runtime, period, ...)."""
    if path.endswith(".json"):
        with open(path) as f:
            rows = json.load(f)
    else:
        with open(path, newline="") as f:
            rows = [r for r in csv.DictReader(
                (line for line in f if line.strip() and not line.startswith("#")))]
    tasks = []
    for i, row in enumerate(rows):
        lower = {k.strip().lower(): v for k, v in row.items() if k}
        def get(field_, default=None):
            for k in ALIASES[field_]:
                if k in lower and str(lower[k]).strip() != "":
                    return str(lower[k]).strip()
            return default
        C, T = get("C"), get("T")
        if C is None or T is None:
            raise ValueError(f"row {i + 1}: needs runtime and period columns")
        tasks.append(Task(get("name", f"t{i + 1}"), int(C), int(T), get("level", "")))
    return tasks


def result_dict(tasks: list[Task], cores: list[Core], lb: dict, seconds: float) -> dict:
    return {
        "cores": len(cores),
        **lb,
        "gap": len(cores) - lb["lower_bound"],
        "cores_per_level": {lv["level"]: sum(1 for c in cores if c.level == lv["level"])
                            for lv in lb["per_level"]},
        "seconds": round(seconds, 4),
        "placement": [
            {"core": k, "level": c.level, "util": round(c.util, 4),
             "tasks": [{"name": t.name, "C": t.C, "T": t.T, "offset": s}
                       for t, s in zip(c.tasks, c.offsets)]}
            for k, c in enumerate(cores)
        ],
    }


def print_result(res: dict) -> None:
    for c in res["placement"]:
        lvl = f" [{c['level']}]" if c["level"] else ""
        items = ", ".join(f"{t['name']}(C={t['C']},T={t['T']},s={t['offset']})"
                          for t in c["tasks"])
        print(f"core {c['core']}{lvl} util={c['util']:.2f}: {items}")
    exact = "" if res["clique_exact"] else " (search cut off)"
    print()
    print("level      tasks  utilization  util bound  incompatible group  bound  cores")
    for lv in res["per_level"]:
        name = lv["level"] or "-"
        print(f"{name:<10} {lv['tasks']:>5}  {lv['utilization']:>11.2f}  {lv['util_bound']:>10}"
              f"  {lv['clique_bound']:>18}  {lv['bound']:>5}  {res['cores_per_level'][lv['level']]:>5}")
    print(f"cores used      : {res['cores']}")
    print(f"lower bound     : {res['lower_bound']}  "
          f"(per level: utilization {res['util_bound']}, incompatible group {res['clique_bound']}{exact})")
    print(f"gap to bound    : {res['gap']}"
          + ("  -> optimal (no placement can use fewer cores)" if res["gap"] == 0 else ""))


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="FFD task placement with offset search")
    ap.add_argument("file", help="task file (.csv or .json)")
    ap.add_argument("--order", choices=list(SORT_KEYS), default="runtime")
    ap.add_argument("--fit", choices=["first", "best"], default="first")
    ap.add_argument("--json", action="store_true", help="print result as JSON")
    ap.add_argument("--no-check", action="store_true", help="skip the simulation check")
    ap.add_argument("--improve", action="store_true",
                    help="after FFD, try to empty whole cores (slower, never worse)")
    args = ap.parse_args(argv)

    tasks = load_tasks(args.file)
    t0 = time.perf_counter()
    cores = ffd(tasks, order=args.order, fit=args.fit)
    ffd_cores = len(cores)
    if args.improve:
        cores = improve(cores)
    secs = time.perf_counter() - t0
    res = result_dict(tasks, cores, lower_bound(tasks), secs)
    res["ffd_cores"] = ffd_cores

    if not args.no_check:
        from checker import check_placement
        errors = check_placement(tasks, cores)
        res["check"] = "ok" if not errors else errors
    if args.json:
        print(json.dumps(res, indent=2))
    else:
        print_result(res)
        if args.improve:
            print(f"FFD alone       : {ffd_cores} cores, after emptying cores: {res['cores']}")
        if "check" in res:
            print(f"simulation check: {'ok' if res['check'] == 'ok' else res['check']}")
    return 0 if res.get("check", "ok") == "ok" else 1


if __name__ == "__main__":
    sys.exit(main())
