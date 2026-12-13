#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace pbl2 {

// A single periodic non-preemptive task on the car computer.
// Jobs run on [offset + k * period, offset + k * period + runtime) for k = 0, 1, 2, ...
struct Task {
    std::string id;     // Unique task identifier (e.g., "Radar", "Brake")
    int runtime = 0;    // Execution time C_i (positive integer, ms)
    int period = 0;     // Period T_i (positive integer, ms; C_i <= T_i)
    std::string level;  // Criticality level ("High", "Mid", "Low", or "" if unused)

    double util() const {
        return static_cast<double>(runtime) / static_cast<double>(period);
    }
};

// Assignment for one physical core.
struct CorePlan {
    int id = 0;                          // 1-based core ID (matches visualizer JSON)
    std::string level;                   // All tasks on this core share this level
    std::vector<Task> tasks;             // Tasks assigned to this core
    std::vector<int> offsets;            // Start offset s_i in [0, T_i), aligned with tasks

    double util() const {
        double u = 0.0;
        for (const auto& t : tasks) u += t.util();
        return u;
    }

    // Convenience map matching the visualizer JSON format: { taskId -> offset }
    std::map<std::string, int> offsetMap() const {
        std::map<std::string, int> m;
        for (size_t i = 0; i < tasks.size(); ++i) {
            m[tasks[i].id] = offsets[i];
        }
        return m;
    }
};

// Complete placement returned by heuristic() or optimal().
struct Plan {
    std::vector<CorePlan> cores;

    int coreCount() const { return static_cast<int>(cores.size()); }

    double maxUtil() const {
        double mx = 0.0;
        for (const auto& c : cores) {
            double u = c.util();
            if (u > mx) mx = u;
        }
        return mx;
    }
};

enum class SortOrder {
    RuntimeDesc,  // Default: longest runtime C_i first (best for C_A + C_B <= gcd)
    UtilDesc,     // Classic bin packing: largest utilization C_i / T_i first
    InputOrder    // Plain First-Fit (no sorting, for ablation comparison)
};

enum class FitPolicy {
    FirstFit,     // FFD: first open core that fits
    BestFit       // BFD: open fitting core with highest current utilization
};

struct HeuristicOptions {
    SortOrder order = SortOrder::RuntimeDesc;
    FitPolicy fit = FitPolicy::FirstFit;
    bool consolidate = true;   // Try emptying least-loaded cores to reduce core count
    bool balance_load = true;  // Goal 2: reduce max core utilization without adding cores
    int repack_node_limit = 20000;
};

struct HeuristicStats {
    int quick_fits = 0;        // Placed by findOffset without moving existing tasks
    int repacked_fits = 0;     // Placed by re-choosing offsets via assignOffsets
    int search_cutoffs = 0;    // Times assignOffsets hit repack_node_limit
    int cores_eliminated = 0;  // Cores removed by consolidation pass
    int balance_moves = 0;     // Moves made to reduce busiest-core utilization
};

struct LowerBoundResult {
    int util_bound = 0;        // Sum over levels of ceil(sum C_i / T_i)
    int clique_bound = 0;      // Sum over levels of max pairwise-incompatible group
    int lower_bound = 0;       // Sum over levels of max(util_bound_l, clique_bound_l)
    bool clique_exact = true;  // False if Bron-Kerbosch hit its node limit
    std::vector<std::string> clique_members;
};

struct CheckResult {
    bool valid = true;
    int collision_count = 0;
    std::vector<std::string> errors;
};

// ---------------------------------------------------------------------------
// Core mathematical primitives (Korst et al., 1990, Theorems 2 & 3)
// ---------------------------------------------------------------------------

// True iff A (C_a, T_a, s_a) and B (C_b, T_b, s_b) NEVER overlap over all k >= 0.
// Rule: g = gcd(T_a, T_b), r = (s_a - s_b) mod g  =>  C_b <= r <= g - C_a.
bool pairOk(int Ca, int Ta, int sa, int Cb, int Tb, int sb);

// True iff A and B have the same level and SOME pair of offsets avoids overlap:
// C_a + C_b <= gcd(T_a, T_b).
bool pairCompatible(const Task& a, const Task& b);

// Fast path: keep existing core offsets fixed and find the smallest offset
// s in [0, lcm_j(gcd(T_new, T_j))) that fits every task already on `core`.
std::optional<int> findOffset(const CorePlan& core, const Task& t);

// Exact single-core solver: search offsets for ALL tasks jointly (backtracking).
// Returns offsets aligned with `tasks`, or std::nullopt if infeasible or cutoff.
std::optional<std::vector<int>> assignOffsets(
    const std::vector<Task>& tasks,
    int node_limit = 20000,
    bool* hit_limit = nullptr);

// ---------------------------------------------------------------------------
// Main team-facing API: heuristic(), lowerBound(), checkPlan(), JSON/CSV I/O
// ---------------------------------------------------------------------------

// Throws std::invalid_argument if tasks have invalid C, T, or duplicate IDs.
void validateTasks(const std::vector<Task>& tasks);

// Near-best FFD scheduler with offset search, core consolidation, and load balancing.
Plan heuristic(
    const std::vector<Task>& tasks,
    const HeuristicOptions& opts = {},
    HeuristicStats* stats = nullptr);

// Exact per-level utilization lower bound + Bron-Kerbosch clique lower bound.
LowerBoundResult lowerBound(const std::vector<Task>& tasks, int clique_node_limit = 200000);

// Independent verifier: simulates each core over its hyperperiod H = lcm(T_i)
// WITHOUT using the GCD rule (falls back to pairwise check only if jobs > max_jobs).
CheckResult checkPlan(
    const std::vector<Task>& tasks,
    const Plan& plan,
    int64_t max_sim_jobs = 5000000);

// Export plan as JSON matching Mariam's visualizer format:
// { "cores": [ { "id": "1", "level": "High", "taskIds": [...], "offsets": {...} } ] }
std::string planToJson(const Plan& plan);

// Load tasks from a CSV file with columns name/id, C/runtime, T/period [, level].
std::vector<Task> loadTasksCsv(const std::string& path);

// Built-in 12-task automotive case study from the team's Excel sheet.
std::vector<Task> car12Tasks();

}  // namespace pbl2
