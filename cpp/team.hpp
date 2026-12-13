#pragma once
/**
 * CSED331 Algorithm PBL2 (Team 8) — team.hpp adapter for experiments.cpp
 *
 * Build & run (from inside the PBL2 folder):
 *   g++ -std=c++17 -O2 -DTEAM experiments.cpp -o experiments
 *   ./experiments
 *
 * Implements the three functions required by scheduler.hpp:
 *   - Plan heuristic(const Tasks&)  : Changmin's FFD (runtime-first + GCD offset jump
 *                                     + backtracking repack + consolidation + load balance)
 *   - Plan optimal(const Tasks&)    : Currently uses reference exact B&B; replace with
 *                                     Taeeun's Optimal implementation when ready
 *   - bool checkPlan(const Plan&)   : Independent hyperperiod collision & constraint checker
 */

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace team_ffd {

inline int posMod(int64_t x, int m) {
    int r = static_cast<int>(x % m);
    return r < 0 ? r + m : r;
}

inline int64_t gcd64(int64_t a, int64_t b) { return std::gcd(a, b); }

inline int64_t lcm64(int64_t a, int64_t b) {
    if (a == 0 || b == 0) return 0;
    return (a / std::gcd(a, b)) * b;
}

#ifdef __SIZEOF_INT128__
__extension__ using int128_t = __int128;
#else
using int128_t = int64_t;
#endif

struct Rational {
    int128_t num = 0;
    int128_t den = 1;

    static int128_t gcd128(int128_t a, int128_t b) {
        if (a < 0) a = -a;
        if (b < 0) b = -b;
        while (b != 0) {
            int128_t t = a % b;
            a = b;
            b = t;
        }
        return a;
    }

    void add(int c, int t) {
        int128_t g = gcd128(den, t);
        int128_t nn = num * (t / g) + static_cast<int128_t>(c) * (den / g);
        int128_t nd = (den / g) * t;
        int128_t r = gcd128(nn, nd);
        num = nn / r;
        den = nd / r;
    }

    bool exceedsOne() const { return num > den; }
};

inline double taskUtil(const Task& t) {
    return static_cast<double>(t.runtimeMs) / static_cast<double>(t.periodMs);
}

// Korst et al. (1990) Theorem 3: exact pairwise non-overlap rule.
inline bool pairOk(int Ca, int Ta, int sa, int Cb, int Tb, int sb) {
    int g = std::gcd(Ta, Tb);
    int r = posMod(static_cast<int64_t>(sa) - static_cast<int64_t>(sb), g);
    return Cb <= r && r <= g - Ca;
}

// Korst et al. (1990) Theorem 2: pairwise compatibility.
inline bool pairCompatible(const Task& a, const Task& b) {
    return a.level == b.level && (a.runtimeMs + b.runtimeMs <= std::gcd(a.periodMs, b.periodMs));
}

struct CoreState {
    std::string level;
    std::vector<Task> tasks;
    std::vector<int> offsets;

    double util() const {
        double u = 0.0;
        for (const auto& t : tasks) u += taskUtil(t);
        return u;
    }
};

// Fast path: keep existing core offsets fixed, jump directly over blocked residues.
inline std::optional<int> findOffset(const CoreState& core, const Task& t) {
    if (core.tasks.empty()) return 0;
    if (core.level != t.level) return std::nullopt;

    const size_t k = core.tasks.size();
    std::vector<int> gs(k);
    int64_t L = 1;
    for (size_t i = 0; i < k; ++i) {
        int g = std::gcd(t.periodMs, core.tasks[i].periodMs);
        if (t.runtimeMs + core.tasks[i].runtimeMs > g) return std::nullopt;
        gs[i] = g;
        L = lcm64(L, g);
    }

    int64_t s = 0;
    while (s < L) {
        bool ok = true;
        for (size_t i = 0; i < k; ++i) {
            int g = gs[i];
            int r = posMod(s - core.offsets[i], g);
            if (!(core.tasks[i].runtimeMs <= r && r <= g - t.runtimeMs)) {
                s += posMod(core.tasks[i].runtimeMs - r, g);
                ok = false;
                break;
            }
        }
        if (ok) return static_cast<int>(s);
    }
    return std::nullopt;
}

// Exact single-core solver: re-choose offsets for all tasks on the core jointly.
inline std::optional<std::vector<int>> assignOffsets(
    const std::vector<Task>& tasks,
    int node_limit = 20000) {
    const int n = static_cast<int>(tasks.size());
    if (n == 0) return std::vector<int>{};
    if (n == 1) return std::vector<int>{0};

    Rational total_u;
    for (int i = 0; i < n; ++i) {
        if (tasks[i].level != tasks[0].level) return std::nullopt;
        total_u.add(tasks[i].runtimeMs, tasks[i].periodMs);
    }
    if (total_u.exceedsOne()) return std::nullopt;

    std::vector<std::vector<int>> gmat(n, std::vector<int>(n, 0));
    std::vector<int64_t> G(n, 1);
    for (int i = 0; i < n; ++i) {
        for (int j = i + 1; j < n; ++j) {
            int g = std::gcd(tasks[i].periodMs, tasks[j].periodMs);
            if (tasks[i].runtimeMs + tasks[j].runtimeMs > g) return std::nullopt;
            gmat[i][j] = gmat[j][i] = g;
            G[i] = lcm64(G[i], g);
            G[j] = lcm64(G[j], g);
        }
    }

    std::vector<int> order(n);
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        if (tasks[a].periodMs != tasks[b].periodMs) return tasks[a].periodMs < tasks[b].periodMs;
        if (tasks[a].runtimeMs != tasks[b].runtimeMs) return tasks[a].runtimeMs > tasks[b].runtimeMs;
        return a < b;
    });

    std::vector<int> offs(n, 0);
    int nodes = 0;
    bool cutoff = false;

    auto rec = [&](auto&& self, int k) -> bool {
        if (k == n) return true;
        int i = order[k];
        if (k == 0) {
            offs[i] = 0;
            return self(self, 1);
        }
        int64_t s = 0;
        while (s < G[i]) {
            bool ok = true;
            for (int p = 0; p < k; ++p) {
                int j = order[p];
                int g = gmat[i][j];
                int r = posMod(s - offs[j], g);
                if (!(tasks[j].runtimeMs <= r && r <= g - tasks[i].runtimeMs)) {
                    s += posMod(tasks[j].runtimeMs - r, g);
                    ok = false;
                    break;
                }
            }
            if (ok) {
                ++nodes;
                if (nodes > node_limit) {
                    cutoff = true;
                    return false;
                }
                offs[i] = static_cast<int>(s);
                if (self(self, k + 1)) return true;
                if (cutoff) return false;
                ++s;
            }
        }
        return false;
    };

    if (rec(rec, 0)) return offs;
    return std::nullopt;
}

inline std::optional<std::vector<int>> tryFitCore(
    const CoreState& core,
    const Task& t,
    int node_limit = 20000) {
    if (!core.tasks.empty() && core.level != t.level) return std::nullopt;
    if (auto s = findOffset(core, t); s.has_value()) {
        auto offs = core.offsets;
        offs.push_back(*s);
        return offs;
    }
    for (const auto& j : core.tasks) {
        if (!pairCompatible(t, j)) return std::nullopt;
    }
    auto cand = core.tasks;
    cand.push_back(t);
    return assignOffsets(cand, node_limit);
}

inline void consolidateCores(std::vector<CoreState>& cores, int node_limit = 20000) {
    bool improved = true;
    while (improved) {
        improved = false;
        std::vector<int> order(cores.size());
        std::iota(order.begin(), order.end(), 0);
        std::sort(order.begin(), order.end(), [&](int a, int b) {
            return cores[a].util() < cores[b].util();
        });

        for (int src : order) {
            const std::string lvl = cores[src].level;
            std::vector<int> targets;
            for (int k = 0; k < static_cast<int>(cores.size()); ++k) {
                if (k != src && cores[k].level == lvl) targets.push_back(k);
            }
            if (targets.empty()) continue;

            std::vector<CoreState> trial = cores;
            std::vector<Task> to_move = trial[src].tasks;
            std::sort(to_move.begin(), to_move.end(), [](const Task& a, const Task& b) {
                if (a.runtimeMs != b.runtimeMs) return a.runtimeMs > b.runtimeMs;
                int64_t ua = static_cast<int64_t>(a.runtimeMs) * b.periodMs;
                int64_t ub = static_cast<int64_t>(b.runtimeMs) * a.periodMs;
                if (ua != ub) return ua > ub;
                return a.periodMs < b.periodMs;
            });

            bool all_moved = true;
            for (const auto& t : to_move) {
                std::sort(targets.begin(), targets.end(), [&](int a, int b) {
                    return trial[a].util() > trial[b].util();
                });
                bool placed = false;
                for (int dst : targets) {
                    auto offs = tryFitCore(trial[dst], t, node_limit);
                    if (offs.has_value()) {
                        trial[dst].tasks.push_back(t);
                        trial[dst].offsets = std::move(*offs);
                        placed = true;
                        break;
                    }
                }
                if (!placed) {
                    all_moved = false;
                    break;
                }
            }
            if (all_moved) {
                trial.erase(trial.begin() + src);
                cores = std::move(trial);
                improved = true;
                break;
            }
        }
    }
}

inline void balanceCoreLoad(std::vector<CoreState>& cores, int node_limit = 20000) {
    constexpr double kEps = 1e-9;
    bool improved = true;
    while (improved) {
        improved = false;
        std::vector<int> by_util(cores.size());
        std::iota(by_util.begin(), by_util.end(), 0);
        std::sort(by_util.begin(), by_util.end(), [&](int a, int b) {
            return cores[a].util() > cores[b].util();
        });

        for (int src : by_util) {
            double src_u = cores[src].util();
            if (cores[src].tasks.size() <= 1) continue;

            int best_ti = -1;
            int best_dst = -1;
            double best_pair_max = src_u - kEps;
            std::vector<int> best_dst_offs;

            for (int ti = 0; ti < static_cast<int>(cores[src].tasks.size()); ++ti) {
                const Task& t = cores[src].tasks[ti];
                double new_src_u = src_u - taskUtil(t);
                for (int dst = 0; dst < static_cast<int>(cores.size()); ++dst) {
                    if (dst == src || cores[dst].level != cores[src].level) continue;
                    double new_dst_u = cores[dst].util() + taskUtil(t);
                    double pair_max = std::max(new_src_u, new_dst_u);
                    if (pair_max >= best_pair_max) continue;

                    auto offs = tryFitCore(cores[dst], t, node_limit);
                    if (offs.has_value()) {
                        best_ti = ti;
                        best_dst = dst;
                        best_pair_max = pair_max;
                        best_dst_offs = std::move(*offs);
                    }
                }
            }

            if (best_ti != -1) {
                Task moved = cores[src].tasks[best_ti];
                cores[src].tasks.erase(cores[src].tasks.begin() + best_ti);
                cores[src].offsets.erase(cores[src].offsets.begin() + best_ti);
                cores[best_dst].tasks.push_back(moved);
                cores[best_dst].offsets = std::move(best_dst_offs);
                improved = true;
                break;
            }
        }
    }
}

// Reference Optimal (from Mariam's reference.hpp) kept as a temporary placeholder
// until Taeeun's Optimal implementation is plugged into optimal().
namespace ref_opt {
using Mask = std::uint64_t;
inline Mask pattern(const Task& t, int offset) {
    Mask bits = 0;
    for (int start = offset; start < cycle; start += t.periodMs)
        for (int d = 0; d < t.runtimeMs; ++d)
            bits |= Mask{1} << ((start + d) % cycle);
    return bits;
}
struct Bin {
    Core core;
    Mask busy = 0;
    int load = 0;
    void add(const Task& task, int offset, Mask bits) {
        core.taskIds.push_back(task.id);
        core.offsets[task.id] = offset;
        busy |= bits;
        load += demand(task);
    }
};
inline bool place(const Tasks& group, size_t index, std::vector<Bin>& bins, int cap) {
    if (index == group.size()) return true;
    const auto& t = group[index];
    std::set<Mask> tried;
    for (auto& bin : bins) {
        if (bin.load + demand(t) > cap || !tried.insert(bin.busy).second) continue;
        int choices = bin.busy ? t.periodMs : 1;
        for (int offset = 0; offset < choices; ++offset) {
            Mask bits = pattern(t, offset);
            if (bin.busy & bits) continue;
            bin.add(t, offset, bits);
            if (place(group, index + 1, bins, cap)) return true;
            bin.core.taskIds.pop_back();
            bin.core.offsets.erase(t.id);
            bin.busy ^= bits;
            bin.load -= demand(t);
        }
    }
    return false;
}
}  // namespace ref_opt

}  // namespace team_ffd

// ---------------------------------------------------------------------------
// Required functions for scheduler.hpp (-DTEAM)
// ---------------------------------------------------------------------------

inline Plan heuristic(const Tasks& tasks) {
    // 1. Sort tasks by decreasing runtime C (ties: decreasing util, shorter period, id).
    Tasks seq = tasks;
    std::sort(seq.begin(), seq.end(), [](const Task& a, const Task& b) {
        if (a.runtimeMs != b.runtimeMs) return a.runtimeMs > b.runtimeMs;
        int64_t ua = static_cast<int64_t>(a.runtimeMs) * b.periodMs;
        int64_t ub = static_cast<int64_t>(b.runtimeMs) * a.periodMs;
        if (ua != ub) return ua > ub;
        if (a.periodMs != b.periodMs) return a.periodMs < b.periodMs;
        return a.id < b.id;
    });

    // 2. First-Fit Decreasing (FFD) with fast offset search + exact repack fallback.
    std::vector<team_ffd::CoreState> cores;
    for (const auto& t : seq) {
        int chosen = -1;
        std::vector<int> chosen_offs;
        for (int ci = 0; ci < static_cast<int>(cores.size()); ++ci) {
            if (cores[ci].level != t.level) continue;
            auto offs = team_ffd::tryFitCore(cores[ci], t);
            if (offs.has_value()) {
                chosen = ci;
                chosen_offs = std::move(*offs);
                break;
            }
        }
        if (chosen == -1) {
            team_ffd::CoreState c;
            c.level = t.level;
            c.tasks.push_back(t);
            c.offsets.push_back(0);
            cores.push_back(std::move(c));
        } else {
            cores[chosen].tasks.push_back(t);
            cores[chosen].offsets = std::move(chosen_offs);
        }
    }

    // 3. Post-processing: empty-core consolidation + busiest-core load balancing.
    team_ffd::consolidateCores(cores);
    team_ffd::balanceCoreLoad(cores);

    // 4. Convert to scheduler.hpp Plan (ordered High -> Mid -> Low, 1-based string IDs).
    auto levelRank = [](const std::string& lv) {
        if (lv == "High") return 0;
        if (lv == "Mid")  return 1;
        if (lv == "Low")  return 2;
        return 3;
    };
    std::stable_sort(cores.begin(), cores.end(), [&](const auto& a, const auto& b) {
        int ra = levelRank(a.level), rb = levelRank(b.level);
        if (ra != rb) return ra < rb;
        return a.util() > b.util();
    });

    Plan plan;
    for (size_t i = 0; i < cores.size(); ++i) {
        Core out;
        out.id = std::to_string(i + 1);
        for (size_t j = 0; j < cores[i].tasks.size(); ++j) {
            out.taskIds.push_back(cores[i].tasks[j].id);
            out.offsets[cores[i].tasks[j].id] = cores[i].offsets[j];
        }
        plan.cores.push_back(std::move(out));
    }
    return plan;
}

// Placeholder Optimal (Mariam's reference exact B&B).
// Replace this function body with Taeeun's Optimal implementation when integrating.
inline Plan optimal(const Tasks& tasks) {
    Plan plan;
    for (auto level : levels) {
        Tasks group;
        for (const auto& t : tasks)
            if (t.level == level) group.push_back(t);
        if (group.empty()) continue;
        std::stable_sort(group.begin(), group.end(), [](const Task& a, const Task& b) {
            if (demand(a) != demand(b)) return demand(a) > demand(b);
            return a.periodMs < b.periodMs;
        });
        int total = 0;
        for (const auto& task : group) total += demand(task);
        int count = (total + cycle - 1) / cycle;
        std::vector<team_ffd::ref_opt::Bin> best(count);
        while (!team_ffd::ref_opt::place(group, 0, best, cycle)) best.resize(++count);
        int low = std::max(demand(group.front()), (total + count - 1) / count);
        int high = cycle;
        while (low < high) {
            int cap = (low + high) / 2;
            std::vector<team_ffd::ref_opt::Bin> candidate(count);
            if (team_ffd::ref_opt::place(group, 0, candidate, cap)) {
                best = std::move(candidate);
                high = cap;
            } else {
                low = cap + 1;
            }
        }
        for (auto& bin : best) {
            if (bin.busy == 0) continue;
            bin.core.id = std::to_string(plan.cores.size() + 1);
            plan.cores.push_back(std::move(bin.core));
        }
    }
    return plan;
}

inline bool checkPlan(const Plan& plan) {
    std::map<std::string, Task> pending;
    for (const auto& t : plan.tasks) pending.emplace(t.id, t);

    std::set<std::string> used_core_ids;
    for (const auto& core : plan.cores) {
        if (core.id.empty() || !used_core_ids.insert(core.id).second || core.taskIds.empty()) {
            return false;
        }
        if (core.offsets.size() != core.taskIds.size()) return false;

        std::string lvl;
        std::vector<Task> ctasks;
        std::vector<int> coffs;
        for (const auto& id : core.taskIds) {
            auto it = pending.find(id);
            if (it == pending.end()) return false;
            auto oit = core.offsets.find(id);
            if (oit == core.offsets.end() || oit->second < 0) return false;
            const Task& t = it->second;
            if (lvl.empty()) lvl = t.level;
            if (t.level != lvl) return false;
            ctasks.push_back(t);
            coffs.push_back(oit->second % t.periodMs);
            pending.erase(it);
        }

        // Exact pairwise non-overlap verification (equivalent to full hyperperiod check).
        for (size_t i = 0; i < ctasks.size(); ++i) {
            for (size_t j = i + 1; j < ctasks.size(); ++j) {
                if (!team_ffd::pairOk(ctasks[i].runtimeMs, ctasks[i].periodMs, coffs[i],
                                      ctasks[j].runtimeMs, ctasks[j].periodMs, coffs[j])) {
                    return false;
                }
            }
        }
    }
    return pending.empty();
}
