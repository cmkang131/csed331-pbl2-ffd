#include "scheduler.hpp"

#include <cassert>
#include <iostream>
#include <numeric>
#include <random>
#include <stdexcept>
#include <vector>

using namespace pbl2;

namespace {

bool coreSimOk(const std::vector<Task>& ts, const std::vector<int>& offs) {
    Plan p;
    CorePlan c;
    c.id = 1;
    c.level = ts.empty() ? "" : ts[0].level;
    c.tasks = ts;
    c.offsets = offs;
    p.cores.push_back(std::move(c));
    auto chk = checkPlan(ts, p);
    return chk.valid && chk.collision_count == 0;
}

void testPairRuleExhaustive() {
    int checked = 0;
    for (int Ta = 1; Ta <= 8; ++Ta) {
        for (int Tb = 1; Tb <= 8; ++Tb) {
            int g = std::gcd(Ta, Tb);
            for (int Ca = 1; Ca <= Ta; ++Ca) {
                for (int Cb = 1; Cb <= Tb; ++Cb) {
                    bool any_fit = false;
                    for (int sa = 0; sa < Ta; ++sa) {
                        for (int sb = 0; sb < Tb; ++sb) {
                            bool sim = coreSimOk(
                                {{"a", Ca, Ta, ""}, {"b", Cb, Tb, ""}},
                                {sa, sb});
                            bool rule = pairOk(Ca, Ta, sa, Cb, Tb, sb);
                            assert(rule == sim);
                            any_fit |= sim;
                            ++checked;
                        }
                    }
                    assert(any_fit == (Ca + Cb <= g));
                }
            }
        }
    }
    std::cout << "[PASS] testPairRuleExhaustive (" << checked << " offset pairs)\n";
}

void testPairwiseTrap() {
    // Pairwise compatible (every pair has C_a + C_b <= gcd), util = 0.917,
    // yet all 3 CANNOT share one core!
    std::vector<Task> trap = {
        {"A", 1, 2, "High"},
        {"B", 1, 4, "High"},
        {"C", 1, 6, "High"},
    };
    assert(pairCompatible(trap[0], trap[1]));
    assert(pairCompatible(trap[0], trap[2]));
    assert(pairCompatible(trap[1], trap[2]));
    assert(!assignOffsets(trap).has_value());

    Plan p = heuristic(trap);
    auto chk = checkPlan(trap, p);
    assert(chk.valid && chk.collision_count == 0);
    assert(p.coreCount() == 2);
    std::cout << "[PASS] testPairwiseTrap (1 core infeasible, FFD -> 2 cores)\n";
}

void testAssignOffsetsMatchesBruteForce() {
    std::mt19937 rng(7);
    const int periods[6] = {2, 3, 4, 6, 8, 12};
    std::uniform_int_distribution<int> k_dist(2, 4);
    std::uniform_int_distribution<int> p_dist(0, 5);

    for (int trial = 0; trial < 200; ++trial) {
        int k = k_dist(rng);
        std::vector<Task> ts;
        for (int i = 0; i < k; ++i) {
            int T = periods[p_dist(rng)];
            std::uniform_int_distribution<int> c_dist(1, std::max(1, T / 2));
            ts.push_back({"t" + std::to_string(i), c_dist(rng), T, "High"});
        }

        auto offs = assignOffsets(ts);

        // Brute-force search over all offsets (fix first task offset = 0 by shift invariance).
        bool brute_feasible = false;
        std::vector<int> cur(k, 0);
        auto dfs = [&](auto&& self, int idx) -> void {
            if (brute_feasible) return;
            if (idx == k) {
                if (coreSimOk(ts, cur)) brute_feasible = true;
                return;
            }
            for (int s = 0; s < ts[idx].period; ++s) {
                cur[idx] = s;
                self(self, idx + 1);
                if (brute_feasible) return;
            }
        };
        dfs(dfs, 1);

        assert(offs.has_value() == brute_feasible);
        if (offs.has_value()) {
            assert(coreSimOk(ts, *offs));
        }
    }
    std::cout << "[PASS] testAssignOffsetsMatchesBruteForce (200 random cores)\n";
}

void testCar12CaseStudy() {
    auto tasks = car12Tasks();
    auto lb = lowerBound(tasks);
    // Utilization bound alone gives 4 (High 2 + Mid 1 + Low 1),
    // but in Low, Music(4,10) + Map(8,20) have 4+8=12 > gcd(10,20)=10 -> clique size 2!
    // So the true non-preemptive lower bound is 2 + 1 + 2 = 5 cores.
    assert(lb.util_bound == 4);
    assert(lb.lower_bound == 5);

    Plan p = heuristic(tasks);
    auto chk = checkPlan(tasks, p);
    assert(chk.valid && chk.collision_count == 0);
    assert(p.coreCount() == 5);  // Matches lower bound -> provably optimal!
    std::cout << "[PASS] testCar12CaseStudy (5 cores == clique-tightened lower bound, max_util="
              << p.maxUtil() << ")\n";
}

void testRandomStress() {
    const int periods[4] = {5, 10, 20, 40};
    const char* levels[3] = {"High", "Mid", "Low"};

    for (int seed = 0; seed < 30; ++seed) {
        std::mt19937 rng(static_cast<uint32_t>(seed + 42));
        std::uniform_int_distribution<int> p_dist(0, 3);
        std::uniform_int_distribution<int> l_dist(0, 2);

        std::vector<Task> ts;
        for (int i = 0; i < 40; ++i) {
            int T = periods[p_dist(rng)];
            int max_c = std::max(1, (T * 3) / 10);
            std::uniform_int_distribution<int> c_dist(1, max_c);
            ts.push_back({"t" + std::to_string(i), c_dist(rng), T, levels[l_dist(rng)]});
        }

        auto lb = lowerBound(ts);
        for (auto order : {SortOrder::RuntimeDesc, SortOrder::UtilDesc}) {
            for (auto fit : {FitPolicy::FirstFit, FitPolicy::BestFit}) {
                HeuristicOptions opts;
                opts.order = order;
                opts.fit = fit;
                Plan p = heuristic(ts, opts);
                auto chk = checkPlan(ts, p);
                assert(chk.valid && chk.collision_count == 0);
                assert(p.coreCount() >= lb.lower_bound);
            }
        }
    }
    std::cout << "[PASS] testRandomStress (120 randomized plans verified)\n";
}

void testInvalidInput() {
    bool threw = false;
    try {
        heuristic({{"bad", 5, 4, "High"}});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    assert(threw);

    threw = false;
    try {
        heuristic({{"dup", 1, 5, "High"}, {"dup", 2, 10, "High"}});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    assert(threw);
    std::cout << "[PASS] testInvalidInput\n";
}

}  // namespace

int main() {
    testPairRuleExhaustive();
    testPairwiseTrap();
    testAssignOffsetsMatchesBruteForce();
    testCar12CaseStudy();
    testRandomStress();
    testInvalidInput();
    std::cout << "\nAll C++ FFD tests passed!\n";
    return 0;
}
