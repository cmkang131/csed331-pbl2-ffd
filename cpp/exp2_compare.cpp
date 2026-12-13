#include "scheduler.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <map>
#include <numeric>
#include <random>
#include <string>
#include <vector>

using namespace pbl2;

namespace {

std::vector<Task> generateRandomTasks(int n, uint32_t seed) {
    static const int kPeriods[4] = {5, 10, 20, 40};
    static const char* kLevels[3] = {"High", "Mid", "Low"};

    std::mt19937 rng(seed);
    std::uniform_int_distribution<int> p_dist(0, 3);
    std::uniform_int_distribution<int> l_dist(0, 2);

    std::vector<Task> tasks;
    tasks.reserve(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        int T = kPeriods[p_dist(rng)];
        int max_c = std::max(1, (T * 3) / 10);
        std::uniform_int_distribution<int> c_dist(1, max_c);
        tasks.push_back({"T" + std::to_string(i + 1), c_dist(rng), T, kLevels[l_dist(rng)]});
    }
    return tasks;
}

struct OptLevelResult {
    int cores = 0;
    bool timed_out = false;
};

// Exact minimum cores for a single level via Branch & Bound with bitmask memoization.
OptLevelResult optimalSingleLevel(
    const std::vector<Task>& raw,
    double time_limit_sec) {
    const int n = static_cast<int>(raw.size());
    if (n == 0) return {0, false};
    if (n == 1) return {1, false};

    // Sort longest runtime first for strong pruning.
    std::vector<Task> ts = raw;
    std::sort(ts.begin(), ts.end(), [](const Task& a, const Task& b) {
        if (a.runtime != b.runtime) return a.runtime > b.runtime;
        int64_t ua = static_cast<int64_t>(a.runtime) * b.period;
        int64_t ub = static_cast<int64_t>(b.runtime) * a.period;
        if (ua != ub) return ua > ub;
        return a.period < b.period;
    });

    // Upper bound from heuristic, exact lower bound from util + clique.
    HeuristicOptions h_opts;
    h_opts.balance_load = false;
    int best = heuristic(ts, h_opts).coreCount();
    int lb = lowerBound(ts).lower_bound;
    if (best == lb) return {best, false};

    // Memoize single-core feasibility by task bitmask (supports up to 63 tasks/level).
    std::map<uint64_t, bool> fit_cache;
    auto canFitMask = [&](uint64_t mask) -> bool {
        auto it = fit_cache.find(mask);
        if (it != fit_cache.end()) return it->second;
        std::vector<Task> sub;
        for (int i = 0; i < n; ++i) {
            if (mask & (1ULL << i)) sub.push_back(ts[i]);
        }
        bool hit_lim = false;
        bool ok = assignOffsets(sub, 200000, &hit_lim).has_value();
        fit_cache[mask] = ok;
        return ok;
    };

    std::vector<double> suffix_u(n + 1, 0.0);
    for (int i = n - 1; i >= 0; --i) suffix_u[i] = suffix_u[i + 1] + ts[i].util();

    auto t0 = std::chrono::steady_clock::now();
    bool timed_out = false;
    int checks = 0;

    std::vector<uint64_t> masks;
    std::vector<double> utils;

    auto dfs = [&](auto&& self, int idx) -> void {
        if (timed_out || best == lb) return;
        if ((++checks & 1023) == 0) {
            double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            if (elapsed > time_limit_sec) {
                timed_out = true;
                return;
            }
        }
        int cur_cores = static_cast<int>(masks.size());
        if (cur_cores >= best) return;

        // Remaining utilization lower-bound pruning.
        double free_cap = 0.0;
        for (double u : utils) free_cap += std::max(0.0, 1.0 - u);
        double rem_need = suffix_u[idx] - free_cap;
        if (rem_need > 1e-9) {
            int extra = static_cast<int>(std::ceil(rem_need - 1e-9));
            if (cur_cores + extra >= best) return;
        }

        if (idx == n) {
            best = cur_cores;
            return;
        }

        uint64_t bit = 1ULL << idx;
        double u = ts[idx].util();
        for (int c = 0; c < cur_cores; ++c) {
            if (utils[c] + u > 1.0 + 1e-9) continue;
            uint64_t nm = masks[c] | bit;
            if (canFitMask(nm)) {
                masks[c] = nm;
                utils[c] += u;
                self(self, idx + 1);
                masks[c] ^= bit;
                utils[c] -= u;
                if (timed_out || best == lb) return;
            }
        }

        if (cur_cores + 1 < best) {
            masks.push_back(bit);
            utils.push_back(u);
            self(self, idx + 1);
            masks.pop_back();
            utils.pop_back();
        }
    };

    dfs(dfs, 0);
    return {best, timed_out};
}

OptLevelResult optimalTotal(const std::vector<Task>& tasks, double time_limit_sec = 5.0) {
    std::map<std::string, std::vector<Task>> by_level;
    for (const auto& t : tasks) by_level[t.level].push_back(t);

    int total = 0;
    bool any_to = false;
    for (const auto& [lv, ts] : by_level) {
        auto r = optimalSingleLevel(ts, time_limit_sec);
        total += r.cores;
        any_to |= r.timed_out;
    }
    return {total, any_to};
}

}  // namespace

int main() {
    std::cout << "=== Experiment 2: Exact Optimal (B&B) vs Heuristic (FFD) ===\n";
    std::cout << "Random spec: T in {5,10,20,40}, C in [1, floor(0.3T)], Level in {High,Mid,Low}\n\n";

    // Also check single-level hard instances (no level split -> much harder for Optimal!)
    const std::vector<int> sizes = {6, 8, 10, 12, 14, 16, 20, 24, 30};
    const int trials = 50;

    std::cout << "[3 Levels (High / Mid / Low), " << trials << " seeds each]\n";
    std::cout << std::left
              << std::setw(5) << "n"
              << std::setw(11) << "FFD==OPT"
              << std::setw(12) << "avg(F/OPT)"
              << std::setw(11) << "max(F-O)"
              << std::setw(12) << "FFD_ms"
              << std::setw(12) << "OPT_ms"
              << "timeout\n";
    std::cout << std::string(72, '-') << "\n";

    HeuristicOptions h_opts;
    for (int n : sizes) {
        int exact_matches = 0, max_diff = 0, timeouts = 0;
        double sum_ratio = 0.0, sum_ffd_ms = 0.0, sum_opt_ms = 0.0;
        int counted = 0;

        for (int seed = 1; seed <= trials; ++seed) {
            auto tasks = generateRandomTasks(n, static_cast<uint32_t>(5000 + seed));

            auto t0 = std::chrono::steady_clock::now();
            Plan fp = heuristic(tasks, h_opts);
            auto t1 = std::chrono::steady_clock::now();
            double ffd_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

            auto t2 = std::chrono::steady_clock::now();
            auto opt = optimalTotal(tasks, 2.0);
            auto t3 = std::chrono::steady_clock::now();
            double opt_ms = std::chrono::duration<double, std::milli>(t3 - t2).count();

            sum_ffd_ms += ffd_ms;
            sum_opt_ms += opt_ms;
            if (opt.timed_out) {
                timeouts++;
                continue;
            }
            counted++;
            int diff = fp.coreCount() - opt.cores;
            if (diff == 0) exact_matches++;
            if (diff > max_diff) max_diff = diff;
            sum_ratio += static_cast<double>(fp.coreCount()) / opt.cores;
        }

        std::cout << std::left
                  << std::setw(5) << n
                  << std::setw(11) << (std::to_string(exact_matches) + "/" + std::to_string(counted))
                  << std::setw(12) << std::fixed << std::setprecision(4) << (counted ? sum_ratio / counted : 0.0)
                  << std::setw(11) << max_diff
                  << std::setw(12) << std::fixed << std::setprecision(3) << (sum_ffd_ms / trials)
                  << std::setw(12) << std::fixed << std::setprecision(3) << (sum_opt_ms / trials)
                  << timeouts << "/" << trials << "\n";
    }

    // Check 12 fixed automotive tasks
    auto c12 = car12Tasks();
    Plan fp12 = heuristic(c12, h_opts);
    auto opt12 = optimalTotal(c12, 5.0);
    std::cout << "\n[12 Fixed Automotive Tasks] FFD=" << fp12.coreCount()
              << " cores, Optimal=" << opt12.cores
              << " cores (diff=" << (fp12.coreCount() - opt12.cores) << ")\n";
    return 0;
}
