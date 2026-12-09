# Task Placement on a Multi-core Car Computer: First-Fit Decreasing

CSED331 PBL2, Team 8. This part is the **near-best answer**: a fast greedy
algorithm that places periodic tasks on as few cores as possible, plus an
independent checker and lower bounds to measure how close it gets.

Pure Python 3.9+, standard library only.

## Problem

- Task *i* has a runtime `C_i` and a fixed period `T_i` (integers, same unit,
  e.g. ms) and optionally a criticality level.
- Job *k* of task *i* starts at `s_i + k*T_i` and runs for `C_i` without
  being interrupted (no preemption). The offset `s_i` in `[0, T_i)` is ours
  to choose.
- Two jobs on the same core may never overlap in time.
- Tasks of different levels never share a core (leave the `level` column
  empty to switch this off).
- Goal: the fewest cores.

## Collision rule for two tasks

Let `g = gcd(T_A, T_B)` and `r = (s_A - s_B) mod g`.

```
A and B never overlap   <=>   C_B <= r <= g - C_A
some offsets work       <=>   C_A + C_B <= g
```

Why: the gaps between the start of a job of A and the start of a job of B
take exactly the values congruent to `s_A - s_B` modulo `g` (Bezout). So,
seen from the nearest earlier B start, A starts `r` later and the next B
starts `g - r` after that. No overlap means B's job is over before A starts
(`r >= C_B`) and A's job is over before the next B start (`r + C_A <= g`). Example: periods 4 and 6 give
`g = 2`, so two tasks with runtime 2 can never share a core, whatever the
offsets.

With the offsets fixed, a core is collision-free exactly when every pair on
it passes the rule. But "`C_A + C_B <= g` for every pair" is **not** enough
for three or more tasks, because the offsets have to be chosen together.
`examples/pairwise_trap.csv` shows this: tasks (C, T) = (1, 2), (1, 4),
(1, 6) fit pairwise and use only 92% of a core, but they cannot share one.

## How this fits the team's model and earlier work

- **Team decisions (class meetings 11/30, 12/2, 12/7, 12/9):** periods are
  fixed, tasks are never interrupted, each task stays on one core so only its
  start time has to be chosen, levels split the cores, linked tasks are left
  out for now, and runtimes stay different (the 1 ms idea is supported too,
  see the 400-task tables). All of these match this code.
- **Pair rule vs. class discussion:** for runtimes of 1 the rule reduces to
  "collision iff `s_A - s_B` is a multiple of `gcd(T_A, T_B)`", which is the
  start-time test discussed on 12/9. Coprime periods (`gcd = 1`) can never
  share a core, as said in class. But periods that are not multiples of each
  other *can* share a core when `C_A + C_B <= gcd`: periods 4 and 6 with
  runtimes 1 and 1 fit (`gcd = 2`).
- **Earlier work:** Korst, Aarts, Lenstra and Wessels, *Periodic
  multiprocessor scheduling* (Eindhoven University of Technology, Memorandum
  COSOR 90-49, 1990) study this exact setting: strictly periodic,
  non-preemptive executions with free start times, minimise processors. Their
  Theorem 2 is the pair condition `gcd(p_i, p_j) >= e_i + e_j`, and they show
  the problem is NP-complete in the strong sense, which is why a heuristic
  plus a lower bound is the right tool for large inputs.

## Algorithm

```
sort tasks by runtime, longest first (ties: higher utilization, shorter period)
for each task t in that order:
    for each open core c of t's level, in opening order:
        if fits(c, t): put t on c (with the offsets fits returned); next task
    open a new core with t at offset 0

fits(c, t):
    1. quick path: keep the offsets on c, find the smallest offset s for t
       that passes the pair rule with every task on c
    2. if none: re-choose all offsets on c + t with an exact search
    3. if neither works: t does not fit on c
```

**Why longest runtime first.** Whether two tasks can share a core depends on
`C_A + C_B <= gcd(T_A, T_B)`, which is about runtimes, not utilization. Long
tasks have the fewest places to go, so they are placed while cores are still
empty, and short tasks fill the holes later. This is the "decreasing" in FFD.
The benchmark below shows it beats ordering by utilization and plain input
order.

**Quick offset search.** For a task *j* already on the core, only
`s mod g_j` matters (`g_j = gcd(T_t, T_j)`), and every `g_j` divides `T_t`,
so it is enough to search `s` in `[0, L)` with `L = lcm(g_j)`. When `s`
fails against task *j*, the search jumps straight to the next residue that
*j* allows, skipping whole blocked ranges.

**Exact search (step 2).** Greedy offsets can waste room: with the first
choice, a core holding three period-40 tasks back to back has no place left
for a period-20 task, even though a different spacing would fit all four.
So when the quick path fails, `assign_offsets` re-decides every offset on the
core by backtracking:

- check first that the total utilization is at most 1 and every pair has
  `C_A + C_B <= g` (otherwise stop: impossible);
- place tasks in order of period (short first), the first at offset 0
  (shifting every offset by the same amount changes nothing);
- each next task tries every offset that fits the tasks already placed; for
  task *i* only `s mod G_i` matters, `G_i = lcm_j gcd(T_i, T_j)`.

This test is exact: it says yes if and only if some offsets exist. A search
that exceeds 20,000 nodes is treated as "does not fit", so a placement is
only ever accepted after it has been verified.

## Lower bound

Cores of different levels are separate, so for each level take the larger of

1. **Utilization:** `ceil(sum C_i / T_i)`. Each core can be busy at most 100%
   of the time.
2. **Incompatible group:** the largest set of tasks in which every pair has
   `C_A + C_B > gcd(T_A, T_B)`. Each of them needs its own core. Found with
   Bron-Kerbosch (exact for these sizes; if it is cut off, the clique found so
   far is still a valid bound).

and add these over the levels. FFD's result minus this bound is an upper
limit on how far FFD is from the optimum.

## Correctness and running time

- **Valid output.** A task joins a core only after `fits` has produced
  offsets that pass the exact pair rule against every other task on that
  core. Levels are never mixed. Every task is placed once (a new core always
  accepts it). `checker.py` re-checks every core by simulating all jobs over
  the hyperperiod `lcm(T)`, without using the gcd rule.
- **Running time.** Sorting is O(n log n). Each task tries at most m cores.
  The quick path costs O(k) per tried offset for a core with k tasks, and
  jumps keep the number of tried offsets small. The exact search is
  exponential in the worst case (choosing offsets for non-preemptive periodic
  tasks is NP-hard), which is why it has a node limit; on the random sets
  below a 100-task instance takes about half a second.
- **Not always optimal.** FFD never moves a task to another core after
  placing it. On 50 random 9-task sets it matched the true optimum 49 times
  and was one core over once.

## Files

| file | what it does |
|---|---|
| `taskplace.py` | model, pair rule, offset search, exact core test, FFD, lower bounds, CLI |
| `checker.py` | independent hyperperiod simulation of a placement |
| `gen.py` | random task-set generator |
| `bench.py` | benchmark used for the tables below (includes an exact optimum for small sets, only for checking) |
| `examples/` | task sets in CSV |
| `tests/` | unit tests |

## Input format

CSV with a header; lines starting with `#` are ignored.

```
name,C,T,level
radar,4,20,high
brake,2,10,high
media,20,80,low
```

- `C` = runtime, `T` = period, both positive integers with `C <= T`.
- `level` is optional; leave it out to allow any two tasks on one core.
- Aliases are accepted: `runtime`/`wcet` for `C`, `period` for `T`,
  `criticality` for `level`.
- JSON works too: a list of `{"name": ..., "C": ..., "T": ..., "level": ...}`.

## How to run

```bash
python3 taskplace.py examples/car13.csv             # placement + bound + check
python3 taskplace.py examples/car13.csv --json      # same, as JSON (for plots)
python3 taskplace.py file.csv --order util          # sort by utilization instead
python3 taskplace.py file.csv --fit best            # best-fit instead of first-fit
python3 gen.py -n 50 --seed 3 --levels high,mid,low > my.csv
python3 gen.py --car --seed 2 > car.csv             # 400 car-like tasks, 3 levels
python3 -m unittest discover -s tests -v
python3 bench.py                                    # about 1-2 minutes
python3 bench.py car400                             # 400-task tables, about 7 minutes
```

The exit code is 1 if the simulation check finds a problem.

## Results

### Example: 13 car tasks, 3 levels (`examples/car13.csv`, ms)

| level | tasks (C/T) |
|---|---|
| high | radar 4/20, crash check 6/20, brake 2/10, steering 5/20, ABS 3/10 |
| mid | lidar 8/40, lane keeping 10/40, speed 4/20, cruise 6/40 |
| low | navigation 10/80, media 20/80, climate 5/40, logging 8/40 |

```
core 0 [low]  util=0.70: media(s=13), navigation(s=53), logging(s=0), climate(s=8)
core 1 [mid]  util=0.80: lane_keeping(s=4), lidar(s=24), cruise(s=14), speed(s=0)
core 2 [high] util=0.75: crash_check(s=0), steering(s=6), radar(s=11)
core 3 [high] util=0.50: abs(s=0), brake(s=3)
cores used : 4    lower bound : 4    (optimal)
```

Core 1 is where the exact search matters: the quick path had already put the
three period-40 tasks back to back, leaving no place for `speed` (period 20).
Re-choosing the offsets fits all four, saving a core. Without step 2 the same
input needs 6 cores.

| example | cores | lower bound |
|---|---|---|
| `car13.csv` (3 levels) | 4 | 4 |
| `car13_nolevel.csv` | 4 | 3 |
| `gcd_clash.csv` (periods 4 and 6, runtimes 2 and 2) | 2 | 2 |
| `pairwise_trap.csv` | 2 | 1 (optimum is 2; the bound is not tight here) |
| `random50.csv` | 10 | 10 |
| `car400.csv` (400 tasks, 3 levels) | 56 | 55 |

### 400 car-like tasks

`gen.py --car` makes 400 tasks in three levels: 120 high (brake, ABS,
steering, airbag, radar, camera, ... with periods 5/10/20 ms), 140 mid
(engine, lane keeping, cruise, ... 10/15/20/30/40 ms) and 140 low (media,
navigation, climate, ... 20/30/40 ms), runtimes up to 20-25% of the period.
Periods stay at or below 40 ms, the scale discussed in class.
`examples/car400.csv` is seed 1.

| seed | cores | lower bound | gap | time (s) | searches cut off | check |
|---|---|---|---|---|---|---|
| 1 | 56 | 55 | 1 | 9.9 | 79 | ok |
| 2 | 56 | 55 | 1 | 7.1 | 51 | ok |
| 3 | 56 | 54 | 2 | 12.7 | 114 | ok |
| 4 | 55 | 55 | 0 | 8.2 | 68 | ok |
| 5 | 56 | 55 | 1 | 8.5 | 59 | ok |
| 6 | 55 | 55 | 0 | 9.1 | 47 | ok |
| 7 | 57 | 56 | 1 | 9.5 | 83 | ok |
| 8 | 56 | 56 | 0 | 10.3 | 83 | ok |
| 9 | 56 | 55 | 1 | 9.2 | 54 | ok |
| 10 | 55 | 55 | 0 | 8.9 | 58 | ok |

Same 10 sets with every runtime set to 1 ms (the simplification floated on 12/9):

| seed | cores | lower bound | gap | time (s) | searches cut off | check |
|---|---|---|---|---|---|---|
| 1 | 28 | 28 | 0 | 46.3 | 125 | ok |
| 2 | 28 | 27 | 1 | 35.7 | 123 | ok |
| 3 | 28 | 27 | 1 | 40.7 | 129 | ok |
| 4 | 29 | 28 | 1 | 29.7 | 158 | ok |
| 5 | 29 | 28 | 1 | 21.2 | 125 | ok |
| 6 | 28 | 27 | 1 | 33.9 | 139 | ok |
| 7 | 30 | 29 | 1 | 40.8 | 140 | ok |
| 8 | 29 | 27 | 2 | 27.5 | 142 | ok |
| 9 | 29 | 29 | 0 | 27.0 | 145 | ok |
| 10 | 29 | 28 | 1 | 34.4 | 111 | ok |

Every placement passed the simulation check, and FFD is within 2 cores of
the lower bound (at most 4% over) in all 20 sets. "Searches cut off" counts
exact re-packs that hit the node limit and were treated as "does not fit";
they can only cost cores, never correctness. With all runtimes at 1 ms the
cores hold many more tasks each, so the exact search is slower.

### Random sets

Periods drawn from {5, 10, 20, 40, 50, 100, 200} ms, runtime uniform in
`[1, 0.3*T]`. 20 seeds per row. "invalid" counts placements the simulation
rejected.

| n | order | levels | avg cores / bound | max gap | gap 0 | avg time (s) | invalid |
|---|---|---|---|---|---|---|---|
| 20 | runtime | - | 1.155 | 2 | 8/20 | 0.008 | 0 |
| 20 | runtime | 3 | 1.046 | 1 | 14/20 | 0.000 | 0 |
| 20 | util | - | 1.190 | 2 | 9/20 | 0.005 | 0 |
| 20 | util | 3 | 1.059 | 1 | 12/20 | 0.000 | 0 |
| 20 | none | - | 1.349 | 3 | 2/20 | 0.033 | 0 |
| 20 | none | 3 | 1.112 | 2 | 7/20 | 0.001 | 0 |
| 50 | runtime | - | 1.061 | 2 | 10/20 | 0.122 | 0 |
| 50 | runtime | 3 | 1.188 | 4 | 2/20 | 0.029 | 0 |
| 50 | util | - | 1.072 | 1 | 7/20 | 0.068 | 0 |
| 50 | util | 3 | 1.242 | 5 | 0/20 | 0.006 | 0 |
| 50 | none | - | 1.212 | 4 | 0/20 | 0.379 | 0 |
| 50 | none | 3 | 1.403 | 6 | 0/20 | 0.054 | 0 |
| 100 | runtime | - | 1.020 | 1 | 13/20 | 0.495 | 0 |
| 100 | runtime | 3 | 1.130 | 4 | 0/20 | 0.173 | 0 |
| 100 | util | - | 1.039 | 1 | 6/20 | 0.853 | 0 |
| 100 | util | 3 | 1.174 | 4 | 0/20 | 0.145 | 0 |
| 100 | none | - | 1.133 | 3 | 0/20 | 1.050 | 0 |
| 100 | none | 3 | 1.318 | 8 | 0/20 | 0.333 | 0 |

Against the true optimum (exact branch-and-bound, 50 random 9-task sets),
FFD was optimal in 49 and one core over in 1.

Takeaways:

- Longest-runtime-first is the best order in almost every row.
- The gap to the bound shrinks as n grows without levels (1.02 at n = 100),
  so FFD is close to optimal there.
- With three levels the gap is larger. Part of that is the bound: each level
  is smaller, and the bound ignores offset conflicts between three or more
  tasks (as in `pairwise_trap.csv`), so the true optimum is likely between
  the two numbers.

## Not covered yet

- Linked tasks (chains A -> B -> C within a time limit) were dropped from the
  model for now (class of 12/9).
- The team's shared task example file is not in this repo yet; any CSV in the
  format above can be run as is.
