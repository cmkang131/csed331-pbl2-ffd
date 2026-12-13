/**
 * CSED331 Algorithm PBL2 (Team 8) — Near-Best Heuristic (FFD) in JavaScript
 *
 * Plugs directly into Mariam's visualizer via:
 *   window.schedulers.heuristic = ffdHeuristic;
 *
 * Non-preemptive periodic model with per-task start offsets:
 *   - Input:  { tasks: [{ id, name, level, runtimeMs, periodMs }], linkedTasks: [] }
 *   - Output: {
 *       cores: [{ id: "1", level: "High", taskIds: [...], offsets: { id: offset } }],
 *       meta:  { lowerBound, utilBound, cliqueBound, maxUtil, timeMs, stats }
 *     }
 */
(function (root) {
  "use strict";

  function gcd(a, b) {
    a = Math.abs(a);
    b = Math.abs(b);
    while (b !== 0) {
      const t = a % b;
      a = b;
      b = t;
    }
    return a;
  }

  function lcm(a, b) {
    if (a === 0 || b === 0) return 0;
    return (a / gcd(a, b)) * b;
  }

  function posMod(x, m) {
    const r = x % m;
    return r < 0 ? r + m : r;
  }

  // Exact BigInt rational sum for ceil(sum C_i / T_i) and sum C_i / T_i <= 1.
  function gcdBig(a, b) {
    a = a < 0n ? -a : a;
    b = b < 0n ? -b : b;
    while (b !== 0n) {
      const t = a % b;
      a = b;
      b = t;
    }
    return a;
  }

  function sumUtilRational(tasks) {
    let num = 0n;
    let den = 1n;
    for (const t of tasks) {
      const c = BigInt(t.runtimeMs);
      const p = BigInt(t.periodMs);
      const g = gcdBig(den, p);
      const nextNum = num * (p / g) + c * (den / g);
      const nextDen = (den / g) * p;
      const r = gcdBig(nextNum, nextDen);
      num = nextNum / r;
      den = nextDen / r;
    }
    return { num, den };
  }

  function ceilRational(r) {
    if (r.num <= 0n) return 0;
    return Number((r.num + r.den - 1n) / r.den);
  }

  // Korst et al. (1990) Theorem 3: exact pairwise non-overlap condition.
  function pairOk(Ca, Ta, sa, Cb, Tb, sb) {
    const g = gcd(Ta, Tb);
    const r = posMod(sa - sb, g);
    return Cb <= r && r <= g - Ca;
  }

  // Korst et al. (1990) Theorem 2: pairwise compatibility (some offsets exist).
  function pairCompatible(a, b) {
    return a.level === b.level && a.runtimeMs + b.runtimeMs <= gcd(a.periodMs, b.periodMs);
  }

  // Normalize incoming task objects (supports runtimeMs/periodMs or C/T).
  function normalizeTasks(rawTasks) {
    const seen = new Set();
    return rawTasks.map((t, idx) => {
      const id = String(t.id ?? t.name ?? `t${idx + 1}`);
      const runtimeMs = Number(t.runtimeMs ?? t.runtime ?? t.C);
      const periodMs = Number(t.periodMs ?? t.period ?? t.T);
      const level = String(t.level ?? "");
      if (!Number.isInteger(runtimeMs) || !Number.isInteger(periodMs) || runtimeMs <= 0 || periodMs <= 0) {
        throw new Error(`${id}: runtimeMs and periodMs must be positive integers`);
      }
      if (runtimeMs > periodMs) {
        throw new Error(`${id}: runtime (${runtimeMs}) > period (${periodMs})`);
      }
      if (seen.has(id)) {
        throw new Error(`Duplicate task id: ${id}`);
      }
      seen.add(id);
      return { id, name: t.name ?? id, level, runtimeMs, periodMs };
    });
  }

  function coreUtil(core) {
    let u = 0;
    for (const t of core.tasks) u += t.runtimeMs / t.periodMs;
    return u;
  }

  // Fast path: keep existing core offsets fixed, jump directly over blocked residues.
  function findOffset(core, task) {
    if (core.tasks.length === 0) return 0;
    if (core.level !== task.level) return null;

    const k = core.tasks.length;
    const gs = new Array(k);
    let L = 1;
    for (let i = 0; i < k; i++) {
      const g = gcd(task.periodMs, core.tasks[i].periodMs);
      if (task.runtimeMs + core.tasks[i].runtimeMs > g) return null;
      gs[i] = g;
      L = lcm(L, g);
    }

    let s = 0;
    while (s < L) {
      let ok = true;
      for (let i = 0; i < k; i++) {
        const g = gs[i];
        const r = posMod(s - core.offsets[i], g);
        const cj = core.tasks[i].runtimeMs;
        if (!(cj <= r && r <= g - task.runtimeMs)) {
          s += posMod(cj - r, g);
          ok = false;
          break;
        }
      }
      if (ok) return s;
    }
    return null;
  }

  // Exact single-core solver: backtracking over all tasks' offsets jointly.
  function assignOffsets(tasks, nodeLimit = 20000) {
    const n = tasks.length;
    if (n === 0) return { offsets: [], cutoff: false };
    if (n === 1) return { offsets: [0], cutoff: false };

    for (let i = 1; i < n; i++) {
      if (tasks[i].level !== tasks[0].level) return { offsets: null, cutoff: false };
    }
    const uRat = sumUtilRational(tasks);
    if (uRat.num > uRat.den) return { offsets: null, cutoff: false };

    const gmat = Array.from({ length: n }, () => new Array(n).fill(0));
    const G = new Array(n).fill(1);
    for (let i = 0; i < n; i++) {
      for (let j = i + 1; j < n; j++) {
        const g = gcd(tasks[i].periodMs, tasks[j].periodMs);
        if (tasks[i].runtimeMs + tasks[j].runtimeMs > g) return { offsets: null, cutoff: false };
        gmat[i][j] = gmat[j][i] = g;
        G[i] = lcm(G[i], g);
        G[j] = lcm(G[j], g);
      }
    }

    const order = Array.from({ length: n }, (_, i) => i).sort((a, b) => {
      if (tasks[a].periodMs !== tasks[b].periodMs) return tasks[a].periodMs - tasks[b].periodMs;
      if (tasks[a].runtimeMs !== tasks[b].runtimeMs) return tasks[b].runtimeMs - tasks[a].runtimeMs;
      return a - b;
    });

    const offs = new Array(n).fill(0);
    let nodes = 0;
    let cutoff = false;

    function rec(k) {
      if (k === n) return true;
      const i = order[k];
      if (k === 0) {
        offs[i] = 0;
        return rec(1);
      }
      let s = 0;
      const ti = tasks[i];
      while (s < G[i]) {
        let ok = true;
        for (let p = 0; p < k; p++) {
          const j = order[p];
          const tj = tasks[j];
          const g = gmat[i][j];
          const r = posMod(s - offs[j], g);
          if (!(tj.runtimeMs <= r && r <= g - ti.runtimeMs)) {
            s += posMod(tj.runtimeMs - r, g);
            ok = false;
            break;
          }
        }
        if (ok) {
          nodes++;
          if (nodes > nodeLimit) {
            cutoff = true;
            return false;
          }
          offs[i] = s;
          if (rec(k + 1)) return true;
          if (cutoff) return false;
          s++;
        }
      }
      return false;
    }

    return rec(0) ? { offsets: offs, cutoff: false } : { offsets: null, cutoff };
  }

  function tryFitCore(core, task, nodeLimit, stats) {
    if (core.tasks.length > 0 && core.level !== task.level) return null;
    const s = findOffset(core, task);
    if (s !== null) {
      if (stats) stats.quickFits++;
      return [...core.offsets, s];
    }
    for (const j of core.tasks) {
      if (!pairCompatible(task, j)) return null;
    }
    const { offsets, cutoff } = assignOffsets([...core.tasks, task], nodeLimit);
    if (cutoff && stats) stats.searchCutoffs++;
    if (offsets && stats) stats.repackedFits++;
    return offsets;
  }

  function consolidateCores(cores, nodeLimit, stats) {
    let improved = true;
    while (improved) {
      improved = false;
      const order = cores.map((_, i) => i).sort((a, b) => coreUtil(cores[a]) - coreUtil(cores[b]));
      for (const src of order) {
        const lvl = cores[src].level;
        const targets = [];
        for (let k = 0; k < cores.length; k++) {
          if (k !== src && cores[k].level === lvl) targets.push(k);
        }
        if (targets.length === 0) continue;

        const trial = cores.map(c => ({
          level: c.level,
          tasks: [...c.tasks],
          offsets: [...c.offsets],
        }));
        const toMove = [...trial[src].tasks].sort((a, b) =>
          b.runtimeMs - a.runtimeMs ||
          b.runtimeMs * a.periodMs - a.runtimeMs * b.periodMs ||
          a.periodMs - b.periodMs
        );

        let allMoved = true;
        for (const t of toMove) {
          targets.sort((a, b) => coreUtil(trial[b]) - coreUtil(trial[a]));
          let placed = false;
          for (const dst of targets) {
            const offs = tryFitCore(trial[dst], t, nodeLimit, null);
            if (offs !== null) {
              trial[dst].tasks.push(t);
              trial[dst].offsets = offs;
              placed = true;
              break;
            }
          }
          if (!placed) {
            allMoved = false;
            break;
          }
        }
        if (allMoved) {
          trial.splice(src, 1);
          cores.length = 0;
          cores.push(...trial);
          if (stats) stats.coresEliminated++;
          improved = true;
          break;
        }
      }
    }
  }

  function balanceCoreLoad(cores, nodeLimit, stats) {
    const EPS = 1e-9;
    let improved = true;
    while (improved) {
      improved = false;
      const byUtil = cores.map((_, i) => i).sort((a, b) => coreUtil(cores[b]) - coreUtil(cores[a]));
      for (const src of byUtil) {
        const srcU = coreUtil(cores[src]);
        if (cores[src].tasks.length <= 1) continue;

        let bestTi = -1;
        let bestDst = -1;
        let bestPairMax = srcU - EPS;
        let bestDstOffs = null;

        for (let ti = 0; ti < cores[src].tasks.length; ti++) {
          const t = cores[src].tasks[ti];
          const newSrcU = srcU - t.runtimeMs / t.periodMs;
          for (let dst = 0; dst < cores.length; dst++) {
            if (dst === src || cores[dst].level !== cores[src].level) continue;
            const newDstU = coreUtil(cores[dst]) + t.runtimeMs / t.periodMs;
            const pairMax = Math.max(newSrcU, newDstU);
            if (pairMax >= bestPairMax) continue;

            const offs = tryFitCore(cores[dst], t, nodeLimit, null);
            if (offs !== null) {
              bestTi = ti;
              bestDst = dst;
              bestPairMax = pairMax;
              bestDstOffs = offs;
            }
          }
        }
        if (bestTi !== -1) {
          const [moved] = cores[src].tasks.splice(bestTi, 1);
          cores[src].offsets.splice(bestTi, 1);
          cores[bestDst].tasks.push(moved);
          cores[bestDst].offsets = bestDstOffs;
          if (stats) stats.balanceMoves++;
          improved = true;
          break;
        }
      }
    }
  }

  function cliqueBoundSingleLevel(ts, nodeLimit = 200000) {
    const n = ts.length;
    const isAdj = Array.from({ length: n }, () => new Uint8Array(n));
    for (let i = 0; i < n; i++) {
      for (let j = i + 1; j < n; j++) {
        if (!pairCompatible(ts[i], ts[j])) {
          isAdj[i][j] = isAdj[j][i] = 1;
        }
      }
    }
    let best = [];
    let nodes = 0;
    let exact = true;

    function bk(R, P, X) {
      nodes++;
      if (nodes > nodeLimit) {
        exact = false;
        return;
      }
      if (P.length === 0 && X.length === 0) {
        if (R.length > best.length) best = [...R];
        return;
      }
      if (R.length + P.length <= best.length) return;

      let pivot = -1;
      let maxDeg = -1;
      for (const u of [...P, ...X]) {
        let deg = 0;
        for (const v of P) deg += isAdj[u][v];
        if (deg > maxDeg) {
          maxDeg = deg;
          pivot = u;
        }
      }
      const candidates = P.filter(v => pivot === -1 || !isAdj[pivot][v]);
      const curP = [...P];
      const curX = [...X];
      for (const v of candidates) {
        R.push(v);
        bk(R, curP.filter(w => isAdj[v][w]), curX.filter(w => isAdj[v][w]));
        R.pop();
        if (!exact) return;
        const idx = curP.indexOf(v);
        if (idx !== -1) curP.splice(idx, 1);
        curX.push(v);
      }
    }

    bk([], Array.from({ length: n }, (_, i) => i), []);
    return { size: best.length, members: best.map(i => ts[i].id), exact };
  }

  function lowerBound(rawTasks, cliqueNodeLimit = 200000) {
    const tasks = normalizeTasks(rawTasks);
    const byLevel = new Map();
    for (const t of tasks) {
      if (!byLevel.has(t.level)) byLevel.set(t.level, []);
      byLevel.get(t.level).push(t);
    }
    let utilBound = 0;
    let cliqueBound = 0;
    let totalBound = 0;
    let cliqueExact = true;
    const cliqueMembers = [];

    for (const [, ts] of byLevel) {
      const ub = ceilRational(sumUtilRational(ts));
      const cb = cliqueBoundSingleLevel(ts, cliqueNodeLimit);
      utilBound += ub;
      cliqueBound += cb.size;
      totalBound += Math.max(ub, cb.size);
      cliqueExact = cliqueExact && cb.exact;
      cliqueMembers.push(...cb.members);
    }
    return { utilBound, cliqueBound, lowerBound: totalBound, cliqueExact, cliqueMembers };
  }

  function checkPlan(rawTasks, plan, maxSimJobs = 5000000) {
    const tasks = normalizeTasks(rawTasks);
    const byId = new Map(tasks.map(t => [t.id, t]));
    const errors = [];
    let collisions = 0;
    const seen = [];

    if (!plan || !Array.isArray(plan.cores)) {
      return { valid: false, collisions: 0, errors: ["Plan must contain a cores array"] };
    }

    for (const core of plan.cores) {
      const cTasks = [];
      const cOffs = [];
      const levels = new Set();
      for (const id of core.taskIds || []) {
        const t = byId.get(id);
        if (!t) {
          errors.push(`core ${core.id}: unknown task ${id}`);
          continue;
        }
        const s = core.offsets ? core.offsets[id] : undefined;
        if (!Number.isInteger(s) || s < 0 || s >= t.periodMs) {
          errors.push(`core ${core.id}: ${id} invalid offset ${s}`);
          continue;
        }
        seen.push(id);
        levels.add(t.level);
        cTasks.push(t);
        cOffs.push(s);
      }
      if (levels.size > 1) {
        errors.push(`core ${core.id}: mixes levels`);
      }
      if (cTasks.length <= 1) continue;

      let H = 1;
      let tooLarge = false;
      for (const t of cTasks) {
        H = lcm(H, t.periodMs);
        if (H > maxSimJobs * 1000) {
          tooLarge = true;
          break;
        }
      }
      let totalJobs = 0;
      if (!tooLarge) {
        for (const t of cTasks) {
          totalJobs += H / t.periodMs;
          if (totalJobs > maxSimJobs) {
            tooLarge = true;
            break;
          }
        }
      }
      if (!tooLarge) {
        const jobs = [];
        for (let i = 0; i < cTasks.length; i++) {
          const t = cTasks[i];
          const s = cOffs[i];
          const count = H / t.periodMs;
          for (let k = 0; k < count; k++) {
            const st = s + k * t.periodMs;
            jobs.push({ start: st, end: st + t.runtimeMs, id: t.id });
          }
        }
        jobs.sort((a, b) => a.start - b.start || a.end - b.end);
        for (let i = 0; i < jobs.length; i++) {
          const cur = jobs[i];
          const next = i + 1 < jobs.length ? jobs[i + 1] : { start: jobs[0].start + H, id: jobs[0].id };
          if (next.start < cur.end) {
            collisions++;
            if (errors.length < 10) {
              errors.push(`core ${core.id}: ${cur.id} [${cur.start},${cur.end}) overlaps ${next.id} at ${next.start % H}`);
            }
          }
        }
      } else {
        for (let i = 0; i < cTasks.length; i++) {
          for (let j = i + 1; j < cTasks.length; j++) {
            if (!pairOk(cTasks[i].runtimeMs, cTasks[i].periodMs, cOffs[i],
                        cTasks[j].runtimeMs, cTasks[j].periodMs, cOffs[j])) {
              collisions++;
              errors.push(`core ${core.id}: ${cTasks[i].id} overlaps ${cTasks[j].id}`);
            }
          }
        }
      }
    }

    const expected = tasks.map(t => t.id).sort();
    seen.sort();
    if (seen.length !== expected.length || seen.some((id, i) => id !== expected[i])) {
      errors.push("plan does not contain every selected task exactly once");
    }
    return { valid: errors.length === 0 && collisions === 0, collisions, errors };
  }

  /**
   * Main entry point registered at window.schedulers.heuristic.
   * Accepts either { tasks, linkedTasks } (visualizer format) or a raw Task[].
   */
  function ffdHeuristic(input, options = {}) {
    const rawTasks = Array.isArray(input) ? input : (input && input.tasks ? input.tasks : []);
    const tasks = normalizeTasks(rawTasks);
    const {
      order = "runtime",
      fit = "first",
      consolidate = true,
      balanceLoad = true,
      nodeLimit = 20000,
    } = options;

    const t0 = typeof performance !== "undefined" ? performance.now() : Date.now();
    const stats = { quickFits: 0, repackedFits: 0, searchCutoffs: 0, coresEliminated: 0, balanceMoves: 0 };

    const seq = [...tasks];
    if (order === "runtime") {
      seq.sort((a, b) =>
        b.runtimeMs - a.runtimeMs ||
        b.runtimeMs * a.periodMs - a.runtimeMs * b.periodMs ||
        a.periodMs - b.periodMs ||
        a.id.localeCompare(b.id)
      );
    } else if (order === "util") {
      seq.sort((a, b) =>
        b.runtimeMs * a.periodMs - a.runtimeMs * b.periodMs ||
        b.runtimeMs - a.runtimeMs ||
        a.periodMs - b.periodMs ||
        a.id.localeCompare(b.id)
      );
    }

    const cores = [];
    for (const t of seq) {
      let chosen = -1;
      let chosenOffs = null;
      for (let ci = 0; ci < cores.length; ci++) {
        if (cores[ci].level !== t.level) continue;
        const offs = tryFitCore(cores[ci], t, nodeLimit, stats);
        if (offs === null) continue;
        if (fit === "first") {
          chosen = ci;
          chosenOffs = offs;
          break;
        }
        if (chosen === -1 || coreUtil(cores[ci]) > coreUtil(cores[chosen])) {
          chosen = ci;
          chosenOffs = offs;
        }
      }
      if (chosen === -1) {
        cores.push({ level: t.level, tasks: [t], offsets: [0] });
      } else {
        cores[chosen].tasks.push(t);
        cores[chosen].offsets = chosenOffs;
      }
    }

    if (consolidate) consolidateCores(cores, nodeLimit, stats);
    if (balanceLoad) balanceCoreLoad(cores, nodeLimit, stats);

    const levelRank = lv => {
      const lo = lv.toLowerCase();
      return lo === "high" ? 0 : lo === "mid" ? 1 : lo === "low" ? 2 : 3;
    };
    cores.sort((a, b) =>
      levelRank(a.level) - levelRank(b.level) ||
      a.level.localeCompare(b.level) ||
      coreUtil(b) - coreUtil(a)
    );

    const timeMs = (typeof performance !== "undefined" ? performance.now() : Date.now()) - t0;
    const lb = lowerBound(tasks);
    let maxUtil = 0;

    const outCores = cores.map((c, idx) => {
      const u = coreUtil(c);
      if (u > maxUtil) maxUtil = u;
      const offsets = {};
      const taskIds = c.tasks.map((t, i) => {
        offsets[t.id] = c.offsets[i];
        return t.id;
      });
      return {
        id: String(idx + 1),
        level: c.level,
        utilization: Number(u.toFixed(4)),
        taskIds,
        offsets,
      };
    });

    return {
      cores: outCores,
      meta: {
        lowerBound: lb.lowerBound,
        utilBound: lb.utilBound,
        cliqueBound: lb.cliqueBound,
        maxUtil: Number(maxUtil.toFixed(4)),
        timeMs: Number(timeMs.toFixed(3)),
        stats,
      },
    };
  }

  // Auto-register in browser visualizer if window.schedulers exists (or create it).
  if (typeof window !== "undefined") {
    window.schedulers = window.schedulers || { heuristic: null, optimal: null };
    window.schedulers.heuristic = ffdHeuristic;
    window.ffdTools = { ffdHeuristic, lowerBound, checkPlan, pairOk, pairCompatible };
  }

  if (typeof module !== "undefined" && module.exports) {
    module.exports = { ffdHeuristic, lowerBound, checkPlan, pairOk, pairCompatible, findOffset, assignOffsets };
  } else if (root) {
    root.ffdHeuristic = ffdHeuristic;
  }
})(typeof globalThis !== "undefined" ? globalThis : this);
