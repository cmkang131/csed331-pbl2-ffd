#include "scheduler.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <numeric>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_set>

namespace pbl2 {

namespace {

inline int posMod(int64_t x, int m) {
    int r = static_cast<int>(x % m);
    return r < 0 ? r + m : r;
}

inline int64_t gcd64(int64_t a, int64_t b) {
    return std::gcd(a, b);
}

inline int64_t lcm64(int64_t a, int64_t b) {
    if (a == 0 || b == 0) return 0;
    return (a / std::gcd(a, b)) * b;
}

#ifdef __SIZEOF_INT128__
__extension__ using int128_t = __int128;
#else
using int128_t = int64_t;
#endif

// Exact rational accumulator using 128-bit integers to prevent floating-point
// rounding bugs in ceil(sum C_i / T_i) and sum C_i / T_i <= 1 checks.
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
        int128_t new_num = num * (t / g) + static_cast<int128_t>(c) * (den / g);
        int128_t new_den = (den / g) * t;
        int128_t r = gcd128(new_num, new_den);
        num = new_num / r;
        den = new_den / r;
    }

    bool exceedsOne() const { return num > den; }

    int ceilInt() const {
        if (num <= 0) return 0;
        return static_cast<int>((num + den - 1) / den);
    }
};

// Try adding `t` to `core`: first via quick offset search, then via exact repack.
std::optional<std::vector<int>> tryFitCore(
    const CorePlan& core,
    const Task& t,
    int repack_node_limit,
    HeuristicStats* stats) {
    if (!core.tasks.empty() && core.level != t.level) {
        return std::nullopt;
    }

    // 1. Quick path: keep existing offsets fixed and find one valid offset for t.
    if (auto s = findOffset(core, t); s.has_value()) {
        if (stats) stats->quick_fits++;
        std::vector<int> offs = core.offsets;
        offs.push_back(*s);
        return offs;
    }

    // Fast rejection: if any existing task is pairwise incompatible, repacking cannot help.
    for (const auto& j : core.tasks) {
        if (!pairCompatible(t, j)) return std::nullopt;
    }

    // 2. Exact repack path: re-choose offsets for all tasks on this core jointly.
    std::vector<Task> candidate = core.tasks;
    candidate.push_back(t);
    bool hit_limit = false;
    auto offs = assignOffsets(candidate, repack_node_limit, &hit_limit);
    if (hit_limit && stats) stats->search_cutoffs++;
    if (offs.has_value() && stats) stats->repacked_fits++;
    return offs;
}

// Empty-core consolidation: attempt to relocate every task from the least-loaded
// core onto other cores of the same level so that the core can be removed.
void consolidateCores(
    std::vector<CorePlan>& cores,
    int repack_node_limit,
    HeuristicStats* stats) {
    bool improved = true;
    while (improved) {
        improved = false;
        // Try emptying cores in increasing order of utilization.
        std::vector<int> order(cores.size());
        std::iota(order.begin(), order.end(), 0);
        std::sort(order.begin(), order.end(), [&](int a, int b) {
            return cores[a].util() < cores[b].util();
        });

        for (int src : order) {
            const std::string lvl = cores[src].level;
            // Collect other cores of the same level, preferring fuller cores first.
            std::vector<int> targets;
            for (int k = 0; k < static_cast<int>(cores.size()); ++k) {
                if (k != src && cores[k].level == lvl) targets.push_back(k);
            }
            if (targets.empty()) continue;

            // Work on a scratch copy so failed attempts leave `cores` untouched.
            std::vector<CorePlan> trial = cores;
            std::vector<Task> to_move = trial[src].tasks;
            std::sort(to_move.begin(), to_move.end(), [](const Task& a, const Task& b) {
                if (a.runtime != b.runtime) return a.runtime > b.runtime;
                if (a.util() != b.util()) return a.util() > b.util();
                return a.period < b.period;
            });

            bool all_moved = true;
            for (const auto& t : to_move) {
                std::sort(targets.begin(), targets.end(), [&](int a, int b) {
                    return trial[a].util() > trial[b].util();
                });
                bool placed = false;
                for (int dst : targets) {
                    auto offs = tryFitCore(trial[dst], t, repack_node_limit, nullptr);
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
                if (stats) stats->cores_eliminated++;
                improved = true;
                break;
            }
        }
    }
}

// Secondary objective (Goal 2): lower the utilization of the busiest core
// by moving a task to a less-loaded core of the same level, without adding cores.
void balanceCoreLoad(
    std::vector<CorePlan>& cores,
    int repack_node_limit,
    HeuristicStats* stats) {
    constexpr double kEps = 1e-9;
    bool improved = true;
    while (improved) {
        improved = false;
        // Find the busiest core (or iterate cores from busiest downward).
        std::vector<int> by_util(cores.size());
        std::iota(by_util.begin(), by_util.end(), 0);
        std::sort(by_util.begin(), by_util.end(), [&](int a, int b) {
            return cores[a].util() > cores[b].util();
        });

        for (int src : by_util) {
            double src_u = cores[src].util();
            if (cores[src].tasks.size() <= 1) continue;

            // Try moving a task from `src` to another core `dst` of the same level
            // if max(new_src_u, new_dst_u) < src_u - kEps.
            int best_ti = -1;
            int best_dst = -1;
            double best_pair_max = src_u - kEps;
            std::vector<int> best_dst_offs;

            for (int ti = 0; ti < static_cast<int>(cores[src].tasks.size()); ++ti) {
                const Task& t = cores[src].tasks[ti];
                double new_src_u = src_u - t.util();

                for (int dst = 0; dst < static_cast<int>(cores.size()); ++dst) {
                    if (dst == src || cores[dst].level != cores[src].level) continue;
                    double new_dst_u = cores[dst].util() + t.util();
                    double pair_max = std::max(new_src_u, new_dst_u);
                    if (pair_max >= best_pair_max) continue;

                    auto offs = tryFitCore(cores[dst], t, repack_node_limit, nullptr);
                    if (offs.has_value()) {
                        best_ti = ti;
                        best_dst = dst;
                        best_pair_max = pair_max;
                        best_dst_offs = std::move(*offs);
                    }
                }
            }

            if (best_ti != -1) {
                // Removing a task from `src` keeps the remaining offsets valid!
                Task moved = cores[src].tasks[best_ti];
                cores[src].tasks.erase(cores[src].tasks.begin() + best_ti);
                cores[src].offsets.erase(cores[src].offsets.begin() + best_ti);
                cores[best_dst].tasks.push_back(moved);
                cores[best_dst].offsets = std::move(best_dst_offs);
                if (stats) stats->balance_moves++;
                improved = true;
                break;
            }
        }
    }
}

std::string trim(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    size_t e = s.size();
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

std::string toLower(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

std::string jsonEscape(const std::string& s) {
    std::ostringstream oss;
    for (char c : s) {
        switch (c) {
            case '"':  oss << "\\\""; break;
            case '\\': oss << "\\\\"; break;
            case '\n': oss << "\\n";  break;
            case '\r': oss << "\\r";  break;
            case '\t': oss << "\\t";  break;
            default:   oss << c;      break;
        }
    }
    return oss.str();
}

}  // namespace

// ---------------------------------------------------------------------------
// Validation & Collision Rule
// ---------------------------------------------------------------------------

void validateTasks(const std::vector<Task>& tasks) {
    std::unordered_set<std::string> seen;
    for (const auto& t : tasks) {
        if (t.id.empty()) {
            throw std::invalid_argument("Task id must not be empty");
        }
        if (t.runtime <= 0 || t.period <= 0) {
            throw std::invalid_argument(t.id + ": runtime and period must be positive");
        }
        if (t.runtime > t.period) {
            throw std::invalid_argument(
                t.id + ": runtime (" + std::to_string(t.runtime) +
                ") > period (" + std::to_string(t.period) + ")");
        }
        if (!seen.insert(t.id).second) {
            throw std::invalid_argument("Duplicate task id: " + t.id);
        }
    }
}

bool pairOk(int Ca, int Ta, int sa, int Cb, int Tb, int sb) {
    int g = std::gcd(Ta, Tb);
    int r = posMod(static_cast<int64_t>(sa) - static_cast<int64_t>(sb), g);
    return Cb <= r && r <= g - Ca;
}

bool pairCompatible(const Task& a, const Task& b) {
    return a.level == b.level && (a.runtime + b.runtime <= std::gcd(a.period, b.period));
}

// ---------------------------------------------------------------------------
// Offset Search (Fast path & Exact Backtracking)
// ---------------------------------------------------------------------------

std::optional<int> findOffset(const CorePlan& core, const Task& t) {
    if (core.tasks.empty()) return 0;
    if (core.level != t.level) return std::nullopt;

    const size_t k = core.tasks.size();
    std::vector<int> gs(k);
    int64_t L = 1;
    for (size_t i = 0; i < k; ++i) {
        int g = std::gcd(t.period, core.tasks[i].period);
        if (t.runtime + core.tasks[i].runtime > g) {
            return std::nullopt;
        }
        gs[i] = g;
        L = lcm64(L, g);  // Every g divides t.period, so L <= t.period.
    }

    int64_t s = 0;
    while (s < L) {
        bool ok = true;
        for (size_t i = 0; i < k; ++i) {
            int g = gs[i];
            int r = posMod(s - core.offsets[i], g);
            if (!(core.tasks[i].runtime <= r && r <= g - t.runtime)) {
                // Jump straight to the next residue allowed by task i.
                s += posMod(core.tasks[i].runtime - r, g);
                ok = false;
                break;
            }
        }
        if (ok) return static_cast<int>(s);
    }
    return std::nullopt;
}

std::optional<std::vector<int>> assignOffsets(
    const std::vector<Task>& tasks,
    int node_limit,
    bool* hit_limit) {
    if (hit_limit) *hit_limit = false;
    const int n = static_cast<int>(tasks.size());
    if (n == 0) return std::vector<int>{};
    if (n == 1) return std::vector<int>{0};

    // Quick necessary checks: same level, exact utilization <= 1, pairwise compatible.
    Rational total_u;
    for (int i = 0; i < n; ++i) {
        if (tasks[i].level != tasks[0].level) return std::nullopt;
        total_u.add(tasks[i].runtime, tasks[i].period);
    }
    if (total_u.exceedsOne()) return std::nullopt;

    // Precompute pairwise gcd table and search horizon G[i] = lcm_{j != i} gcd(T_i, T_j).
    std::vector<std::vector<int>> gmat(n, std::vector<int>(n, 0));
    std::vector<int64_t> G(n, 1);
    for (int i = 0; i < n; ++i) {
        for (int j = i + 1; j < n; ++j) {
            int g = std::gcd(tasks[i].period, tasks[j].period);
            if (tasks[i].runtime + tasks[j].runtime > g) return std::nullopt;
            gmat[i][j] = gmat[j][i] = g;
            G[i] = lcm64(G[i], g);
            G[j] = lcm64(G[j], g);
        }
    }

    // Order tasks: shortest period first, then longest runtime first.
    std::vector<int> order(n);
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        if (tasks[a].period != tasks[b].period) return tasks[a].period < tasks[b].period;
        if (tasks[a].runtime != tasks[b].runtime) return tasks[a].runtime > tasks[b].runtime;
        return a < b;
    });

    std::vector<int> offs(n, 0);
    int nodes = 0;
    bool cutoff = false;

    auto rec = [&](auto&& self, int k) -> bool {
        if (k == n) return true;
        int i = order[k];
        if (k == 0) {
            // Shifting all offsets by a constant changes nothing, so fix first offset to 0.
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
                if (!(tasks[j].runtime <= r && r <= g - tasks[i].runtime)) {
                    s += posMod(tasks[j].runtime - r, g);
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

    bool found = rec(rec, 0);
    if (hit_limit) *hit_limit = cutoff;
    if (found) return offs;
    return std::nullopt;
}

// ---------------------------------------------------------------------------
// Main Heuristic: First-Fit Decreasing (FFD) + Consolidation + Load Balancing
// ---------------------------------------------------------------------------

Plan heuristic(
    const std::vector<Task>& tasks,
    const HeuristicOptions& opts,
    HeuristicStats* stats) {
    validateTasks(tasks);
    if (stats) *stats = HeuristicStats{};

    std::vector<Task> seq = tasks;
    if (opts.order == SortOrder::RuntimeDesc) {
        std::sort(seq.begin(), seq.end(), [](const Task& a, const Task& b) {
            if (a.runtime != b.runtime) return a.runtime > b.runtime;
            // Exact rational comparison of C/T: a.C * b.T > b.C * a.T
            int64_t ua = static_cast<int64_t>(a.runtime) * b.period;
            int64_t ub = static_cast<int64_t>(b.runtime) * a.period;
            if (ua != ub) return ua > ub;
            if (a.period != b.period) return a.period < b.period;
            return a.id < b.id;
        });
    } else if (opts.order == SortOrder::UtilDesc) {
        std::sort(seq.begin(), seq.end(), [](const Task& a, const Task& b) {
            int64_t ua = static_cast<int64_t>(a.runtime) * b.period;
            int64_t ub = static_cast<int64_t>(b.runtime) * a.period;
            if (ua != ub) return ua > ub;
            if (a.runtime != b.runtime) return a.runtime > b.runtime;
            if (a.period != b.period) return a.period < b.period;
            return a.id < b.id;
        });
    }

    Plan plan;
    for (const auto& t : seq) {
        int chosen = -1;
        std::vector<int> chosen_offs;

        for (int ci = 0; ci < static_cast<int>(plan.cores.size()); ++ci) {
            if (plan.cores[ci].level != t.level) continue;
            auto offs = tryFitCore(plan.cores[ci], t, opts.repack_node_limit, stats);
            if (!offs.has_value()) continue;

            if (opts.fit == FitPolicy::FirstFit) {
                chosen = ci;
                chosen_offs = std::move(*offs);
                break;
            } else {
                // Best-Fit: pick the fitting core with the highest current utilization.
                if (chosen == -1 || plan.cores[ci].util() > plan.cores[chosen].util()) {
                    chosen = ci;
                    chosen_offs = std::move(*offs);
                }
            }
        }

        if (chosen == -1) {
            CorePlan c;
            c.level = t.level;
            c.tasks.push_back(t);
            c.offsets.push_back(0);
            plan.cores.push_back(std::move(c));
        } else {
            plan.cores[chosen].tasks.push_back(t);
            plan.cores[chosen].offsets = std::move(chosen_offs);
        }
    }

    if (opts.consolidate) {
        consolidateCores(plan.cores, opts.repack_node_limit, stats);
    }
    if (opts.balance_load) {
        balanceCoreLoad(plan.cores, opts.repack_node_limit, stats);
    }

    // Sort cores cleanly by level (High -> Mid -> Low -> others) and assign 1-based IDs.
    auto levelRank = [](const std::string& lv) {
        std::string lo = toLower(lv);
        if (lo == "high") return 0;
        if (lo == "mid")  return 1;
        if (lo == "low")  return 2;
        return 3;
    };
    std::stable_sort(plan.cores.begin(), plan.cores.end(), [&](const CorePlan& a, const CorePlan& b) {
        int ra = levelRank(a.level), rb = levelRank(b.level);
        if (ra != rb) return ra < rb;
        if (a.level != b.level) return a.level < b.level;
        return a.util() > b.util();
    });
    for (int i = 0; i < static_cast<int>(plan.cores.size()); ++i) {
        plan.cores[i].id = i + 1;
    }

    return plan;
}

// ---------------------------------------------------------------------------
// Lower Bounds (Utilization Bound + Bron-Kerbosch Incompatible Clique Bound)
// ---------------------------------------------------------------------------

namespace {

int cliqueBoundSingleLevel(
    const std::vector<Task>& ts,
    int node_limit,
    std::vector<std::string>& out_members,
    bool& out_exact) {
    const int n = static_cast<int>(ts.size());
    std::vector<std::vector<int>> adj(n);
    std::vector<std::vector<char>> is_adj(n, std::vector<char>(n, 0));
    for (int i = 0; i < n; ++i) {
        for (int j = i + 1; j < n; ++j) {
            if (!pairCompatible(ts[i], ts[j])) {
                adj[i].push_back(j);
                adj[j].push_back(i);
                is_adj[i][j] = is_adj[j][i] = 1;
            }
        }
    }

    std::vector<int> best;
    int nodes = 0;
    bool exact = true;

    auto bk = [&](auto&& self, std::vector<int>& R, std::vector<int> P, std::vector<int> X) -> void {
        ++nodes;
        if (nodes > node_limit) {
            exact = false;
            return;
        }
        if (P.empty() && X.empty()) {
            if (R.size() > best.size()) best = R;
            return;
        }
        if (R.size() + P.size() <= best.size()) return;

        // Choose pivot u in P union X maximizing |N(u) intersect P|.
        int pivot = -1;
        int max_deg = -1;
        auto consider = [&](int u) {
            int deg = 0;
            for (int v : P) deg += is_adj[u][v];
            if (deg > max_deg) {
                max_deg = deg;
                pivot = u;
            }
        };
        for (int u : P) consider(u);
        for (int u : X) consider(u);

        std::vector<int> candidates;
        candidates.reserve(P.size());
        for (int v : P) {
            if (pivot == -1 || !is_adj[pivot][v]) candidates.push_back(v);
        }

        for (int v : candidates) {
            R.push_back(v);
            std::vector<int> nextP, nextX;
            for (int w : P) if (is_adj[v][w]) nextP.push_back(w);
            for (int w : X) if (is_adj[v][w]) nextX.push_back(w);
            self(self, R, std::move(nextP), std::move(nextX));
            R.pop_back();
            if (!exact) return;

            P.erase(std::find(P.begin(), P.end(), v));
            X.push_back(v);
        }
    };

    std::vector<int> R, P(n), X;
    std::iota(P.begin(), P.end(), 0);
    bk(bk, R, std::move(P), std::move(X));

    out_exact = exact;
    out_members.clear();
    for (int idx : best) out_members.push_back(ts[idx].id);
    return static_cast<int>(best.size());
}

}  // namespace

LowerBoundResult lowerBound(const std::vector<Task>& tasks, int clique_node_limit) {
    std::map<std::string, std::vector<Task>> by_level;
    for (const auto& t : tasks) {
        by_level[t.level].push_back(t);
    }

    LowerBoundResult res;
    for (const auto& [lv, ts] : by_level) {
        Rational sum_u;
        for (const auto& t : ts) sum_u.add(t.runtime, t.period);
        int ub = sum_u.ceilInt();

        std::vector<std::string> mem;
        bool ex = true;
        int cb = cliqueBoundSingleLevel(ts, clique_node_limit, mem, ex);

        res.util_bound += ub;
        res.clique_bound += cb;
        res.lower_bound += std::max(ub, cb);
        res.clique_exact &= ex;
        res.clique_members.insert(res.clique_members.end(), mem.begin(), mem.end());
    }
    return res;
}

// ---------------------------------------------------------------------------
// Independent Verification: checkPlan()
// ---------------------------------------------------------------------------

CheckResult checkPlan(
    const std::vector<Task>& tasks,
    const Plan& plan,
    int64_t max_sim_jobs) {
    CheckResult res;
    std::vector<std::string> seen;

    for (size_t ci = 0; ci < plan.cores.size(); ++ci) {
        const auto& c = plan.cores[ci];
        if (c.tasks.size() != c.offsets.size()) {
            res.valid = false;
            res.errors.push_back("core " + std::to_string(ci + 1) + ": tasks/offsets size mismatch");
            continue;
        }
        if (c.tasks.empty()) continue;

        for (size_t i = 0; i < c.tasks.size(); ++i) {
            const auto& t = c.tasks[i];
            int s = c.offsets[i];
            seen.push_back(t.id);
            if (t.level != c.tasks[0].level) {
                res.valid = false;
                res.errors.push_back(
                    "core " + std::to_string(ci + 1) + ": mixes levels (" +
                    c.tasks[0].level + " vs " + t.level + ")");
            }
            if (s < 0 || s >= t.period) {
                res.valid = false;
                res.errors.push_back(
                    "core " + std::to_string(ci + 1) + ": " + t.id +
                    " offset " + std::to_string(s) + " out of [0, " +
                    std::to_string(t.period) + ")");
            }
        }

        // Compute hyperperiod H = lcm(T_i) safely using 128-bit arithmetic.
        int128_t H128 = 1;
        bool too_large = false;
        for (const auto& t : c.tasks) {
            int64_t g = gcd64(static_cast<int64_t>(H128 % t.period), t.period);
            H128 = (H128 / g) * t.period;
            if (H128 > static_cast<int128_t>(max_sim_jobs) * 10000) {
                too_large = true;
                break;
            }
        }
        int64_t H = too_large ? 0 : static_cast<int64_t>(H128);

        int64_t total_jobs = 0;
        if (!too_large) {
            for (const auto& t : c.tasks) {
                total_jobs += H / t.period;
                if (total_jobs > max_sim_jobs) {
                    too_large = true;
                    break;
                }
            }
        }

        if (!too_large) {
            // Direct hyperperiod simulation (independent of the GCD rule).
            struct Job {
                int64_t start;
                int64_t end;
                const std::string* id;
            };
            std::vector<Job> jobs;
            jobs.reserve(static_cast<size_t>(total_jobs));
            for (size_t i = 0; i < c.tasks.size(); ++i) {
                const auto& t = c.tasks[i];
                int64_t s = c.offsets[i];
                int64_t count = H / t.period;
                for (int64_t k = 0; k < count; ++k) {
                    int64_t st = s + k * t.period;
                    jobs.push_back({st, st + t.runtime, &t.id});
                }
            }
            std::sort(jobs.begin(), jobs.end(), [](const Job& a, const Job& b) {
                if (a.start != b.start) return a.start < b.start;
                return a.end < b.end;
            });

            // Circular check on [0, H) including wrap-around from last job to first + H.
            for (size_t i = 0; i < jobs.size(); ++i) {
                const Job& cur = jobs[i];
                int64_t next_start = (i + 1 < jobs.size())
                    ? jobs[i + 1].start
                    : jobs[0].start + H;
                const std::string& next_id = (i + 1 < jobs.size())
                    ? *jobs[i + 1].id
                    : *jobs[0].id;
                if (next_start < cur.end) {
                    res.valid = false;
                    res.collision_count++;
                    if (res.errors.size() < 10) {
                        res.errors.push_back(
                            "core " + std::to_string(ci + 1) + ": " + *cur.id +
                            " [" + std::to_string(cur.start) + "," + std::to_string(cur.end) +
                            ") overlaps " + next_id + " at " + std::to_string(next_start % H) +
                            " (H=" + std::to_string(H) + ")");
                    }
                }
            }
        } else {
            // Fallback for huge hyperperiods: exact pairwise GCD rule.
            for (size_t i = 0; i < c.tasks.size(); ++i) {
                for (size_t j = i + 1; j < c.tasks.size(); ++j) {
                    if (!pairOk(c.tasks[i].runtime, c.tasks[i].period, c.offsets[i],
                                c.tasks[j].runtime, c.tasks[j].period, c.offsets[j])) {
                        res.valid = false;
                        res.collision_count++;
                        if (res.errors.size() < 10) {
                            res.errors.push_back(
                                "core " + std::to_string(ci + 1) + ": " + c.tasks[i].id +
                                " overlaps " + c.tasks[j].id + " (pairwise rule)");
                        }
                    }
                }
            }
        }
    }

    // Verify every input task appears exactly once with matching parameters.
    std::vector<std::string> expected;
    expected.reserve(tasks.size());
    for (const auto& t : tasks) expected.push_back(t.id);
    std::sort(expected.begin(), expected.end());
    std::sort(seen.begin(), seen.end());
    if (seen != expected) {
        res.valid = false;
        res.errors.push_back("plan does not contain every input task exactly once");
    }

    return res;
}

// ---------------------------------------------------------------------------
// JSON Export, CSV Loader, and Built-in 12-Task Automotive Case Study
// ---------------------------------------------------------------------------

std::string planToJson(const Plan& plan) {
    std::ostringstream oss;
    oss << "{\n  \"cores\": [\n";
    for (size_t ci = 0; ci < plan.cores.size(); ++ci) {
        const auto& c = plan.cores[ci];
        oss << "    {\n";
        oss << "      \"id\": \"" << (c.id > 0 ? c.id : static_cast<int>(ci + 1)) << "\",\n";
        oss << "      \"level\": \"" << jsonEscape(c.level) << "\",\n";
        oss << "      \"utilization\": " << std::fixed << std::setprecision(4) << c.util() << ",\n";
        oss << "      \"taskIds\": [";
        for (size_t i = 0; i < c.tasks.size(); ++i) {
            if (i > 0) oss << ", ";
            oss << "\"" << jsonEscape(c.tasks[i].id) << "\"";
        }
        oss << "],\n";
        oss << "      \"offsets\": { ";
        for (size_t i = 0; i < c.tasks.size(); ++i) {
            if (i > 0) oss << ", ";
            oss << "\"" << jsonEscape(c.tasks[i].id) << "\": " << c.offsets[i];
        }
        oss << " }\n";
        oss << "    }" << (ci + 1 < plan.cores.size() ? "," : "") << "\n";
    }
    oss << "  ]\n}\n";
    return oss.str();
}

std::vector<Task> loadTasksCsv(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("Cannot open CSV file: " + path);

    auto splitCsv = [](const std::string& line) {
        std::vector<std::string> cols;
        std::stringstream ss(line);
        std::string item;
        while (std::getline(ss, item, ',')) {
            cols.push_back(trim(item));
        }
        return cols;
    };

    std::string line;
    std::vector<std::string> header;
    while (std::getline(in, line)) {
        std::string t = trim(line);
        if (t.empty() || t[0] == '#') continue;
        header = splitCsv(t);
        break;
    }
    if (header.empty()) throw std::runtime_error("CSV file has no header: " + path);

    int col_name = -1, col_c = -1, col_t = -1, col_lvl = -1;
    for (int i = 0; i < static_cast<int>(header.size()); ++i) {
        std::string h = toLower(header[i]);
        if (h == "name" || h == "task" || h == "id") col_name = i;
        else if (h == "c" || h == "runtime" || h == "exec" || h == "execution" || h == "wcet") col_c = i;
        else if (h == "t" || h == "period") col_t = i;
        else if (h == "level" || h == "criticality" || h == "priority") col_lvl = i;
    }
    if (col_c < 0 || col_t < 0) {
        throw std::runtime_error("CSV header must contain runtime (C) and period (T) columns");
    }

    std::vector<Task> tasks;
    int row_idx = 0;
    while (std::getline(in, line)) {
        std::string t = trim(line);
        if (t.empty() || t[0] == '#') continue;
        ++row_idx;
        auto cols = splitCsv(t);
        Task task;
        task.id = (col_name >= 0 && col_name < static_cast<int>(cols.size()) && !cols[col_name].empty())
            ? cols[col_name]
            : ("t" + std::to_string(row_idx));
        task.runtime = std::stoi(cols.at(static_cast<size_t>(col_c)));
        task.period = std::stoi(cols.at(static_cast<size_t>(col_t)));
        if (col_lvl >= 0 && col_lvl < static_cast<int>(cols.size())) {
            task.level = cols[col_lvl];
        }
        tasks.push_back(std::move(task));
    }
    return tasks;
}

std::vector<Task> car12Tasks() {
    // Task IDs match Mariam's PBL2_Scheduler_Starter.html and PBL2_Task_Data.xlsx
    return {
        {"brake",       1,  5, "High"},
        {"wheel_speed", 1,  5, "High"},
        {"steering",    2, 10, "High"},
        {"radar",       6, 20, "High"},
        {"crash_check", 2, 20, "High"},
        {"camera",     12, 40, "High"},
        {"car_network", 1,  5, "Mid"},
        {"battery",     4, 20, "Mid"},
        {"tire",        4, 40, "Mid"},
        {"music",       4, 10, "Low"},
        {"map",         8, 20, "Low"},
        {"log_save",    6, 40, "Low"},
    };
}

}  // namespace pbl2
