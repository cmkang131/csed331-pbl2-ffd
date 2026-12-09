"""Independent check of a placement by simulating each core over its
hyperperiod. It does not use the gcd rule, so it also tests that rule."""
from __future__ import annotations

import math

MAX_JOBS = 5_000_000


def core_overlaps(items, max_jobs: int = MAX_JOBS):
    """items: list of (name, C, T, offset). Returns a list of overlap
    descriptions (empty = collision-free), or None if the hyperperiod is too
    long to simulate."""
    if not items:
        return []
    H = 1
    for _, _, T, _ in items:
        H = H * T // math.gcd(H, T)
    if sum(H // T for _, _, T, _ in items) > max_jobs:
        return None
    jobs = []
    for name, C, T, s in items:
        for k in range(H // T):
            st = s + k * T          # s < T, so st < H
            jobs.append((st, st + C, name))
    jobs.sort()
    bad = []
    # time is a circle of length H: check neighbours and the wrap-around
    for (s1, e1, n1), (s2, _, n2) in zip(jobs, jobs[1:] + [(jobs[0][0] + H, 0, jobs[0][2])]):
        if s2 < e1:
            bad.append(f"{n1} [{s1},{e1}) overlaps {n2} at {s2 % H} (H={H})")
            if len(bad) >= 5:
                break
    return bad


def check_placement(tasks, cores) -> list[str]:
    """Returns a list of problems; empty list means the placement is valid."""
    errors = []
    seen = []
    for k, c in enumerate(cores):
        if len(c.tasks) != len(c.offsets):
            errors.append(f"core {k}: tasks/offsets length mismatch")
            continue
        levels = {t.level for t in c.tasks}
        if len(levels) > 1:
            errors.append(f"core {k}: mixes levels {sorted(levels)}")
        for t, s in zip(c.tasks, c.offsets):
            seen.append(t.name)
            if not (0 <= s < t.T):
                errors.append(f"core {k}: {t.name} offset {s} not in [0,{t.T})")
        items = [(t.name, t.C, t.T, s) for t, s in zip(c.tasks, c.offsets)]
        bad = core_overlaps(items)
        if bad is None:
            # hyperperiod too long: fall back to the exact pairwise rule
            from taskplace import pair_ok
            for i in range(len(items)):
                for j in range(i + 1, len(items)):
                    a, b = items[i], items[j]
                    if not pair_ok(a[1], a[2], a[3], b[1], b[2], b[3]):
                        errors.append(f"core {k}: {a[0]} overlaps {b[0]} (pair rule)")
        else:
            errors.extend(f"core {k}: {m}" for m in bad)
    names = sorted(t.name for t in tasks)
    if sorted(seen) != names:
        errors.append("placement does not contain every task exactly once")
    return errors
