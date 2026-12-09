import math
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, ROOT)

from checker import check_placement, core_overlaps  # noqa: E402
from gen import generate  # noqa: E402
from taskplace import (Task, assign_offsets, ffd, improve, load_tasks,  # noqa: E402
                       lower_bound, pair_ok)
from bench import optimum  # noqa: E402


def ex(name):
    return load_tasks(os.path.join(ROOT, "examples", name))


class PairRule(unittest.TestCase):
    def test_rule_matches_simulation(self):
        """gcd rule == brute-force simulation for all small cases."""
        for Ta in range(1, 9):
            for Tb in range(1, 9):
                g = math.gcd(Ta, Tb)
                for Ca in range(1, Ta + 1):
                    for Cb in range(1, Tb + 1):
                        any_fit = False
                        for sa in range(Ta):
                            for sb in range(Tb):
                                sim = core_overlaps([("a", Ca, Ta, sa), ("b", Cb, Tb, sb)]) == []
                                self.assertEqual(pair_ok(Ca, Ta, sa, Cb, Tb, sb), sim,
                                                 (Ca, Ta, sa, Cb, Tb, sb))
                                any_fit |= sim
                        self.assertEqual(any_fit, Ca + Cb <= g)

    def test_periods_4_6(self):
        self.assertFalse(any(pair_ok(2, 4, a, 2, 6, b) for a in range(4) for b in range(6)))


class ExactCoreTest(unittest.TestCase):
    def test_pairwise_trap_is_infeasible(self):
        self.assertIsNone(assign_offsets(ex("pairwise_trap.csv")))

    def test_assign_matches_bruteforce(self):
        """assign_offsets finds offsets iff brute force over all offsets does."""
        import itertools
        import random
        rng = random.Random(7)
        for _ in range(300):
            k = rng.randint(2, 4)
            ts = []
            for i in range(k):
                T = rng.choice([2, 3, 4, 6, 8, 12])
                ts.append(Task(f"t{i}", rng.randint(1, max(1, T // 2)), T))
            offs = assign_offsets(ts)
            brute = any(core_overlaps([(t.name, t.C, t.T, s) for t, s in zip(ts, o)]) == []
                        for o in itertools.product(*[range(t.T) for t in ts]))
            self.assertEqual(offs is not None, brute, ts)
            if offs is not None:
                self.assertEqual(core_overlaps([(t.name, t.C, t.T, s)
                                                for t, s in zip(ts, offs)]), [])


class FFD(unittest.TestCase):
    def test_examples(self):
        expect = {"car13.csv": 4, "car13_nolevel.csv": 4,
                  "gcd_clash.csv": 2, "pairwise_trap.csv": 2}
        for f, n in expect.items():
            ts = ex(f)
            cores = ffd(ts)
            self.assertEqual(check_placement(ts, cores), [], f)
            self.assertEqual(len(cores), n, f)
            self.assertGreaterEqual(len(cores), lower_bound(ts)["lower_bound"], f)

    def test_random_always_valid(self):
        for seed in range(30):
            for levels in (None, ["high", "low"]):
                rows = generate(30, seed, levels=levels)
                ts = [Task(r["name"], r["C"], r["T"], r["level"]) for r in rows]
                for order in ("runtime", "util"):
                    for fit in ("first", "best"):
                        cores = ffd(ts, order=order, fit=fit)
                        self.assertEqual(check_placement(ts, cores), [])
                        self.assertGreaterEqual(len(cores), lower_bound(ts)["lower_bound"])

    def test_close_to_optimum_small(self):
        for seed in range(15):
            rows = generate(7, seed)
            ts = [Task(r["name"], r["C"], r["T"]) for r in rows]
            opt = optimum(ts)
            self.assertGreaterEqual(opt, lower_bound(ts)["lower_bound"])
            self.assertLessEqual(len(ffd(ts)) - opt, 1)

    def test_improve_valid_and_never_worse(self):
        for seed in range(20):
            for levels in (None, ["high", "low"]):
                rows = generate(40, seed, levels=levels)
                ts = [Task(r["name"], r["C"], r["T"], r["level"]) for r in rows]
                cores = ffd(ts)
                better = improve(cores)
                self.assertEqual(check_placement(ts, better), [])
                self.assertLessEqual(len(better), len(cores))
                self.assertGreaterEqual(len(better), lower_bound(ts)["lower_bound"])

    def test_bound_per_level_adds_up(self):
        ts = ex("car13.csv")
        lb = lower_bound(ts)
        self.assertEqual(sum(lv["bound"] for lv in lb["per_level"]), lb["lower_bound"])
        self.assertEqual({lv["level"] for lv in lb["per_level"]}, {"high", "mid", "low"})

    def test_bad_input(self):
        with self.assertRaises(ValueError):
            ffd([Task("x", 5, 4)])


if __name__ == "__main__":
    unittest.main()
